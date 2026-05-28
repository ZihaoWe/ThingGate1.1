#include "thing.h"
#include <stdio.h>
#include <stdlib.h>
#include "sqlite3.h"

static void 复制文本(char *dst, size_t dst_size, const unsigned char *src) {
    if (dst == NULL || dst_size == 0) {
        return;
    }

    if (src == NULL) {
        dst[0] = '\0';
        return;
    }

    snprintf(dst, dst_size, "%s", (const char *)src);
}
// 初始化数据库
int 初始化数据库(数据访问层 *dao, const char *db_path) {

    if (sqlite3_open(db_path, &dao->db) != SQLITE_OK) {
        printf("数据库打开失败: %s\n", sqlite3_errmsg(dao->db));
        return -1;
    }

    char *err = NULL;
    if (sqlite3_exec(dao->db, "PRAGMA foreign_keys = ON;", NULL, NULL, &err) != SQLITE_OK) {
        printf("开启外键约束失败: %s\n", err);
        sqlite3_free(err);
        sqlite3_close(dao->db);
        return -1;
    }

    if (创建物功能表(dao) != 0) {
        printf("创建物功能表失败：: %s\n", sqlite3_errmsg(dao->db));
        return -1;
    }

    printf("数据库初始化完成（物表 + 功能表项，已开启外键约束）\n");
    return 0;
}

int 创建物功能表(const 数据访问层 *dao) {
    char *err = NULL;

    // 1、 物表（父表 主表）
    const char *sql1 =
        "CREATE TABLE IF NOT EXISTS 物表 ("
        "物名 TEXT PRIMARY KEY,"
        "物类型 TEXT,"
        "物通信地址 TEXT,"
        "物管理者 TEXT,"
        "营业执照 TEXT,"
        "物功能表名 TEXT,"
        "物功能表版本号 TEXT,"
        "上次更新时间 INTEGER,"
        "户籍地址 TEXT,"
        "物理地址 TEXT,"
        "关键词 TEXT,"
        "描述 TEXT,"
        "动作 TEXT,"
        "事件 TEXT,"
        "数据来源 TEXT);";

    if (sqlite3_exec(dao->db, sql1, NULL, NULL, &err) != SQLITE_OK) {
        printf("创建物表失败: %s\n", err);
        sqlite3_free(err);
        return -1;
    }

    // 2、 功能表项（子表）【新增完整外键约束 + 级联删除】
    const char *sql2 =
        "CREATE TABLE IF NOT EXISTS 功能表项 ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "表名 TEXT,"
        "表版本号 TEXT,"
        "变量名称 TEXT,"
        "变量类型 TEXT,"
        "数据类型 TEXT,"
        "动态频率 TEXT,"
        "URL TEXT,"
        "描述 TEXT,"
        "数据组件 TEXT,"
        // 复合外键：同时关联 物表.物名 + 物表.物功能表版本号
        "FOREIGN KEY (表名, 表版本号) REFERENCES 物表(物名, 物功能表版本号)"
        " ON DELETE CASCADE"    // 父表数据删除，子表自动全部删除
        " ON UPDATE CASCADE"    // 父表主键更新，子表自动同步更新
        ");";

    if (sqlite3_exec(dao->db, sql2, NULL, NULL, &err) != SQLITE_OK) {
        printf("创建功能表失败: %s\n", err);
        sqlite3_free(err);
        return -1;
    }

    return 0;
}

