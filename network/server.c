#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include "../sqlite3.h"
#include "../store/thing.h"
#include "server.h"
#include "thread_pool.h"
#include "telemetry.h"

#pragma comment(lib, "ws2_32.lib")

#define PORT 3000
#define RECV_BUFFER_SIZE 4096

int server_run(const char *db_path, const char *web_root, const char *things_dir) {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        printf("Winsock 初始化失败\n");
        return -1;
    }

    sqlite3 *db = NULL;
    if (sqlite3_open(db_path, &db) != SQLITE_OK) {
        printf("数据库打开失败: %s\n", sqlite3_errmsg(db));
        WSACleanup();
        return -1;
    }

    const char *ws_table_sql =
        "CREATE TABLE IF NOT EXISTS ws_messages ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "received_at INTEGER,"
        "client_ip TEXT,"
        "payload TEXT);";
    sqlite3_exec(db, ws_table_sql, NULL, NULL, NULL);

    数据访问层 dao;
    dao.db = db;
    创建物功能表(&dao);

    SOCKET server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == INVALID_SOCKET) {
        printf("socket 创建失败\n");
        sqlite3_close(db);
        WSACleanup();
        return -1;
    }

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) == SOCKET_ERROR) {
        printf("绑定失败，端口可能已被占用\n");
        closesocket(server_fd);
        sqlite3_close(db);
        WSACleanup();
        return -1;
    }

    if (listen(server_fd, 16) == SOCKET_ERROR) {
        printf("监听失败\n");
        closesocket(server_fd);
        sqlite3_close(db);
        WSACleanup();
        return -1;
    }

    printf("HTTP/WS 服务已启动: http://127.0.0.1:%d\n", PORT);

    char log_path[512] = {0};
    snprintf(log_path, sizeof(log_path), "%s\\server.log", web_root);
    telemetry_init(log_path);
    telemetry_logf("START", "server listening on %d", PORT);

    if (pool_start(0, db_path, web_root, things_dir) != 0) {
        telemetry_logf("ERROR", "could not start worker threads");
        closesocket(server_fd);
        sqlite3_close(db);
        WSACleanup();
        return -1;
    }

    WSAEVENT events[WSA_MAXIMUM_WAIT_EVENTS];
    SOCKET sockets[WSA_MAXIMUM_WAIT_EVENTS];
    char client_ips[WSA_MAXIMUM_WAIT_EVENTS][64];
    int event_count = 0;

    WSAEVENT listen_event = WSACreateEvent();
    WSAEventSelect(server_fd, listen_event, FD_ACCEPT);
    events[event_count] = listen_event;
    sockets[event_count] = server_fd;
    client_ips[event_count][0] = '\0';
    event_count++;

    while (1) {
        DWORD wait = WSAWaitForMultipleEvents(event_count, events, FALSE, WSA_INFINITE, FALSE);
        if (wait == WSA_WAIT_FAILED) {
            continue;
        }
        int index = (int)(wait - WSA_WAIT_EVENT_0);
        SOCKET sock = sockets[index];

        WSANETWORKEVENTS ne;
        WSAEnumNetworkEvents(sock, events[index], &ne);

        if (sock == server_fd) {
            if (ne.lNetworkEvents & FD_ACCEPT) {
                struct sockaddr_in client_addr;
                int addr_len = sizeof(client_addr);
                SOCKET client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &addr_len);
                if (client_fd == INVALID_SOCKET) {
                    continue;
                }

                if (event_count >= WSA_MAXIMUM_WAIT_EVENTS) {
                    closesocket(client_fd);
                    continue;
                }

                WSAEVENT client_event = WSACreateEvent();
                WSAEventSelect(client_fd, client_event, FD_READ | FD_CLOSE);

                events[event_count] = client_event;
                sockets[event_count] = client_fd;
                inet_ntop(AF_INET, &client_addr.sin_addr, client_ips[event_count], sizeof(client_ips[event_count]));
                event_count++;
                telemetry_connection_inc();
                telemetry_logf("CONN_OPEN", "ip=%s", client_ips[event_count - 1]);
            }
            continue;
        }

        if (ne.lNetworkEvents & FD_READ) {
            char req[RECV_BUFFER_SIZE] = {0};
            int n = recv(sock, req, sizeof(req) - 1, 0);
            if (n <= 0) {
                WSACloseEvent(events[index]);
                telemetry_connection_dec();
                telemetry_logf("CONN_CLOSE", "ip=%s", client_ips[index]);
                closesocket(sock);
                event_count--;
                if (index != event_count) {
                    events[index] = events[event_count];
                    sockets[index] = sockets[event_count];
                    memcpy(client_ips[index], client_ips[event_count], sizeof(client_ips[index]));
                }
                continue;
            }
            req[n] = '\0';

            WSAEventSelect(sock, NULL, 0);
            WSACloseEvent(events[index]);
            pool_submit(sock, req, n, client_ips[index]);
            event_count--;
            if (index != event_count) {
                events[index] = events[event_count];
                sockets[index] = sockets[event_count];
                memcpy(client_ips[index], client_ips[event_count], sizeof(client_ips[index]));
            }
            continue;
        }

        if (ne.lNetworkEvents & FD_CLOSE) {
            WSACloseEvent(events[index]);
            telemetry_connection_dec();
            telemetry_logf("CONN_CLOSE", "ip=%s", client_ips[index]);
            closesocket(sock);
            event_count--;
            if (index != event_count) {
                events[index] = events[event_count];
                sockets[index] = sockets[event_count];
                memcpy(client_ips[index], client_ips[event_count], sizeof(client_ips[index]));
            }
            continue;
        }
    }

    closesocket(server_fd);
    sqlite3_close(db);
    WSACleanup();
    return 0;
}
