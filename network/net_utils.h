#ifndef WUGUAN_NET_UTILS_H
#define WUGUAN_NET_UTILS_H

#include "platform.h"
#include <stddef.h>

int recv_all(SOCKET fd, unsigned char *buf, size_t len);
int send_all(SOCKET fd, const void *buf, size_t len);

#endif
