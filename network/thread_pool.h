#ifndef WUGUAN_THREAD_POOL_H
#define WUGUAN_THREAD_POOL_H

#include <winsock2.h>

void pool_start(int thread_count, const char *db_path, const char *web_root, const char *things_dir);
void pool_submit(SOCKET client_fd, const char *req, int req_len, const char *client_ip);

#endif
