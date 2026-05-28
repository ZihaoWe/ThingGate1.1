#include <stdio.h>
#include <string.h>
#include <time.h>
#include "db_queries.h"

static void append_text(char *dst, size_t dst_size, const char *src) {
    if (dst == NULL || src == NULL || dst_size == 0) {
        return;
    }
    size_t used = strlen(dst);
    if (used >= dst_size - 1) {
        return;
    }
    strncat(dst, src, dst_size - used - 1);
}

static void json_escape(const char *src, char *dst, size_t dst_size) {
    if (dst_size == 0) {
        return;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return;
    }

    for (size_t i = 0; src[i] != '\0'; ++i) {
        char c = src[i];
        if (c == '\\' || c == '"') {
            char tmp[3] = {'\\', c, '\0'};
            append_text(dst, dst_size, tmp);
        } else if (c == '\n') {
            append_text(dst, dst_size, "\\n");
        } else if (c == '\r') {
            append_text(dst, dst_size, "\\r");
        } else if (c == '\t') {
            append_text(dst, dst_size, "\\t");
        } else {
            char tmp[2] = {c, '\0'};
            append_text(dst, dst_size, tmp);
        }
    }
}

static const char *safe_text(sqlite3_stmt *stmt, int column) {
    const unsigned char *value = sqlite3_column_text(stmt, column);
    return value == NULL ? "" : (const char *)value;
}

static const char *thing_type_text(int type_value) {
    switch (type_value) {
        case 0: return "场所监控设备";
        case 1: return "引用设备";
        case 2: return "物关";
        case 3: return "传感器";
        case 4: return "执行器";
        default: return "未知";
    }
}

static const char *status_text_for_age(time_t age_seconds) {
    if (age_seconds <= 30) {
        return "online";
    }
    if (age_seconds <= 300) {
        return "warning";
    }
    return "offline";
}

static const char *variable_type_text(int value) {
    switch (value) {
        case 0: return "静态";
        case 1: return "动态";
        case 2: return "流型";
        case 3: return "事件";
        default: return "未知";
    }
}

static const char *data_type_text(int value) {
    switch (value) {
        case 1: return "字符型";
        case 2: return "块型";
        case 3: return "流型";
        default: return "未知";
    }
}

static int query_function_items(sqlite3 *db, const char *thing_name, const char *version, char *out, size_t out_size) {
    const char *sql =
        "SELECT 变量名称, 变量类型, 数据类型, 动态频率, URL, 描述, 数据组件 "
        "FROM 功能表项 WHERE 表名=? AND 表版本号=? ORDER BY id LIMIT 16;";
    sqlite3_stmt *stmt = NULL;
    out[0] = '\0';
    append_text(out, out_size, "[");

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        append_text(out, out_size, "]");
        return -1;
    }

    sqlite3_bind_text(stmt, 1, thing_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, version, -1, SQLITE_TRANSIENT);

    int first = 1;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        char name_escaped[256] = {0};
        char url_escaped[256] = {0};
        char desc_escaped[512] = {0};
        char component_escaped[128] = {0};
        json_escape(safe_text(stmt, 0), name_escaped, sizeof(name_escaped));
        json_escape(safe_text(stmt, 4), url_escaped, sizeof(url_escaped));
        json_escape(safe_text(stmt, 5), desc_escaped, sizeof(desc_escaped));
        json_escape(safe_text(stmt, 6), component_escaped, sizeof(component_escaped));

        char row[2048] = {0};
        snprintf(row, sizeof(row),
                 "%s{\"name\":\"%s\",\"variableType\":\"%s\",\"dataType\":\"%s\",\"frequency\":%d,\"url\":\"%s\",\"description\":\"%s\",\"component\":\"%s\"}",
                 first ? "" : ",",
                 name_escaped,
                 variable_type_text(sqlite3_column_int(stmt, 1)),
                 data_type_text(sqlite3_column_int(stmt, 2)),
                 sqlite3_column_int(stmt, 3),
                 url_escaped,
                 desc_escaped,
                 component_escaped);
        append_text(out, out_size, row);
        first = 0;
    }

    sqlite3_finalize(stmt);
    append_text(out, out_size, "]");
    return 0;
}

int ws_insert_message(sqlite3 *db, const char *client_ip, const char *payload) {
    const char *sql =
        "INSERT INTO ws_messages (received_at, client_ip, payload) VALUES (?, ?, ?);";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)time(NULL));
    sqlite3_bind_text(stmt, 2, client_ip ? client_ip : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, payload ? payload : "", -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int query_overview(sqlite3 *db, long connections, char *out, size_t out_size) {
    const char *sql = "SELECT COUNT(*), SUM(CASE WHEN (strftime('%s','now') - 上次更新时间) <= 30 THEN 1 ELSE 0 END) FROM 物表;";
    sqlite3_stmt *stmt = NULL;
    int devices = 0;
    int online = 0;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            devices = sqlite3_column_int(stmt, 0);
            online = sqlite3_column_int(stmt, 1);
        }
    }
    sqlite3_finalize(stmt);

    int throughput = online * 30 + (int)(time(NULL) % 50);

    snprintf(out, out_size,
             "{\"connections\":%d,\"devices\":%d,\"throughput\":%d,\"online\":%d}",
             (int)connections, devices, throughput, online);
    return 0;
}

