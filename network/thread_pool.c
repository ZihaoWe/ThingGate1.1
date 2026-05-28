#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../sqlite3.h"
#include "thread_pool.h"
#include "http_handler.h"
#include "ws_handler.h"
#include "db_queries.h"
#include "telemetry.h"
#include "thing_browser.h"

typedef struct job_node {
    SOCKET client_fd;
    char *req;
    int req_len;
    char client_ip[64];
    struct job_node *next;
} job_node;

typedef struct {
    HANDLE *threads;
    int thread_count;
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE cv;
    job_node *head;
    job_node *tail;
    const char *db_path;
    const char *web_root;
    const char *things_dir;
} thread_pool;

static thread_pool g_pool;

static DWORD WINAPI pool_worker(LPVOID param) {
    thread_pool *pool = (thread_pool *)param;
    while (1) {
        EnterCriticalSection(&pool->lock);
        while (!pool->head) {
            SleepConditionVariableCS(&pool->cv, &pool->lock, INFINITE);
        }
        job_node *job = pool->head;
        pool->head = job->next;
        if (!pool->head) {
            pool->tail = NULL;
        }
        LeaveCriticalSection(&pool->lock);

        u_long mode = 0;
        ioctlsocket(job->client_fd, FIONBIO, &mode);
        WSAEventSelect(job->client_fd, NULL, 0);

        sqlite3 *db = NULL;
        if (sqlite3_open(pool->db_path, &db) != SQLITE_OK) {
            send_response(job->client_fd, 404, "text/plain", "DB open failed");
            if (db) sqlite3_close(db);
            telemetry_connection_dec();
            telemetry_logf("CONN_CLOSE", "ip=%s", job->client_ip);
            closesocket(job->client_fd);
            free(job->req);
            free(job);
            continue;
        }

        char method[16] = {0};
        char path[256] = {0};
        sscanf(job->req, "%15s %255s", method, path);

        if (method[0] != '\0') {
            telemetry_logf("HTTP", "%s %s ip=%s", method, path, job->client_ip);
        }

        /* ============================================
         *  优先级 1：ThingBrowser API (/api/v1/*)
         * ============================================ */
        if (strncmp(path, "/api/v1/", 8) == 0) {
            if (tb_dispatch(job->client_fd, method, path,
                            job->req, job->req_len, job->client_ip,
                            pool->things_dir) != 0) {
                send_response(job->client_fd, 404, "application/json",
                    "{\"error\":\"Not Found\"}");
            }
        }
        /* ============================================
         *  优先级 2：ThingBrowser WebSocket (/events/*)
         * ============================================ */
        else if (strstr(job->req, "Upgrade: websocket") != NULL &&
                 strncmp(path, "/events/", 8) == 0) {
            if (ws_handshake(job->client_fd, job->req) == 0) {
                telemetry_logf("WS_HANDSHAKE", "ip=%s path=%s",
                               job->client_ip, path);
                if (tb_ws_session(job->client_fd, path, job->client_ip) != 0) {
                    telemetry_logf("WS_CLOSE", "tb_ws_session 结束 ip=%s",
                                   job->client_ip);
                }
            } else {
                send_response(job->client_fd, 400, "text/plain",
                    "WebSocket handshake failed");
            }
        }
        /* ============================================
         *  优先级 3：原有 API
         * ============================================ */
        else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/thing") == 0) {
            http_handle_post_thing(job->client_fd, job->req, job->req_len, db, job->client_ip);
        } else if (strstr(job->req, "Upgrade: websocket") != NULL) {
            if (strcmp(path, "/ws") == 0 && ws_handshake(job->client_fd, job->req) == 0) {
                telemetry_logf("WS_HANDSHAKE", "ip=%s path=%s", job->client_ip, path);
                ws_handle_session(job->client_fd, db, job->client_ip);
            } else {
                send_response(job->client_fd, 404, "text/plain", "Not Found");
            }
        } else if (strcmp(path, "/") == 0 || strcmp(path, "/example.html") == 0) {
            char file_path[512] = {0};
            snprintf(file_path, sizeof(file_path), "%s/example.html", pool->web_root);
            send_file(job->client_fd, file_path);
        } else if (strcmp(path, "/api/overview") == 0) {
            char body[1024] = {0};
            query_overview(db, telemetry_connection_count(), body, sizeof(body));
            send_response(job->client_fd, 200, "application/json", body);
        } else if (strcmp(path, "/api/logs") == 0) {
            char body[65536] = {0};
            telemetry_read_logs_json(body, sizeof(body), 200);
            send_response(job->client_fd, 200, "application/json", body);
        } else if (strcmp(path, "/api/devices") == 0) {
            char body[65536] = {0};
            query_devices(db, body, sizeof(body));
            send_response(job->client_fd, 200, "application/json", body);
        } else {
            send_response(job->client_fd, 404, "text/plain", "Not Found");
        }

        sqlite3_close(db);
        telemetry_connection_dec();
        telemetry_logf("CONN_CLOSE", "ip=%s", job->client_ip);
        closesocket(job->client_fd);
        free(job->req);
        free(job);
    }
    return 0;
}

void pool_start(int thread_count, const char *db_path, const char *web_root, const char *things_dir) {
    if (thread_count <= 0) {
        SYSTEM_INFO sysinfo;
        GetSystemInfo(&sysinfo);
        thread_count = (int)(sysinfo.dwNumberOfProcessors * 2);
        if (thread_count < 2) thread_count = 2;
    }

    memset(&g_pool, 0, sizeof(g_pool));
    g_pool.thread_count = thread_count;
    g_pool.db_path = db_path;
    g_pool.web_root = web_root;
    g_pool.things_dir = things_dir;
    InitializeCriticalSection(&g_pool.lock);
    InitializeConditionVariable(&g_pool.cv);
    g_pool.threads = (HANDLE *)calloc((size_t)thread_count, sizeof(HANDLE));
    for (int i = 0; i < thread_count; ++i) {
        g_pool.threads[i] = CreateThread(NULL, 0, pool_worker, &g_pool, 0, NULL);
    }
}

void pool_submit(SOCKET client_fd, const char *req, int req_len, const char *client_ip) {
    job_node *job = (job_node *)calloc(1, sizeof(job_node));
    if (!job) {
        telemetry_connection_dec();
        telemetry_logf("CONN_CLOSE", "ip=%s", client_ip ? client_ip : "");
        closesocket(client_fd);
        return;
    }

    job->req = (char *)calloc((size_t)req_len + 1, 1);
    if (!job->req) {
        free(job);
        telemetry_connection_dec();
        telemetry_logf("CONN_CLOSE", "ip=%s", client_ip ? client_ip : "");
        closesocket(client_fd);
        return;
    }

    memcpy(job->req, req, (size_t)req_len);
    job->req_len = req_len;
    job->client_fd = client_fd;
    if (client_ip) {
        strncpy(job->client_ip, client_ip, sizeof(job->client_ip) - 1);
    }

    EnterCriticalSection(&g_pool.lock);
    job->next = NULL;
    if (g_pool.tail) {
        g_pool.tail->next = job;
        g_pool.tail = job;
    } else {
        g_pool.head = job;
        g_pool.tail = job;
    }
    WakeConditionVariable(&g_pool.cv);
    LeaveCriticalSection(&g_pool.lock);
}
