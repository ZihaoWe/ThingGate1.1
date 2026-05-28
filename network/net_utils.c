#include <winsock2.h>
#include "net_utils.h"

int recv_all(SOCKET fd, unsigned char *buf, size_t len) {
    size_t received = 0;
    while (received < len) {
        int n = recv(fd, (char *)buf + received, (int)(len - received), 0);
        if (n <= 0) {
            return -1;
        }
        received += (size_t)n;
    }
    return 0;
}
