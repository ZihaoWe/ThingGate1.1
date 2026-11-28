#ifndef WUGUAN_HTTP_HANDLER_H
#define WUGUAN_HTTP_HANDLER_H

#include "platform.h"
#include "../sqlite3.h"

void send_response(SOCKET client_fd, int code, const char *content_type, const char *body);
void send_file(SOCKET client_fd, const char *path);
int http_handle_post_thing(SOCKET client_fd, const char *req, int req_len, sqlite3 *db, const char *client_ip);

#endif