// 插入物功能表
int 增加物功能表(const 数据访问层 *dao, const 物功能表 *thing) {
    if (dao == NULL || dao->db == NULL || thing == NULL || thing->物名[0] == '\0') {
        return -1;
    }

    char *err = NULL;
    if (sqlite3_exec(dao->db, "BEGIN TRANSACTION;", NULL, NULL, &err) != SQLITE_OK) {
        printf("开启事务失败: %s\n", err);
        sqlite3_free(err);
        return -1;
    }

    const char *sql_物表 =
        "INSERT INTO 物表 ("
        "物名, 物类型, 物通信地址, 物管理者, 营业执照, 物功能表名, 物功能表版本号, "
        "上次更新时间, 户籍地址, 物理地址, 关键词, 描述, 动作, 事件, 数据来源"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

    sqlite3_stmt *stmt_物表 = NULL;
    if (sqlite3_prepare_v2(dao->db, sql_物表, -1, &stmt_物表, NULL) != SQLITE_OK) {
        printf("准备物表插入语句失败: %s\n", sqlite3_errmsg(dao->db));
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }

    sqlite3_bind_text(stmt_物表, 1, thing->物名, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt_物表, 2, thing->物类型);
    sqlite3_bind_text(stmt_物表, 3, thing->物通信地址, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 4, thing->物管理者, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 5, thing->营业执照, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 6, thing->物名, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 7, thing->物功能表版本号, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt_物表, 8, (sqlite3_int64)thing->上次更新时间);
    sqlite3_bind_text(stmt_物表, 9, thing->户籍地址, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 10, thing->物理地址, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 11, thing->关键词, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 12, thing->描述, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_物表, 13, "", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt_物表, 14, "", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt_物表, 15, thing->数据来源, -1, SQLITE_TRANSIENT);

    if (sqlite3_step(stmt_物表) != SQLITE_DONE) {
        printf("插入物表失败: %s\n", sqlite3_errmsg(dao->db));
        sqlite3_finalize(stmt_物表);
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }
    sqlite3_finalize(stmt_物表);

    if (thing->物功能数量 > 0 && thing->物功能列表 != NULL) {
        const char *sql_功能项 =
            "INSERT INTO 功能表项 ("
            "表名, 表版本号, 变量名称, 变量类型, 数据类型, 动态频率, URL, 描述, 数据组件"
            ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);";

        sqlite3_stmt *stmt_功能项 = NULL;
        if (sqlite3_prepare_v2(dao->db, sql_功能项, -1, &stmt_功能项, NULL) != SQLITE_OK) {
            printf("准备功能表项插入语句失败: %s\n", sqlite3_errmsg(dao->db));
            sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
            return -1;
        }

        for (uint16_t i = 0; i < thing->物功能数量; ++i) {
            const 物功能项 *item = &thing->物功能列表[i];

            sqlite3_bind_text(stmt_功能项, 1, thing->物名, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt_功能项, 2, thing->物功能表版本号, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt_功能项, 3, item->变量名称, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(stmt_功能项, 4, item->变量类型);
            sqlite3_bind_int(stmt_功能项, 5, item->数据类型);
            sqlite3_bind_int64(stmt_功能项, 6, item->动态频率);
            sqlite3_bind_text(stmt_功能项, 7, item->统一资源路径, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt_功能项, 8, item->描述, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt_功能项, 9, item->数据组件, -1, SQLITE_TRANSIENT);

            if (sqlite3_step(stmt_功能项) != SQLITE_DONE) {
                printf("插入功能表项失败: %s\n", sqlite3_errmsg(dao->db));
                sqlite3_finalize(stmt_功能项);
                sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
                return -1;
            }

            sqlite3_reset(stmt_功能项);
            sqlite3_clear_bindings(stmt_功能项);
        }

        sqlite3_finalize(stmt_功能项);
    }

    if (sqlite3_exec(dao->db, "COMMIT;", NULL, NULL, &err) != SQLITE_OK) {
        printf("提交事务失败: %s\n", err);
        sqlite3_free(err);
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }

    return 0;
}