int query_devices(sqlite3 *db, char *out, size_t out_size) {
    const char *sql =
        "SELECT "
        "  物名, 物类型, 物通信地址, 物管理者, 营业执照, 物功能表版本号, 上次更新时间, "
        "  户籍地址, 物理地址, 关键词, 描述, 数据来源, "
        "  (SELECT COUNT(*) FROM 功能表项 WHERE 表名 = 物表.物名 AND 表版本号 = 物表.物功能表版本号) AS 功能数量, "
        "  (SELECT 变量名称 FROM 功能表项 WHERE 表名 = 物表.物名 AND 表版本号 = 物表.物功能表版本号 ORDER BY id LIMIT 1) AS 首个功能名称, "
        "  (SELECT URL FROM 功能表项 WHERE 表名 = 物表.物名 AND 表版本号 = 物表.物功能表版本号 ORDER BY id LIMIT 1) AS 首个功能路径 "
        "FROM 物表 ORDER BY 上次更新时间 DESC LIMIT 64;";
    sqlite3_stmt *stmt = NULL;
    out[0] = '\0';
    append_text(out, out_size, "[");

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        append_text(out, out_size, "]");
        return -1;
    }

    int first = 1;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        time_t ts = (time_t)sqlite3_column_int64(stmt, 6);
        time_t age = time(NULL) - ts;
        const char *status = status_text_for_age(age);

        char name_escaped[256] = {0};
        char type_escaped[128] = {0};
        char addr_escaped[128] = {0};
        char manager_escaped[128] = {0};
        char license_escaped[256] = {0};
        char version_escaped[32] = {0};
        char home_escaped[256] = {0};
        char physical_escaped[256] = {0};
        char keywords_escaped[256] = {0};
        char desc_escaped[1024] = {0};
        char source_escaped[256] = {0};
        char first_func_escaped[128] = {0};
        char first_path_escaped[128] = {0};
        char functions_json[8192] = {0};
        char time_text[64] = {0};

        json_escape(safe_text(stmt, 0), name_escaped, sizeof(name_escaped));
        json_escape(thing_type_text(sqlite3_column_int(stmt, 1)), type_escaped, sizeof(type_escaped));
        json_escape(safe_text(stmt, 2), addr_escaped, sizeof(addr_escaped));
        json_escape(safe_text(stmt, 3), manager_escaped, sizeof(manager_escaped));
        json_escape(safe_text(stmt, 4), license_escaped, sizeof(license_escaped));
        json_escape(safe_text(stmt, 5), version_escaped, sizeof(version_escaped));
        json_escape(safe_text(stmt, 7), home_escaped, sizeof(home_escaped));
        json_escape(safe_text(stmt, 8), physical_escaped, sizeof(physical_escaped));
        json_escape(safe_text(stmt, 9), keywords_escaped, sizeof(keywords_escaped));
        json_escape(safe_text(stmt, 10), desc_escaped, sizeof(desc_escaped));
        json_escape(safe_text(stmt, 11), source_escaped, sizeof(source_escaped));
        json_escape(safe_text(stmt, 13), first_func_escaped, sizeof(first_func_escaped));
        json_escape(safe_text(stmt, 14), first_path_escaped, sizeof(first_path_escaped));
        query_function_items(db, safe_text(stmt, 0), safe_text(stmt, 5), functions_json, sizeof(functions_json));

        snprintf(time_text, sizeof(time_text), "%lld", (long long)ts);

        char row[16384] = {0};
        snprintf(row, sizeof(row),
                 "%s{"
                 "\"id\":\"%s\"," 
                 "\"thingName\":\"%s\"," 
                 "\"thingType\":\"%s\"," 
                 "\"thingTypeValue\":%d," 
                 "\"address\":\"%s\"," 
                 "\"manager\":\"%s\"," 
                 "\"license\":\"%s\"," 
                 "\"version\":\"%s\"," 
                 "\"updatedAt\":%s," 
                 "\"updatedAtText\":\"%s\"," 
                 "\"homeAddress\":\"%s\"," 
                 "\"physicalAddress\":\"%s\"," 
                 "\"keywords\":\"%s\"," 
                 "\"description\":\"%s\"," 
                 "\"source\":\"%s\"," 
                 "\"functionCount\":%d," 
                 "\"firstFunctionName\":\"%s\"," 
                 "\"firstFunctionPath\":\"%s\"," 
                 "\"functions\":%s," 
                 "\"status\":\"%s\"}",
                 first ? "" : ",",
                 name_escaped,
                 name_escaped,
                 type_escaped,
                 sqlite3_column_int(stmt, 1),
                 addr_escaped,
                 manager_escaped,
                 license_escaped,
                 version_escaped,
                 time_text,
                 time_text,
                 home_escaped,
                 physical_escaped,
                 keywords_escaped,
                 desc_escaped,
                 source_escaped,
                 sqlite3_column_int(stmt, 12),
                 first_func_escaped,
                 first_path_escaped,
                 functions_json,
                 status);
        append_text(out, out_size, row);
        first = 0;
    }

    sqlite3_finalize(stmt);
    append_text(out, out_size, "]");
    return 0;
}
