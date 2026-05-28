#ifndef WUGUAN_DB_QUERIES_H
#define WUGUAN_DB_QUERIES_H

#include "../sqlite3.h"
#include <stddef.h>

int ws_insert_message(sqlite3 *db, const char *client_ip, const char *payload);
int query_overview(sqlite3 *db, long connections, char *out, size_t out_size);
int query_devices(sqlite3 *db, char *out, size_t out_size);

#endif
