#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "http_handler.h"
#include "net_utils.h"
#include "json_parse.h"
#include "db_queries.h"
#include "telemetry.h"

#define WS_MAX_PAYLOAD 65535
#define RESP_BUFFER_SIZE 65536

static int http_content_length(const char *req) {
    const char *pos = strstr(req, "Content-Length:");
    if (!pos) {
        return -1;
    }
    pos += strlen("Content-Length:");
    while (*pos == ' ' || *pos == '\t') {
        ++pos;
    }
    return atoi(pos);
}

static const char *http_body_ptr(const char *req) {
    const char *pos = strstr(req, "\r\n\r\n");
    if (!pos) {
        return NULL;
    }
    return pos + 4;
}

void send_response(SOCKET client_fd, int code, const char *content_type, const char *body) {
    const char *status_text;
    switch (code) {
        case 200: status_text = "OK"; break;
        case 204: status_text = "No Content"; break;
        case 400: status_text = "Bad Request"; break;
        case 404: status_text = "Not Found"; break;
        case 500: status_text = "Internal Server Error"; break;
        default:  status_text = "Unknown"; break;
    }
    int body_len = (int)strlen(body);

    /* 日志：截断过长 body 防止刷屏 */
    char log_preview[256] = {0};
    if (body && body_len > 0) {
        int preview_len = body_len > 200 ? 200 : body_len;
        /* Do not cut a UTF-8 character in the log preview. */
        while (preview_len > 0 && ((unsigned char)body[preview_len] & 0xc0) == 0x80) {
            --preview_len;
        }
        memcpy(log_preview, body, (size_t)preview_len);
        if (body_len > 200) platform_str_append(log_preview, sizeof(log_preview), "...");
    }
    telemetry_logf("RESP", "HTTP %d %s | %s", code, content_type, log_preview);

    char header[1024] = {0};
    snprintf(header, sizeof(header),
             "HTTP/1.1 %d %s\r\n"
             "Content-Type: %s; charset=utf-8\r\n"
             "Access-Control-Allow-Origin: *\r\n"
             "Connection: close\r\n"
             "Content-Length: %d\r\n\r\n",
             code, status_text, content_type, body_len);
    if (send_all(client_fd, header, strlen(header)) == 0) {
        send_all(client_fd, body, (size_t)body_len);
    }
}

void send_file(SOCKET client_fd, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        send_response(client_fd, 404, "text/plain", "Not Found");
        return;
    }

    fseek(fp, 0, SEEK_END);
    long len = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (len <= 0 || len > (long)RESP_BUFFER_SIZE) {
        fclose(fp);
        send_response(client_fd, 404, "text/plain", "File too large");
        return;
    }

    char *content = (char *)calloc((size_t)len + 1, 1);
    if (!content) {
        fclose(fp);
        send_response(client_fd, 404, "text/plain", "Out of memory");
        return;
    }

    fread(content, 1, (size_t)len, fp);
    fclose(fp);
    send_response(client_fd, 200, "text/html", content);
    free(content);
}

int http_handle_post_thing(SOCKET client_fd, const char *req, int req_len, sqlite3 *db, const char *client_ip) {
    int content_length = http_content_length(req);
    if (content_length <= 0 || content_length > WS_MAX_PAYLOAD) {
        send_response(client_fd, 400, "application/json", "{\"ok\":false,\"error\":\"invalid_content_length\"}");
        return -1;
    }

    const char *body_ptr = http_body_ptr(req);
    if (!body_ptr) {
        send_response(client_fd, 400, "application/json", "{\"ok\":false,\"error\":\"missing_body\"}");
        return -1;
    }

    int header_len = (int)(body_ptr - req);
    int available = req_len - header_len;

    char *body = (char *)calloc((size_t)content_length + 1, 1);
    if (!body) {
        send_response(client_fd, 500, "application/json", "{\"ok\":false,\"error\":\"out_of_memory\"}");
        return -1;
    }

    int to_copy = available > content_length ? content_length : available;
    if (to_copy > 0) {
        memcpy(body, body_ptr, (size_t)to_copy);
    }

    int remaining = content_length - to_copy;
    if (remaining > 0) {
        if (recv_all(client_fd, (unsigned char *)body + to_copy, (size_t)remaining) != 0) {
            free(body);
            send_response(client_fd, 400, "application/json", "{\"ok\":false,\"error\":\"body_read_failed\"}");
            return -1;
        }
    }

    物功能表 thing;
    物功能项 *items = NULL;
    uint16_t item_count = 0;
    数据访问层 dao;
    dao.db = db;

    if (ws_payload_to_thing(body, &thing, &items, &item_count) == 0) {
        thing.物功能列表 = items;
        thing.物功能数量 = item_count;
        if (增加物功能表(&dao, &thing) == 0) {
            send_response(client_fd, 200, "application/json", "{\"ok\":true,\"status\":\"inserted\"}");
        } else {
            ws_insert_message(db, client_ip, body);
            send_response(client_fd, 200, "application/json", "{\"ok\":false,\"status\":\"stored_raw\"}");
        }
    } else {
        ws_insert_message(db, client_ip, body);
        send_response(client_fd, 200, "application/json", "{\"ok\":false,\"status\":\"stored_raw\"}");
    }

    free(items);
    free(body);
    return 0;
}
