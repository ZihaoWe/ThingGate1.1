//
// Created by 33856 on 2026/4/15.
//

#ifndef C_MOUNT_H
#define C_MOUNT_H

#include <time.h>
#include "../store/thing.h"

typedef struct {
    char 物名[64];
    int 物类型;
    char 地址[128];
    int TTL;   // -1 表示静态设备
} 挂载请求;

int 处理挂载请求(数据访问层 *dao, 挂载请求 *req);

#endif //C_MOUNT_H