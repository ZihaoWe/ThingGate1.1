#include "platform.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include "../sqlite3.h"
#include "../store/thing.h"
#include "server.h"
#include "thread_pool.h"
#include "telemetry.h"

#define PORT 3000
#define MAX_PENDING_CLIENTS 1024
#define RECV_BUFFER_SIZE 4096
#define REQUEST_WAIT_MS 30000

/* poll owns idle sockets; the pool takes ownership after the first data arrives. */
int server_run(const char *db_path, const char *web_root, const char *things_dir) {
    sqlite3 *db = NULL;
    if (sqlite3_open(db_path, &db) != SQLITE_OK) {
        fprintf(stderr, "Database open failed: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return -1;
    }
    const char *sql = "CREATE TABLE IF NOT EXISTS ws_messages ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,received_at INTEGER,client_ip TEXT,payload TEXT);";
    if (sqlite3_exec(db, sql, NULL, NULL, NULL) != SQLITE_OK) {
        fprintf(stderr, "Database initialization failed: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return -1;
    }
    数据访问层 dao;
    dao.db = db;
    创建物功能表(&dao);
    sqlite3_close(db);

    SOCKET listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == INVALID_SOCKET) { perror("socket"); return -1; }
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PORT);
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(listener, SOMAXCONN) < 0) {
        perror("bind/listen");
        closesocket(listener);
        return -1;
    }
    int flags = fcntl(listener, F_GETFL, 0);
    if (flags < 0 || fcntl(listener, F_SETFL, flags | O_NONBLOCK) < 0) {
        perror("fcntl");
        closesocket(listener);
        return -1;
    }
    char log_path[1024];
    snprintf(log_path, sizeof(log_path), "%s/server.log", web_root);
    telemetry_init(log_path);
    if (pool_start(0, db_path, web_root, things_dir) != 0) {
        fprintf(stderr, "Could not start worker threads\n");
        closesocket(listener);
        return -1;
    }
    printf("HTTP/WS server listening on 0.0.0.0:%d\n", PORT);
    telemetry_logf("START", "server listening on %d", PORT);

    struct pollfd sockets[MAX_PENDING_CLIENTS + 1] = {{listener, POLLIN, 0}};
    char ips[MAX_PENDING_CLIENTS + 1][INET_ADDRSTRLEN];
    uint64_t accepted_at[MAX_PENDING_CLIENTS + 1] = {0};
    nfds_t count = 1;
    for (;;) {
        int ready = poll(sockets, count, 1000);
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            break;
        }
        if (sockets[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;
        /* Walk backwards so removal by swapping the last entry is safe. */
        for (nfds_t i = count; i-- > 1;) {
            int remove = 0, handed_off = 0;
            if (sockets[i].revents & POLLIN) {
                char request[RECV_BUFFER_SIZE];
                int n = (int)recv(sockets[i].fd, request, sizeof(request) - 1, MSG_DONTWAIT);
                if (n > 0) {
                    request[n] = '\0';
                    pool_submit(sockets[i].fd, request, n, ips[i]);
                    remove = handed_off = 1;
                } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                    remove = 1;
                }
            }
            if (!handed_off && ((sockets[i].revents & (POLLERR | POLLHUP | POLLNVAL)) ||
                platform_tick_ms() - accepted_at[i] >= REQUEST_WAIT_MS)) remove = 1;
            if (remove) {
                if (!handed_off) {
                    closesocket(sockets[i].fd);
                    telemetry_connection_dec();
                    telemetry_logf("CONN_CLOSE", "ip=%s", ips[i]);
                }
                --count;
                sockets[i] = sockets[count];
                memcpy(ips[i], ips[count], sizeof(ips[i]));
                accepted_at[i] = accepted_at[count];
            }
        }
        if (sockets[0].revents & POLLIN) {
            for (;;) {
                struct sockaddr_in client;
                socklen_t size = sizeof(client);
                SOCKET fd = accept(listener, (struct sockaddr *)&client, &size);
                if (fd == INVALID_SOCKET) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (count == MAX_PENDING_CLIENTS + 1) { closesocket(fd); continue; }
                sockets[count] = (struct pollfd){fd, POLLIN, 0};
                inet_ntop(AF_INET, &client.sin_addr, ips[count], sizeof(ips[count]));
                accepted_at[count] = platform_tick_ms();
                telemetry_connection_inc();
                telemetry_logf("CONN_OPEN", "ip=%s", ips[count]);
                ++count;
            }
        }
    }
    for (nfds_t i = 0; i < count; ++i) closesocket(sockets[i].fd);
    return -1;
}
