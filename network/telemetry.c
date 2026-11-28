#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include "platform.h"
#include "telemetry.h"

#define LOG_READ_BYTES 65536

static platform_atomic g_connection_count = 0;
static platform_mutex g_log_lock;
static int g_log_ready = 0;
static char g_log_path[1024] = {0};

static void append_text(char *dst, size_t dst_size, const char *src) {
    if (dst == NULL || src == NULL || dst_size == 0) {
        return;
    }
    size_t used = strlen(dst);
    if (used >= dst_size - 1) {
        return;
    }
    strncat(dst, src, dst_size - used - 1);
}

static void json_escape(const char *src, char *dst, size_t dst_size) {
    if (dst_size == 0) {
        return;
    }
    dst[0] = '\0';
    if (!src) {
        return;
    }

    /* A log field may have been truncated in the middle of a UTF-8 character. */
    size_t valid_len = strlen(src);
    if (valid_len) {
        size_t start = valid_len - 1;
        while (start > 0 && ((unsigned char)src[start] & 0xc0) == 0x80) --start;
        unsigned char lead = (unsigned char)src[start];
        size_t width = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
        if (valid_len - start < width) valid_len = start;
    }

    for (size_t i = 0; i < valid_len; ++i) {
        char c = src[i];
        if (c == '\\' || c == '"') {
            char tmp[3] = {'\\', c, '\0'};
            append_text(dst, dst_size, tmp);
        } else if (c == '\n') {
            append_text(dst, dst_size, "\\n");
        } else if (c == '\r') {
            append_text(dst, dst_size, "\\r");
        } else if (c == '\t') {
            append_text(dst, dst_size, "\\t");
        } else {
            char tmp[2] = {c, '\0'};
            append_text(dst, dst_size, tmp);
        }
    }
}

static void now_text(char *out, size_t out_size) {
    platform_time_text(out, out_size);
}

void telemetry_init(const char *log_path) {
    if (log_path && log_path[0] != '\0') {
        strncpy(g_log_path, log_path, sizeof(g_log_path) - 1);
    } else {
        strncpy(g_log_path, "server.log", sizeof(g_log_path) - 1);
    }

    platform_mutex_init(&g_log_lock);
    g_log_ready = 1;
}

void telemetry_logf(const char *tag, const char *fmt, ...) {
    if (!g_log_ready) {
        return;
    }

    char time_buf[32] = {0};
    now_text(time_buf, sizeof(time_buf));

    char msg_buf[1024] = {0};
    if (fmt && fmt[0] != '\0') {
        va_list args;
        va_start(args, fmt);
        vsnprintf(msg_buf, sizeof(msg_buf), fmt, args);
        va_end(args);
    }

    char line[1400] = {0};
    snprintf(line, sizeof(line), "%s | %s | %s\n",
             time_buf,
             tag ? tag : "INFO",
             msg_buf);

    platform_mutex_lock(&g_log_lock);
    FILE *fp = fopen(g_log_path, "a");
    if (fp) {
        fputs(line, fp);
        fclose(fp);
    }
    platform_mutex_unlock(&g_log_lock);
}

void telemetry_connection_inc(void) {
    platform_atomic_add(&g_connection_count, 1);
}

void telemetry_connection_dec(void) {
    long value = platform_atomic_add(&g_connection_count, -1) - 1;
    if (value < 0) {
        platform_atomic_store(&g_connection_count, 0);
    }
}

long telemetry_connection_count(void) {
    return platform_atomic_load(&g_connection_count);
}

int telemetry_read_logs_json(char *out, size_t out_size, int max_lines) {
    if (!out || out_size == 0) {
        return -1;
    }

    out[0] = '\0';
    append_text(out, out_size, "{\"items\":[");

    if (!g_log_ready) {
        append_text(out, out_size, "],\"count\":0}");
        return 0;
    }

    platform_mutex_lock(&g_log_lock);
    FILE *fp = fopen(g_log_path, "rb");
    if (!fp) {
        platform_mutex_unlock(&g_log_lock);
        append_text(out, out_size, "],\"count\":0}");
        return 0;
    }

    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    long read_size = size > LOG_READ_BYTES ? LOG_READ_BYTES : size;
    if (read_size <= 0) {
        fclose(fp);
        platform_mutex_unlock(&g_log_lock);
        append_text(out, out_size, "],\"count\":0}");
        return 0;
    }

    fseek(fp, -read_size, SEEK_END);
    char *buf = (char *)calloc((size_t)read_size + 1, 1);
    if (!buf) {
        fclose(fp);
        platform_mutex_unlock(&g_log_lock);
        append_text(out, out_size, "],\"count\":0}");
        return 0;
    }

    fread(buf, 1, (size_t)read_size, fp);
    fclose(fp);
    platform_mutex_unlock(&g_log_lock);

    int count = 0;
    int total = 0;
    char *start = buf;
    if (read_size > 0 && buf[0] != '\n') {
        char *first_nl = strchr(buf, '\n');
        if (first_nl) {
            start = first_nl + 1;
        }
    }

    char *lines[512];
    for (char *p = start; p && *p; ) {
        char *nl = strchr(p, '\n');
        if (nl) {
            *nl = '\0';
        }
        if (*p) {
            lines[total++] = p;
        }
        if (!nl || total >= (int)(sizeof(lines) / sizeof(lines[0]))) {
            break;
        }
        p = nl + 1;
    }

    int from = total - max_lines;
    if (from < 0) from = 0;

    for (int i = from; i < total; ++i) {
        char *line = lines[i];
        char *first = strstr(line, " | ");
        char *second = first ? strstr(first + 3, " | ") : NULL;

        char time_part[64] = {0};
        char tag_part[64] = {0};
        char msg_part[512] = {0};

        if (first && second) {
            strncpy(time_part, line, (size_t)(first - line));
            strncpy(tag_part, first + 3, (size_t)(second - (first + 3)));
            strncpy(msg_part, second + 3, sizeof(msg_part) - 1);
        } else {
            strncpy(msg_part, line, sizeof(msg_part) - 1);
        }

        char time_escaped[128] = {0};
        char tag_escaped[128] = {0};
        char msg_escaped[1024] = {0};
        json_escape(time_part, time_escaped, sizeof(time_escaped));
        json_escape(tag_part, tag_escaped, sizeof(tag_escaped));
        json_escape(msg_part, msg_escaped, sizeof(msg_escaped));

        char row[1400] = {0};
        snprintf(row, sizeof(row),
                 "%s{\"time\":\"%s\",\"tag\":\"%s\",\"message\":\"%s\"}",
                 count == 0 ? "" : ",",
                 time_escaped,
                 tag_escaped,
                 msg_escaped);
        append_text(out, out_size, row);
        count++;
    }

    char tail[64] = {0};
    snprintf(tail, sizeof(tail), "],\"count\":%d}", count);
    append_text(out, out_size, tail);

    free(buf);
    return 0;
}
