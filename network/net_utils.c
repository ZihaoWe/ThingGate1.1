#include "platform.h"
#include "net_utils.h"
#include <errno.h>
#include <limits.h>

int send_all(SOCKET fd, const void *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        size_t remaining = len - sent;
        int chunk = remaining > INT_MAX ? INT_MAX : (int)remaining;
#ifdef _WIN32
        int n = send(fd, (const char *)buf + sent, chunk, 0);
        if (n < 0 && WSAGetLastError() == WSAEINTR) continue;
#else
        int n = (int)send(fd, (const char *)buf + sent, (size_t)chunk, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
#endif
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

int recv_all(SOCKET fd, unsigned char *buf, size_t len) {
    size_t received = 0;
    while (received < len) {
        int n = recv(fd, (char *)buf + received, (int)(len - received), 0);
#ifdef _WIN32
        if (n < 0 && WSAGetLastError() == WSAEINTR) continue;
#else
        if (n < 0 && errno == EINTR) continue;
#endif
        if (n <= 0) {
            return -1;
        }
        received += (size_t)n;
    }
    return 0;
}
