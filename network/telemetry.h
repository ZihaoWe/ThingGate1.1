#ifndef WUGUAN_TELEMETRY_H
#define WUGUAN_TELEMETRY_H

#include <stddef.h>

void telemetry_init(const char *log_path);
void telemetry_logf(const char *tag, const char *fmt, ...);
void telemetry_connection_inc(void);
void telemetry_connection_dec(void);
long telemetry_connection_count(void);
int telemetry_read_logs_json(char *out, size_t out_size, int max_lines);

#endif
