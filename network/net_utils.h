#ifndef WUGUAN_NET_UTILS_H
#define WUGUAN_NET_UTILS_H

#include <winsock2.h>
#include <stddef.h>

int recv_all(SOCKET fd, unsigned char *buf, size_t len);

#endif