// 查询物功能表
物功能表* 查找物功能表(const 数据访问层 *dao, const char *物名) {
    if (dao == NULL || dao->db == NULL || 物名 == NULL) {
        return NULL;
    }

    const char *sql_物表 =
        "SELECT 物名, 物类型, 物通信地址, 物管理者, 营业执照, 物功能表版本号, "
        "上次更新时间, 户籍地址, 物理地址, 关键词, 描述, 数据来源 "
        "FROM 物表 WHERE 物名=?;";

    sqlite3_stmt *stmt_物表 = NULL;
    if (sqlite3_prepare_v2(dao->db, sql_物表, -1, &stmt_物表, NULL) != SQLITE_OK) {
        printf("准备物表查询语句失败: %s\n", sqlite3_errmsg(dao->db));
        return NULL;
    }

    sqlite3_bind_text(stmt_物表, 1, 物名, -1, SQLITE_TRANSIENT);

    if (sqlite3_step(stmt_物表) != SQLITE_ROW) {
        sqlite3_finalize(stmt_物表);
        return NULL;
    }

    物功能表 *thing = (物功能表 *)calloc(1, sizeof(物功能表));
    if (thing == NULL) {
        sqlite3_finalize(stmt_物表);
        return NULL;
    }

    复制文本(thing->物名, sizeof(thing->物名), sqlite3_column_text(stmt_物表, 0));
    thing->物类型 = (物类型)sqlite3_column_int(stmt_物表, 1);
    复制文本(thing->物通信地址, sizeof(thing->物通信地址), sqlite3_column_text(stmt_物表, 2));
    复制文本(thing->物管理者, sizeof(thing->物管理者), sqlite3_column_text(stmt_物表, 3));
    复制文本(thing->营业执照, sizeof(thing->营业执照), sqlite3_column_text(stmt_物表, 4));
    复制文本(thing->物功能表版本号, sizeof(thing->物功能表版本号), sqlite3_column_text(stmt_物表, 5));
    thing->上次更新时间 = (time_t)sqlite3_column_int64(stmt_物表, 6);
    复制文本(thing->户籍地址, sizeof(thing->户籍地址), sqlite3_column_text(stmt_物表, 7));
    复制文本(thing->物理地址, sizeof(thing->物理地址), sqlite3_column_text(stmt_物表, 8));
    复制文本(thing->关键词, sizeof(thing->关键词), sqlite3_column_text(stmt_物表, 9));
    复制文本(thing->描述, sizeof(thing->描述), sqlite3_column_text(stmt_物表, 10));
    复制文本(thing->数据来源, sizeof(thing->数据来源), sqlite3_column_text(stmt_物表, 11));

    sqlite3_finalize(stmt_物表);

    const char *sql_count =
        "SELECT COUNT(*) FROM 功能表项 WHERE 表名=? AND 表版本号=?;";

    sqlite3_stmt *stmt_count = NULL;
    if (sqlite3_prepare_v2(dao->db, sql_count, -1, &stmt_count, NULL) != SQLITE_OK) {
        printf("准备功能表项计数语句失败: %s\n", sqlite3_errmsg(dao->db));
        free(thing);
        return NULL;
    }

    sqlite3_bind_text(stmt_count, 1, thing->物名, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_count, 2, thing->物功能表版本号, -1, SQLITE_TRANSIENT);

    int item_count = 0;
    if (sqlite3_step(stmt_count) == SQLITE_ROW) {
        item_count = sqlite3_column_int(stmt_count, 0);
    }
    sqlite3_finalize(stmt_count);

    if (item_count <= 0) {
        return thing;
    }

    thing->物功能列表 = (物功能项 *)calloc((size_t)item_count, sizeof(物功能项));
    if (thing->物功能列表 == NULL) {
        free(thing);
        return NULL;
    }
    thing->物功能数量 = (uint16_t)item_count;

    const char *sql_功能项 =
        "SELECT 变量名称, 变量类型, 数据类型, 动态频率, URL, 描述, 数据组件 "
        "FROM 功能表项 WHERE 表名=? AND 表版本号=? ORDER BY id;";

    sqlite3_stmt *stmt_功能项 = NULL;
    if (sqlite3_prepare_v2(dao->db, sql_功能项, -1, &stmt_功能项, NULL) != SQLITE_OK) {
        printf("准备功能表项查询语句失败: %s\n", sqlite3_errmsg(dao->db));
        free(thing->物功能列表);
        free(thing);
        return NULL;
    }

    sqlite3_bind_text(stmt_功能项, 1, thing->物名, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt_功能项, 2, thing->物功能表版本号, -1, SQLITE_TRANSIENT);

    int i = 0;
    while (sqlite3_step(stmt_功能项) == SQLITE_ROW && i < item_count) {
        物功能项 *item = &thing->物功能列表[i];
        复制文本(item->变量名称, sizeof(item->变量名称), sqlite3_column_text(stmt_功能项, 0));
        item->变量类型 = (变量类型)sqlite3_column_int(stmt_功能项, 1);
        item->数据类型 = (数据类型)sqlite3_column_int(stmt_功能项, 2);
        item->动态频率 = (uint32_t)sqlite3_column_int64(stmt_功能项, 3);
        复制文本(item->统一资源路径, sizeof(item->统一资源路径), sqlite3_column_text(stmt_功能项, 4));
        复制文本(item->描述, sizeof(item->描述), sqlite3_column_text(stmt_功能项, 5));
        复制文本(item->数据组件, sizeof(item->数据组件), sqlite3_column_text(stmt_功能项, 6));
        i++;
    }

    sqlite3_finalize(stmt_功能项);
    return thing;
}

