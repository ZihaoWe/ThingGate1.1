#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "network/platform.h"
#include "store/thing.h"
#include "network/server.h"

/* 自动查找 ThingBrowser 数据目录 */
static void find_things_dir(char *out, size_t out_size) {
    /* 按优先级尝试多个路径 */
    const char *candidates[] = {
        "things",                              /* 项目根目录下的 things/ */
        "ThingBrowser-main/backend/things",     /* ThingBrowser 子项目 */
        "../things",                           /* 从构建目录向上 */
    };
    for (int i = 0; i < 3; i++) {
        if (platform_is_directory(candidates[i])) {
            strncpy(out, candidates[i], out_size - 1);
            return;
        }
    }
    /* 默认 */
    strncpy(out, "things", out_size - 1);
}

int main(int argc, char *argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
    setvbuf(stdout, NULL, _IONBF, 0);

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
