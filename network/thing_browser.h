#ifndef WUGUAN_THING_BROWSER_H
#define WUGUAN_THING_BROWSER_H

#include "platform.h"

/* ThingBrowser 统一入口：根据 method + path 分发到对应处理器 */
int tb_dispatch(SOCKET client_fd, const char *method, const char *path,
                const char *req, int req_len, const char *client_ip,
                const char *things_dir);

/* WebSocket 会话处理（长连接推送） */
int tb_ws_session(SOCKET fd, const char *path, const char *client_ip);

#endif
