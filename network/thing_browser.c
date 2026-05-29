#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "thing_browser.h"
#include "http_handler.h"
#include "ws_handler.h"
#include "telemetry.h"
#include "net_utils.h"
#include <windows.h>

/* ================================================================
 *  内部常量
 * ================================================================ */
#define MAX_PATH_LEN  512
#define MAX_BODY_LEN  (256 * 1024)
#define MAX_LINE_LEN  8192

/* ================================================================
 *  动态模拟数据（用临界区保护，从 HTTP 和 WS 两侧访问）
 * ================================================================ */
static volatile LONG g_parking_spaces = 150;
static volatile LONG g_canteen_count  = 200;
static volatile LONG g_gate_count     = 100;
static CRITICAL_SECTION g_mock_lock;
static volatile LONG g_mock_lock_init = 0;

static void mock_lock_init(void) {
    if (InterlockedCompareExchange(&g_mock_lock_init, 1, 0) == 0) {
        InitializeCriticalSection(&g_mock_lock);
    }
}

/* 每 10 秒刷新一次停车场 */
static int parking_spaces_snapshot(void) {
    static time_t last = 0;
    mock_lock_init();
    EnterCriticalSection(&g_mock_lock);
    time_t now = time(NULL);
    if (now - last >= 10) {
        last = now;
        int diff = (rand() % 3) - 1;
        LONG val = InterlockedExchangeAdd(&g_parking_spaces, diff);
        if (val < 0)  InterlockedExchange(&g_parking_spaces, 0);
        if (val > 200) InterlockedExchange(&g_parking_spaces, 200);
    }
    LONG v = InterlockedCompareExchange(&g_parking_spaces, 0, 0);
    LeaveCriticalSection(&g_mock_lock);
    return (int)v;
}

/* 每 500ms 刷新食堂人数（按时间戳近似） */
static int canteen_count_snapshot(void) {
    mock_lock_init();
    LONG v = InterlockedCompareExchange(&g_canteen_count, 0, 0);
    /* 基于当前时间的伪随机抖动 */
    int tick = (int)(time(NULL) * 1000 + GetTickCount()) % 10;
    static int diffs[] = { -5, -2, 0, 2, 5 };
    int diff = diffs[tick % 5];
    LONG nv = v + diff;
    if (nv < 0) nv = 0;
    if (nv > 400) nv = 400;
    InterlockedExchange(&g_canteen_count, nv);
    return (int)nv;
}

/* ================================================================
 *  工具函数
 * ================================================================ */

/* 从 URL 中提取查询参数值（例如 ?id=gy 返回 "gy"） */
static int get_query_param(const char *path, const char *key,
                           char *out, size_t out_size) {
    if (!path || !key || !out || out_size == 0) return -1;
    out[0] = '\0';
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "%s=", key);
    const char *pos = strstr(path, "?");
    if (!pos) return -1;
    pos = strstr(pos, pattern);
    if (!pos) return -1;
    pos += strlen(pattern);
    const char *end = strchr(pos, '&');
    if (!end) end = strchr(pos, ' ');
    if (!end) end = pos + strlen(pos);
    size_t len = (size_t)(end - pos);
    if (len >= out_size) len = out_size - 1;
    memcpy(out, pos, len);
    out[len] = '\0';
    return 0;
}

/* URL 解码 */
static void url_decode(char *dst, const char *src, size_t dst_size) {
    if (!dst || !src || dst_size == 0) return;
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < dst_size; i++) {
        if (src[i] == '%' && src[i+1] && src[i+2]) {
            unsigned int hi, lo;
            if (sscanf(src + i + 1, "%2x", &hi) == 1) {
                /* 简单方式 */
                char hex[3] = { src[i+1], src[i+2], '\0' };
                dst[j++] = (char)strtol(hex, NULL, 16);
                i += 2;
                continue;
            }
        }
        if (src[i] == '+') dst[j++] = ' ';
        else dst[j++] = src[i];
    }
    dst[j] = '\0';
}

/* 构造文件路径: things_dir + "/things/" + sub + "/" + file */
static void make_things_path(char *out, size_t out_size,
                             const char *things_dir,
                             const char *sub, const char *file) {
    snprintf(out, out_size, "%s/%s/%s", things_dir, sub, file);
}

