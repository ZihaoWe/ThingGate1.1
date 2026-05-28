#ifndef WUGUAN_JSON_PARSE_H
#define WUGUAN_JSON_PARSE_H

#include <stdint.h>
#include "../store/thing.h"

int ws_payload_to_thing(const char *payload, 物功能表 *thing, 物功能项 **out_items, uint16_t *out_count);

#endif
