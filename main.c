#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
#include "store/thing.h"
#include "network/server.h"

/* 自动查找 ThingBrowser 数据目录 */
static void find_things_dir(char *out, size_t out_size) {
    /* 尝试多个可能的路径 */
    const char *candidates[] = {
        "ThingBrowser-main\\backend\\things",
        "..\\ThingBrowser-main\\backend\\things",
    };
    for (int i = 0; i < 2; i++) {
        DWORD attr = GetFileAttributesA(candidates[i]);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            strncpy(out, candidates[i], out_size - 1);
            return;
        }
    }
    /* 默认使用项目根路径 */
    strncpy(out, "ThingBrowser-main\\backend\\things", out_size - 1);
}

int main(int argc, char *argv[]) {
    SetConsoleOutputCP(65001);
    setvbuf(stdout, NULL, _IOFBF, 1024);

    数据访问层 dao;

    char things_dir[512] = {0};
    /* 优先从命令行读取数据目录: main.exe <things_dir> */
    if (argc >= 2) {
        strncpy(things_dir, argv[1], sizeof(things_dir) - 1);
    } else {
        find_things_dir(things_dir, sizeof(things_dir));
    }
    printf("ThingBrowser data dir: %s\n", things_dir);

    // 实验阶段：启动服务
    int server_exit_code = server_run("thing.db", ".", things_dir);

    return server_exit_code;
}