/* 读取整个文件到动态缓冲区，返回 malloc 的字符串（调用者负责 free） */
static char *read_file_all(const char *file_path, size_t *out_len) {
    if (out_len) *out_len = 0;
    FILE *fp = fopen(file_path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz <= 0 || sz > MAX_BODY_LEN) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)calloc((size_t)sz + 1, 1);
    if (!buf) { fclose(fp); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[rd] = '\0';
    if (out_len) *out_len = rd;
    return buf;
}

/* 简单的 JSON 字符串转义（用于在手动拼接 JSON 时安全嵌入字符串） */
static void json_str_escape(char *dst, const char *src, size_t dst_size) {
    if (!dst || dst_size == 0) return;
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 2 < dst_size; i++) {
        char c = src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = c;
        } else if (c == '\n') {
            dst[j++] = '\\'; dst[j++] = 'n';
        } else if (c == '\r') {
            dst[j++] = '\\'; dst[j++] = 'r';
        } else if (c == '\t') {
            dst[j++] = '\\'; dst[j++] = 't';
        } else {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

/* 从 HTTP 请求中提取 JSON body */
static char *extract_json_body(const char *req, int req_len) {
    const char *sep = strstr(req, "\r\n\r\n");
    if (!sep) sep = strstr(req, "\n\n");
    if (!sep) return NULL;
    int skip = (sep[0] == '\r') ? 4 : 2;
    const char *body = sep + skip;
    int body_len = req_len - (int)(body - req);
    if (body_len <= 0) return NULL;
    char *buf = (char *)calloc((size_t)body_len + 1, 1);
    if (!buf) return NULL;
    memcpy(buf, body, (size_t)body_len);
    return buf;
}

/* 从简单 JSON 中读取字符串字段值（非常简陋的解析器，仅用于 login body） */
static int json_get_str(const char *json, const char *key,
                        char *out, size_t out_size) {
    if (!json || !key || !out || out_size == 0) return -1;
    out[0] = '\0';
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *pos = strstr(json, pattern);
    if (!pos) return -1;
    pos += strlen(pattern);
    while (*pos && (*pos == ' ' || *pos == ':' || *pos == '\t')) pos++;
    if (*pos != '"') return -1;
    pos++;
    size_t i = 0;
    while (*pos && *pos != '"' && i + 1 < out_size) {
        if (*pos == '\\' && pos[1]) pos++;
        out[i++] = *pos++;
    }
    out[i] = '\0';
    return 0;
}

/* ================================================================
 *  1. POST /api/v1/auth/login
 * ================================================================ */
static void handle_auth_login(SOCKET fd, const char *req, int req_len) {
    char *body = extract_json_body(req, req_len);
    if (!body) {
        send_response(fd, 400, "application/json",
            "{\"code\":400,\"msg\":\"请求体为空\"}");
        return;
    }

    char username[128] = {0};
    char password[128] = {0};
    json_get_str(body, "username", username, sizeof(username));
    json_get_str(body, "password", password, sizeof(password));
    free(body);

    if (username[0] && password[0]) {
        /* 模拟 JWT token */
        char resp[1024];
        snprintf(resp, sizeof(resp),
            "{\"code\":200,\"msg\":\"登录成功\",\"data\":{"
            "\"token\":\"mock_jwt_%s_%lld\","
            "\"user\":{\"name\":\"本地测试工程师\",\"role\":\"super_admin\"}}}",
            username, (long long)time(NULL));
        send_response(fd, 200, "application/json", resp);
    } else {
        send_response(fd, 400, "application/json",
            "{\"code\":400,\"msg\":\"用户名或密码不能为空\"}");
    }
}

/* ================================================================
 *  2. GET /api/v1/namespace/children?id=xxx
 * ================================================================ */
static void handle_namespace_children(SOCKET fd, const char *path,
                                       const char *things_dir) {
    char topology_path[MAX_PATH_LEN];
    make_things_path(topology_path, sizeof(topology_path),
                     things_dir, "", "topology.json");

    char id_param[128] = {0};
    get_query_param(path, "id", id_param, sizeof(id_param));
    url_decode(id_param, id_param, sizeof(id_param));

    /* 读取 topology.json */
    size_t topo_len = 0;
    char *topo_raw = read_file_all(topology_path, &topo_len);
    if (!topo_raw) {
        send_response(fd, 500, "application/json",
            "{\"error\":\"无法读取拓扑文件\"}");
        return;
    }

    /* 构建响应：如果 id 为空或为 root，返回 topology.json 整体作为单一子节点 */
    if (id_param[0] == '\0' || strcmp(id_param, "root") == 0) {
        char resp[MAX_BODY_LEN];
        /* topology.json 本身是一个节点，将它包装在 children 数组中返回 */
        snprintf(resp, sizeof(resp),
            "{\"children\":[%s]}", topo_raw);
        free(topo_raw);
        send_response(fd, 200, "application/json", resp);
        return;
    }

    /* 非根节点：在 JSON 中搜索 id 为 id_param 的节点，返回其 children */
    /* 策略：遍历 JSON 找到匹配的 "id":"xxx"，然后找到紧随的 children 数组 */
    char search[256];
    snprintf(search, sizeof(search), "\"id\":\"%s\"", id_param);
    const char *node_pos = strstr(topo_raw, search);
    if (!node_pos) {
        free(topo_raw);
        char err[256];
        snprintf(err, sizeof(err),
            "{\"error\":\"Node not found\",\"id\":\"%s\"}", id_param);
        send_response(fd, 404, "application/json", err);
        return;
    }

    /* 从这个位置往后找 children */
    const char *children_pos = strstr(node_pos, "\"children\"");
    if (!children_pos) {
        free(topo_raw);
        send_response(fd, 200, "application/json", "{\"children\":[]}");
        return;
    }

    children_pos = strchr(children_pos, '[');
    if (!children_pos) {
        free(topo_raw);
        send_response(fd, 200, "application/json", "{\"children\":[]}");
        return;
    }

    const char *end = children_pos;
    int depth = 0;
    while (*end) {
        if (*end == '[') depth++;
        else if (*end == ']') { depth--; if (depth == 0) { end++; break; } }
        end++;
    }

    size_t arr_len = (size_t)(end - children_pos);
    char resp[MAX_BODY_LEN];
    snprintf(resp, sizeof(resp),
        "{\"children\":%.*s}", (int)arr_len, children_pos);
    free(topo_raw);
    send_response(fd, 200, "application/json", resp);
}

/* ================================================================
 *  3. GET /api/v1/things/search?q=xxx
 * ================================================================ */
static void handle_things_search(SOCKET fd, const char *path,
                                  const char *things_dir) {
    char query[256] = {0};
    get_query_param(path, "q", query, sizeof(query));
    url_decode(query, query, sizeof(query));

    if (query[0] == '\0') {
        send_response(fd, 200, "application/json", "[]");
        return;
    }

    char td_dir[MAX_PATH_LEN];
    make_things_path(td_dir, sizeof(td_dir), things_dir, "TD", "");

    /* 枚举 TD 目录下所有 JSON 文件 */
    char search_pattern[MAX_PATH_LEN];
    snprintf(search_pattern, sizeof(search_pattern), "%s\\*.json", td_dir);

    WIN32_FIND_DATAA fd_data;
    HANDLE hFind = FindFirstFileA(search_pattern, &fd_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        send_response(fd, 200, "application/json", "[]");
        return;
    }

    char result[MAX_BODY_LEN] = {0};
    strcat_s(result, sizeof(result), "[");
    int first = 1;
    char query_lower[256];
    strncpy_s(query_lower, sizeof(query_lower), query, _TRUNCATE);
    _strlwr_s(query_lower, sizeof(query_lower));

    do {
        char file_path[MAX_PATH_LEN];
        snprintf(file_path, sizeof(file_path), "%s\\%s", td_dir, fd_data.cFileName);
        size_t file_len = 0;
        char *content = read_file_all(file_path, &file_len);
        if (!content) continue;

        /* 简单匹配：标题或地址包含查询词 */
        int matched = 0;
        char title[256] = {0}, address[256] = {0}, id_str[256] = {0};
        json_get_str(content, "title", title, sizeof(title));
        json_get_str(content, "platform:address", address, sizeof(address));
        json_get_str(content, "id", id_str, sizeof(id_str));

        char title_lower[256], addr_lower[256];
        strncpy_s(title_lower, sizeof(title_lower), title, _TRUNCATE);
        _strlwr_s(title_lower, sizeof(title_lower));
        strncpy_s(addr_lower, sizeof(addr_lower), address, _TRUNCATE);
        _strlwr_s(addr_lower, sizeof(addr_lower));

        if (strstr(title_lower, query_lower) || strstr(addr_lower, query_lower)) {
            matched = 1;
        }

        free(content);

        if (matched) {
            char item[1024];
            char escaped_title[512], escaped_addr[512], escaped_id[512];
            json_str_escape(escaped_title, title, sizeof(escaped_title));
            json_str_escape(escaped_addr, address, sizeof(escaped_addr));
            json_str_escape(escaped_id, id_str, sizeof(escaped_id));

            /* 去掉文件名中的 .json 作为 id */
            char short_id[128];
            strncpy_s(short_id, sizeof(short_id), fd_data.cFileName, _TRUNCATE);
            char *dot = strrchr(short_id, '.');
            if (dot) *dot = '\0';

            snprintf(item, sizeof(item),
                "%s{\"id\":\"%s\",\"title\":\"%s\",\"type\":\"thing\","
                "\"path\":\"%s\",\"urn\":\"%s\"}",
                first ? "" : ",",
                short_id, escaped_title, escaped_addr, escaped_id);
            strcat_s(result, sizeof(result), item);
            first = 0;
        }
    } while (FindNextFileA(hFind, &fd_data));
    FindClose(hFind);

    strcat_s(result, sizeof(result), "]");
    send_response(fd, 200, "application/json", result);
}

/* ================================================================
 *  4. GET /api/v1/things/geo?bbox=minLng,minLat,maxLng,maxLat
 * ================================================================ */
static void handle_things_geo(SOCKET fd, const char *path,
                               const char *things_dir) {
    char bbox[256] = {0};
    get_query_param(path, "bbox", bbox, sizeof(bbox));
    url_decode(bbox, bbox, sizeof(bbox));

    if (bbox[0] == '\0') {
        send_response(fd, 400, "application/json",
            "{\"code\":400,\"msg\":\"缺少 bbox 参数\"}");
        return;
    }

    double min_lng, min_lat, max_lng, max_lat;
    if (sscanf(bbox, "%lf,%lf,%lf,%lf",
               &min_lng, &min_lat, &max_lng, &max_lat) != 4) {
        send_response(fd, 400, "application/json",
            "{\"code\":400,\"msg\":\"bbox 格式错误\"}");
        return;
    }

    char td_dir[MAX_PATH_LEN];
    make_things_path(td_dir, sizeof(td_dir), things_dir, "TD", "");
    char search_pattern[MAX_PATH_LEN];
    snprintf(search_pattern, sizeof(search_pattern), "%s\\*.json", td_dir);

    WIN32_FIND_DATAA fd_data;
    HANDLE hFind = FindFirstFileA(search_pattern, &fd_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        send_response(fd, 200, "application/json", "[]");
        return;
    }

    char result[MAX_BODY_LEN] = {0};
    strcat_s(result, sizeof(result), "[");
    int first = 1;

    do {
        char file_path[MAX_PATH_LEN];
        snprintf(file_path, sizeof(file_path), "%s\\%s", td_dir, fd_data.cFileName);
        size_t file_len = 0;
        char *content = read_file_all(file_path, &file_len);
        if (!content) continue;

        /* 提取经纬度 */
        const char *geo_pos = strstr(content, "\"platform:geo\"");
        double lat = 0, lng = 0;
        int has_geo = 0;
        if (geo_pos) {
            const char *lat_pos = strstr(geo_pos, "\"platform:latitude\"");
            const char *lng_pos = strstr(geo_pos, "\"platform:longitude\"");
            if (lat_pos) {
                /* 跳过键名找到后面的冒号 + 数字 */
                lat_pos = strchr(lat_pos + strlen("\"platform:latitude\""), ':');
                if (lat_pos) lat = atof(lat_pos + 1);
            }
            if (lng_pos) {
                lng_pos = strchr(lng_pos + strlen("\"platform:longitude\""), ':');
                if (lng_pos) lng = atof(lng_pos + 1);
            }
            has_geo = 1;
        }

        char title[256] = {0}, id_str[256] = {0}, type_str[512] = {0};
        json_get_str(content, "title", title, sizeof(title));
        json_get_str(content, "id", id_str, sizeof(id_str));

        /* @type 是数组，需手动提取 */
        {
            const char *tp = strstr(content, "\"@type\"");
            if (tp) {
                tp = strchr(tp, '[');
                if (tp) {
                    tp++;
                    const char *end_b = strchr(tp, ']');
                    if (end_b) {
                        size_t tlen = (size_t)(end_b - tp);
                        if (tlen >= sizeof(type_str)) tlen = sizeof(type_str) - 1;
                        memcpy(type_str, tp, tlen);
                    }
                }
            }
        }

        free(content);

        if (has_geo && lng >= min_lng && lng <= max_lng &&
            lat >= min_lat && lat <= max_lat) {
            char escaped_title[512], escaped_id[512], escaped_type[512];
            json_str_escape(escaped_title, title, sizeof(escaped_title));
            json_str_escape(escaped_id, id_str, sizeof(escaped_id));
            json_str_escape(escaped_type, type_str, sizeof(escaped_type));

            /* 取 @type 数组的第一个元素（简化） */
            char single_type[128] = {0};
            const char *tp = strchr(type_str, '"');
            if (tp) {
                tp++;
                const char *end_tp = strchr(tp, '"');
                if (end_tp) {
                    size_t tlen = (size_t)(end_tp - tp);
                    if (tlen >= sizeof(single_type)) tlen = sizeof(single_type) - 1;
                    memcpy(single_type, tp, tlen);
                }
            }

            char item[1024];
            snprintf(item, sizeof(item),
                "%s{\"urn\":\"%s\",\"location\":[%.6f,%.6f],"
                "\"type\":\"%s\",\"title\":\"%s\"}",
                first ? "" : ",",
                escaped_id, lng, lat, single_type, escaped_title);
            strcat_s(result, sizeof(result), item);
            first = 0;
        }
    } while (FindNextFileA(hFind, &fd_data));
    FindClose(hFind);

    strcat_s(result, sizeof(result), "]");
    send_response(fd, 200, "application/json", result);
}

/* ================================================================
 *  5. GET /api/v1/things/:urn
 * ================================================================ */
static void handle_thing_td(SOCKET fd, const char *path,
                             const char *things_dir) {
    /* 从 path 中提取 URN：/api/v1/things/urn:platform:thing:xxx */
    const char *prefix = "/api/v1/things/";
    const char *urn = strstr(path, prefix);
    if (!urn) {
        send_response(fd, 404, "application/json",
            "{\"error\":\"Thing not found\"}");
        return;
    }
    urn += strlen(prefix);

    /* 去除查询参数 */
    char urn_clean[256];
    strncpy_s(urn_clean, sizeof(urn_clean), urn, _TRUNCATE);
    char *q = strchr(urn_clean, '?');
    if (q) *q = '\0';

    /* URL 解码（前端 encodeURIComponent 会把 : 编码为 %3A） */
    char urn_decoded[256];
    url_decode(urn_decoded, urn_clean, sizeof(urn_decoded));

    /* 取 URN 最后一段作为文件名 */
    char file_name[128];
    const char *last_colon = strrchr(urn_decoded, ':');
    if (last_colon)
        snprintf(file_name, sizeof(file_name), "%s.json", last_colon + 1);
    else
        snprintf(file_name, sizeof(file_name), "%s.json", urn_decoded);

    char file_path[MAX_PATH_LEN];
    make_things_path(file_path, sizeof(file_path), things_dir, "TD", file_name);

    size_t file_len = 0;
    char *content = read_file_all(file_path, &file_len);
    if (!content) {
        send_response(fd, 404, "application/json",
            "{\"error\":\"Thing not found\"}");
        return;
    }

    /* 直接返回 TD JSON */
    telemetry_logf("RESP", "HTTP 200 application/json | TD:%s (len=%zu)", file_name, file_len);
    char header[1024];
    snprintf(header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Connection: close\r\n"
        "Content-Length: %zu\r\n\r\n", file_len);
    send(fd, header, (int)strlen(header), 0);
    send(fd, content, (int)file_len, 0);
    free(content);
}

/* ================================================================
 *  6. GET /api/v1/proxy/things/:urn/properties/:prop
 * ================================================================ */
static void handle_proxy_property(SOCKET fd, const char *path,
                                    const char *things_dir) {
    if (strstr(path, "remainingSpaces")) {
        int val = parking_spaces_snapshot();
        char resp[32];
        snprintf(resp, sizeof(resp), "%d", val);
        send_response(fd, 200, "application/json", resp);
        telemetry_logf("PROXY", "停车场剩余车位=%d", val);
    } else if (strstr(path, "peopleCount")) {
        int val = canteen_count_snapshot();
        char resp[32];
        snprintf(resp, sizeof(resp), "%d", val);
        send_response(fd, 200, "application/json", resp);
        telemetry_logf("PROXY", "食堂人数=%d", val);
    } else if (strstr(path, "todayMenu")) {
        /* 从文件读取菜谱 HTML */
        telemetry_logf("RESP", "HTTP 200 text/html | todayMenu (from file)");
        char menu_path[MAX_PATH_LEN];
        snprintf(menu_path, sizeof(menu_path), "%s/../mock-data/menu.html", things_dir);

        size_t file_len = 0;
        char *html = read_file_all(menu_path, &file_len);
        if (!html) {
            send_response(fd, 404, "text/plain", "Menu not found");
            return;
        }

        char header[512];
        snprintf(header, sizeof(header),
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Connection: close\r\n"
            "Content-Length: %zu\r\n\r\n", file_len);
        send(fd, header, (int)strlen(header), 0);
        send(fd, html, (int)file_len, 0);
        free(html);
    } else {
        send_response(fd, 404, "application/json",
            "{\"error\":\"Property not found\"}");
    }
}

/* ================================================================
 *  路由分发
 * ================================================================ */
int tb_dispatch(SOCKET client_fd, const char *method, const char *path,
                const char *req, int req_len, const char *client_ip,
                const char *things_dir) {
    (void)client_ip; /* 日志已在 pool_worker 中写入 */

    /* OPTIONS 预检请求（CORS） */
    if (strcmp(method, "OPTIONS") == 0) {
        telemetry_logf("RESP", "HTTP 204 No Content | CORS preflight for %s", path);
        const char *resp =
            "HTTP/1.1 204 No Content\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
            "Access-Control-Allow-Headers: Content-Type, Authorization\r\n"
            "Connection: close\r\n"
            "Content-Length: 0\r\n\r\n";
        send(client_fd, resp, (int)strlen(resp), 0);
        return 0;
    }

    /* POST /api/v1/auth/login */
    if (strcmp(method, "POST") == 0 &&
        strncmp(path, "/api/v1/auth/login", 19) == 0) {
        handle_auth_login(client_fd, req, req_len);
        return 0;
    }

    /* GET /api/v1/namespace/children */
    if (strncmp(path, "/api/v1/namespace/children", 26) == 0) {
        handle_namespace_children(client_fd, path, things_dir);
        return 0;
    }

    /* GET /api/v1/things/search */
    if (strncmp(path, "/api/v1/things/search", 21) == 0) {
        handle_things_search(client_fd, path, things_dir);
        return 0;
    }

    /* GET /api/v1/things/geo */
    if (strncmp(path, "/api/v1/things/geo", 18) == 0) {
        handle_things_geo(client_fd, path, things_dir);
        return 0;
    }

    /* GET /api/v1/proxy/things/:urn/properties/:prop */
    if (strncmp(path, "/api/v1/proxy/things/", 21) == 0) {
        handle_proxy_property(client_fd, path, things_dir);
        return 0;
    }

    /* GET /api/v1/things/:urn (注意：要放在 /things/search 和 /things/geo 之后) */
    if (strncmp(path, "/api/v1/things/", 15) == 0) {
        handle_thing_td(client_fd, path, things_dir);
        return 0;
    }

    /* 未匹配 */
    return -1;
}

/* ================================================================
 *  WebSocket 推送会话处理
 * ================================================================ */
int tb_ws_session(SOCKET fd, const char *path, const char *client_ip) {
    mock_lock_init();

    if (strstr(path, "/events/peopleCount")) {
        /* 大楼闸门人数推送 */
        int gate_count = 100;
        int gate_state = 0; /* 0:+ 1:0 2:- */
        time_t state_switch = time(NULL);
        telemetry_logf("WS_PUSH", "peopleCount 通道建立 ip=%s", client_ip);

        while (1) {
            /* 每 10 秒切换状态 */
            time_t now = time(NULL);
            if (now - state_switch >= 10) {
                gate_state = (gate_state + 1) % 3;
                state_switch = now;
            }

            /* 500ms 推送 */
            Sleep(500);

            int diff = 0;
            if (gate_state == 0) diff = rand() % 3;       /* 0,1,2 */
            else if (gate_state == 2) diff = -(rand() % 3); /* -0,-1,-2 */

            if (diff != 0 || gate_state == 1) {
                gate_count += diff;
                if (gate_count < 0) gate_count = 0;
                if (gate_count > 200) gate_count = 200;

                char payload[32];
                snprintf(payload, sizeof(payload), "%d", gate_count);
                if (ws_send_text(fd, payload) != 0) {
                    telemetry_logf("WS_CLOSE", "peopleCount 客户端断开 ip=%s", client_ip);
                    break;
                }
            }
        }
        return 0;
    }

    if (strstr(path, "/events/videoStream")) {
        /* 视频流模拟：发送一张静态 SVG 占位图，然后保持连接 */
        telemetry_logf("WS_PUSH", "videoStream 通道建立 ip=%s", client_ip);
        const char *svg =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"640\" height=\"360\">"
            "<rect width=\"640\" height=\"360\" fill=\"#1a1a2e\"/>"
            "<text x=\"320\" y=\"160\" text-anchor=\"middle\" fill=\"#e94560\" "
            "font-size=\"28\" font-family=\"sans-serif\">"
            "📹 视频流模拟 (C 服务)</text>"
            "<text x=\"320\" y=\"210\" text-anchor=\"middle\" fill=\"#888\" "
            "font-size=\"14\" font-family=\"sans-serif\">"
            "视频流功能需 FFmpeg 支持</text></svg>";

        /* 转为 base64 */
        static const char b64_table[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        size_t svg_len = strlen(svg);
        char b64[4096] = {0};
        size_t b64_idx = 0;
        for (size_t i = 0; i < svg_len; i += 3) {
            unsigned int v = 0;
            int rem = (int)(svg_len - i);
            v |= (unsigned int)((unsigned char)svg[i]) << 16;
            if (rem > 1) v |= (unsigned int)((unsigned char)svg[i+1]) << 8;
            if (rem > 2) v |= (unsigned int)(unsigned char)svg[i+2];
            for (int j = 0; j < 4 && b64_idx < sizeof(b64) - 2; j++) {
                if (j <= rem)
                    b64[b64_idx++] = b64_table[(v >> (18 - 6*j)) & 0x3F];
                else
                    b64[b64_idx++] = '=';
            }
        }

        char frame[8192];
        snprintf(frame, sizeof(frame),
            "{\"t\":\"svg+xml\",\"d\":\"%s\"}", b64);

        if (ws_send_text(fd, frame) != 0) {
            telemetry_logf("WS_CLOSE", "videoStream 发送失败 ip=%s", client_ip);
            return -1;
        }

        /* 保持连接，每 2 秒发送同一帧 */
        while (1) {
            Sleep(2000);
            if (ws_send_text(fd, frame) != 0) {
                telemetry_logf("WS_CLOSE", "videoStream 客户端断开 ip=%s", client_ip);
                break;
            }
        }
        return 0;
    }

    /* 不支持的 WS 端点 */
    return -1;
}
