#ifndef WUGUAN_WS_HANDLER_H
#define WUGUAN_WS_HANDLER_H

#include <winsock2.h>
#include "../sqlite3.h"

int ws_handshake(SOCKET fd, const char *req);
int ws_handle_session(SOCKET fd, sqlite3 *db, const char *client_ip);
int ws_send_text(SOCKET fd, const char *text);

#endif