// 删除
int 删除物功能表(数据访问层 *dao, const char *物名) {
    if (dao == NULL || dao->db == NULL || 物名 == NULL) {
        return -1;
    }

    char *err = NULL;
    if (sqlite3_exec(dao->db, "BEGIN TRANSACTION;", NULL, NULL, &err) != SQLITE_OK) {
        printf("开启事务失败: %s\n", err);
        sqlite3_free(err);
        return -1;
    }

    const char *sql_删除功能项 = "DELETE FROM 功能表项 WHERE 表名=?;";
    sqlite3_stmt *stmt_删除功能项 = NULL;
    if (sqlite3_prepare_v2(dao->db, sql_删除功能项, -1, &stmt_删除功能项, NULL) != SQLITE_OK) {
        printf("准备删除功能表项语句失败: %s\n", sqlite3_errmsg(dao->db));
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }
    sqlite3_bind_text(stmt_删除功能项, 1, 物名, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt_删除功能项) != SQLITE_DONE) {
        printf("删除功能表项失败: %s\n", sqlite3_errmsg(dao->db));
        sqlite3_finalize(stmt_删除功能项);
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }
    sqlite3_finalize(stmt_删除功能项);

    const char *sql_删除物表 = "DELETE FROM 物表 WHERE 物名=?;";
    sqlite3_stmt *stmt_删除物表 = NULL;
    if (sqlite3_prepare_v2(dao->db, sql_删除物表, -1, &stmt_删除物表, NULL) != SQLITE_OK) {
        printf("准备删除物表语句失败: %s\n", sqlite3_errmsg(dao->db));
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }
    sqlite3_bind_text(stmt_删除物表, 1, 物名, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt_删除物表) != SQLITE_DONE) {
        printf("删除物表记录失败: %s\n", sqlite3_errmsg(dao->db));
        sqlite3_finalize(stmt_删除物表);
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }

    int change_count = sqlite3_changes(dao->db);
    sqlite3_finalize(stmt_删除物表);

    if (sqlite3_exec(dao->db, "COMMIT;", NULL, NULL, &err) != SQLITE_OK) {
        printf("提交事务失败: %s\n", err);
        sqlite3_free(err);
        sqlite3_exec(dao->db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }

    return change_count > 0 ? 0 : -1;
}

// 关闭
void 关闭数据库(const 数据访问层 *dao) {
    sqlite3_close(dao->db);
}