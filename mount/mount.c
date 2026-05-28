#include <stdio.h>
#include <string.h>
#include <time.h>
#include "mount.h"

int 处理挂载请求(数据访问层 *dao, 挂载请求 *req) {

    // 1. 参数检查
    if (!dao || !req) {
        printf("挂载失败：参数为空\n");
        return -1;
    }

    if (strlen(req->物名) == 0) {
        printf("挂载失败：物名为空\n");
        return -1;
    }

    // 2. 构造物功能表记录
    物功能表 record;

    memset(&record, 0, sizeof(record));

    strcpy(record.物名, req->物名);
    record.物类型 = req->物类型;
    strcpy(record.物通信地址, req->地址);
    strcpy(record.描述, "自动挂载设备");

    // ⭐ 关键：记录时间（用于TTL）
    // record.最后更新时间 = time(NULL);
    // record.TTL = req->TTL;

    // 3. 判断是否已存在（避免重复）
    物功能表 *exist = 查找物功能表(dao, req->物名);

    if (exist) {
        // 已存在 → 更新（心跳 / 重连）
        printf("设备已存在，执行更新\n");

        free(exist);

        // if (更新物功能表(dao, &record) != 0) {
        //     printf("更新失败\n");
        //     return -1;
        // }
    } else {
        // 不存在 → 新增
        printf("新设备挂载\n");

        if (增加物功能表(dao, &record) != 0) {
            printf("插入失败\n");
            return -1;
        }
    }

    printf("挂载成功：%s\n", req->物名);
    return 0;
}