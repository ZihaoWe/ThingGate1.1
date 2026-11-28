#include "platform.h"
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
#include "net_utils.h"

typedef struct job_node {
    SOCKET client_fd;
    char *req;
    int req_len;
    char client_ip[64];
    struct job_node *next;
} job_node;

typedef struct {
    int thread_count;
    platform_mutex lock;
    platform_cond cv;
    job_node *head;
    job_node *tail;
    const char *db_path;
    const char *web_root;
    const char *things_dir;
} thread_pool;

static thread_pool g_pool;

/* TCP may split the headers or body across any number of recv calls. */
static int read_request(job_node *job) {
    const size_t header_limit = 16384;
    char *request = realloc(job->req, header_limit + 1);
    if (!request) return -1;
    job->req = request;
    char *body;
    while ((body = strstr(request, "\r\n\r\n")) == NULL) {
        if ((size_t)job->req_len >= header_limit) return -1;
        int n = recv(job->client_fd, request + job->req_len,
                     (int)header_limit - job->req_len, 0);
        if (n <= 0) return -1;
        job->req_len += n;
        request[job->req_len] = '\0';
    }
    size_t header_size = (size_t)(body + 4 - request);
    /* Inspect headers only. Header names are case insensitive in HTTP. */
    char headers[16385];
    memcpy(headers, request, header_size);
    headers[header_size] = '\0';
    platform_str_lower(headers);
    if (strstr(headers, "\r\ntransfer-encoding:")) return -1;
    const char *length = strstr(headers, "\r\ncontent-length:");
    if (length) {
        char *end;
        long bytes = strtol(length + strlen("\r\ncontent-length:"), &end, 10);
        if (bytes < 0 || bytes > 65535 || end == length + strlen("\r\ncontent-length:")) return -1;
        while (*end == ' ' || *end == '\t') ++end;
        if (*end != '\r' || end[1] != '\n') return -1;
        size_t total = header_size + (size_t)bytes;
        if (total > (size_t)job->req_len) {
            request = realloc(job->req, total + 1);
            if (!request) return -1;
            job->req = request;
            if (recv_all(job->client_fd, (unsigned char *)request + job->req_len,
                         total - (size_t)job->req_len) != 0) return -1;
            job->req_len = (int)total;
            request[total] = '\0';
        }
    }
    return 0;
}

#ifdef _WIN32
static DWORD WINAPI pool_worker(LPVOID param) {
#else
static void *pool_worker(void *param) {
#endif
    thread_pool *pool = (thread_pool *)param;
    while (1) {
        platform_mutex_lock(&pool->lock);
        while (!pool->head) {
            platform_cond_wait(&pool->cv, &pool->lock);
        }
        job_node *job = pool->head;
        pool->head = job->next;
        if (!pool->head) {
            pool->tail = NULL;
        }
        platform_mutex_unlock(&pool->lock);

#ifdef _WIN32
        /* Detach the event before restoring blocking mode. */
        WSAEventSelect(job->client_fd, NULL, 0);
        u_long mode = 0;
        ioctlsocket(job->client_fd, FIONBIO, &mode);
#endif

        platform_read_timeout(job->client_fd, 15000);
        int request_ok = read_request(job);
        platform_read_timeout(job->client_fd, 0);
        if (request_ok != 0) {
            send_response(job->client_fd, 400, "text/plain", "Invalid or incomplete request");
            telemetry_connection_dec();
            closesocket(job->client_fd);
            free(job->req);
            free(job);
            continue;
        }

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

int pool_start(int thread_count, const char *db_path, const char *web_root, const char *things_dir) {
    if (thread_count <= 0) {
        thread_count = platform_cpu_count() * 2;
        if (thread_count < 2) thread_count = 2;
    }

    memset(&g_pool, 0, sizeof(g_pool));
    g_pool.thread_count = thread_count;
    g_pool.db_path = db_path;
    g_pool.web_root = web_root;
    g_pool.things_dir = things_dir;
    platform_mutex_init(&g_pool.lock);
    platform_cond_init(&g_pool.cv);
#ifndef _WIN32
    /* Handlers use large JSON buffers; musl's default thread stack is too small. */
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) return -1;
    if (pthread_attr_setstacksize(&attributes, 2 * 1024 * 1024) != 0) {
        pthread_attr_destroy(&attributes);
        return -1;
    }
#endif
    for (int i = 0; i < thread_count; ++i) {
#ifdef _WIN32
        HANDLE thread = CreateThread(NULL, 0, pool_worker, &g_pool, 0, NULL);
        if (!thread) return -1;
        CloseHandle(thread);
#else
        pthread_t thread;
        if (pthread_create(&thread, &attributes, pool_worker, &g_pool) != 0) {
            pthread_attr_destroy(&attributes);
            return -1;
        }
        pthread_detach(thread);
#endif
    }
#ifndef _WIN32
    pthread_attr_destroy(&attributes);
#endif
    return 0;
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

    platform_mutex_lock(&g_pool.lock);
    job->next = NULL;
    if (g_pool.tail) {
        g_pool.tail->next = job;
        g_pool.tail = job;
    } else {
        g_pool.head = job;
        g_pool.tail = job;
    }
    platform_cond_signal(&g_pool.cv);
    platform_mutex_unlock(&g_pool.lock);
}
