#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "json_parse.h"

#define WS_MAX_FUNCTIONS 32

static const char *json_find_key(const char *json, const char *key) {
    if (!json || !key) {
        return NULL;
    }
    char pattern[128] = {0};
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *pos = strstr(json, pattern);
    if (!pos) {
        return NULL;
    }
    pos += strlen(pattern);
    while (*pos && (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n' || *pos == ':')) {
        ++pos;
    }
    return pos;
}

static int json_read_string(const char *json, const char *key, char *out, size_t out_size) {
    if (!out || out_size == 0) {
        return -1;
    }
    out[0] = '\0';
    const char *pos = json_find_key(json, key);
    if (!pos || *pos != '"') {
        return -1;
    }
    ++pos;
    size_t i = 0;
    while (*pos && *pos != '"' && i + 1 < out_size) {
        if (*pos == '\\' && pos[1] != '\0') {
            ++pos;
        }
        out[i++] = *pos++;
    }
    out[i] = '\0';
    return i > 0 ? 0 : -1;
}

static int json_read_int(const char *json, const char *key, int *out) {
    if (!out) {
        return -1;
    }
    const char *pos = json_find_key(json, key);
    if (!pos) {
        return -1;
    }
    *out = atoi(pos);
    return 0;
}

static 变量类型 parse_variable_type(const char *value) {
    if (!value) {
        return 变量类型_静态;
    }
    if (strcmp(value, "静态") == 0) return 变量类型_静态;
    if (strcmp(value, "动态") == 0) return 变量类型_动态;
    if (strcmp(value, "流型") == 0) return 变量类型_流型;
    if (strcmp(value, "事件") == 0) return 变量类型_事件;
    return (变量类型)atoi(value);
}

static 数据类型 parse_data_type(const char *value) {
    if (!value) {
        return 数据类型_字节型;
    }
    if (strcmp(value, "字符型") == 0) return 数据类型_字节型;
    if (strcmp(value, "块型") == 0) return 数据类型_块型;
    if (strcmp(value, "流型") == 0) return 数据类型_流型;
    return (数据类型)atoi(value);
}

static int parse_function_item(const char *obj, 物功能项 *item) {
    if (!obj || !item) {
        return -1;
    }
    memset(item, 0, sizeof(*item));
    json_read_string(obj, "name", item->变量名称, sizeof(item->变量名称));
    if (item->变量名称[0] == '\0') {
        json_read_string(obj, "变量名称", item->变量名称, sizeof(item->变量名称));
    }

    char tmp[256] = {0};
    if (json_read_string(obj, "variableType", tmp, sizeof(tmp)) == 0 ||
        json_read_string(obj, "变量类型", tmp, sizeof(tmp)) == 0) {
        item->变量类型 = parse_variable_type(tmp);
    } else {
        int v = 0;
        if (json_read_int(obj, "variableTypeValue", &v) == 0) {
            item->变量类型 = (变量类型)v;
        }
    }

    tmp[0] = '\0';
    if (json_read_string(obj, "dataType", tmp, sizeof(tmp)) == 0 ||
        json_read_string(obj, "数据类型", tmp, sizeof(tmp)) == 0) {
        item->数据类型 = parse_data_type(tmp);
    } else {
        int v = 0;
        if (json_read_int(obj, "dataTypeValue", &v) == 0) {
            item->数据类型 = (数据类型)v;
        }
    }

    int freq = 0;
    if (json_read_int(obj, "frequency", &freq) == 0) {
        item->动态频率 = (uint32_t)freq;
    } else if (json_read_int(obj, "动态频率", &freq) == 0) {
        item->动态频率 = (uint32_t)freq;
    }

    json_read_string(obj, "url", item->统一资源路径, sizeof(item->统一资源路径));
    if (item->统一资源路径[0] == '\0') {
        json_read_string(obj, "统一资源路径", item->统一资源路径, sizeof(item->统一资源路径));
    }
    json_read_string(obj, "description", item->描述, sizeof(item->描述));
    if (item->描述[0] == '\0') {
        json_read_string(obj, "描述", item->描述, sizeof(item->描述));
    }
    json_read_string(obj, "component", item->数据组件, sizeof(item->数据组件));
    if (item->数据组件[0] == '\0') {
        json_read_string(obj, "数据组件", item->数据组件, sizeof(item->数据组件));
    }

    return item->变量名称[0] != '\0' ? 0 : -1;
}

static int parse_functions_array(const char *json, 物功能项 **out_items, uint16_t *out_count) {
    if (!json || !out_items || !out_count) {
        return -1;
    }
    *out_items = NULL;
    *out_count = 0;

    const char *pos = json_find_key(json, "functions");
    if (!pos) {
        pos = json_find_key(json, "物功能列表");
    }
    if (!pos || *pos != '[') {
        return 0;
    }
    ++pos;

    物功能项 *items = (物功能项 *)calloc(WS_MAX_FUNCTIONS, sizeof(物功能项));
    if (!items) {
        return -1;
    }

    uint16_t count = 0;
    while (*pos && count < WS_MAX_FUNCTIONS) {
        while (*pos && *pos != '{' && *pos != ']') {
            ++pos;
        }
        if (*pos == ']') {
            break;
        }
        const char *start = pos;
        int depth = 0;
        while (*pos) {
            if (*pos == '{') depth++;
            else if (*pos == '}') {
                depth--;
                if (depth == 0) {
                    ++pos;
                    break;
                }
            }
            ++pos;
        }
        size_t len = (size_t)(pos - start);
        if (len > 0 && len < 2048) {
            char obj[2048] = {0};
            memcpy(obj, start, len);
            if (parse_function_item(obj, &items[count]) == 0) {
                count++;
            }
        }
    }

    if (count == 0) {
        free(items);
        return 0;
    }

    *out_items = items;
    *out_count = count;
    return 0;
}

int ws_payload_to_thing(const char *payload, 物功能表 *thing, 物功能项 **out_items, uint16_t *out_count) {
    if (!payload || !thing) {
        return -1;
    }
    memset(thing, 0, sizeof(*thing));

    if (json_read_string(payload, "thingName", thing->物名, sizeof(thing->物名)) != 0) {
        json_read_string(payload, "物名", thing->物名, sizeof(thing->物名));
    }
    if (thing->物名[0] == '\0') {
        return -1;
    }

    char tmp[256] = {0};
    if (json_read_string(payload, "thingType", tmp, sizeof(tmp)) == 0 ||
        json_read_string(payload, "物类型", tmp, sizeof(tmp)) == 0) {
        if (strcmp(tmp, "物关") == 0) {
            thing->物类型 = 物类型_物关;
        } else if (strcmp(tmp, "传感器") == 0) {
            thing->物类型 = 物类型_传感器;
        } else if (strcmp(tmp, "执行器") == 0) {
            thing->物类型 = 物类型_执行器;
        } else if (strcmp(tmp, "引用设备") == 0) {
            thing->物类型 = 物类型_引用设备;
        } else {
            thing->物类型 = (物类型)atoi(tmp);
        }
    } else {
        int type_value = 0;
        if (json_read_int(payload, "thingTypeValue", &type_value) == 0) {
            thing->物类型 = (物类型)type_value;
        }
    }

    json_read_string(payload, "address", thing->物通信地址, sizeof(thing->物通信地址));
    if (thing->物通信地址[0] == '\0') {
        json_read_string(payload, "物通信地址", thing->物通信地址, sizeof(thing->物通信地址));
    }
    json_read_string(payload, "manager", thing->物管理者, sizeof(thing->物管理者));
    if (thing->物管理者[0] == '\0') {
        json_read_string(payload, "物管理者", thing->物管理者, sizeof(thing->物管理者));
    }
    json_read_string(payload, "license", thing->营业执照, sizeof(thing->营业执照));
    if (thing->营业执照[0] == '\0') {
        json_read_string(payload, "营业执照", thing->营业执照, sizeof(thing->营业执照));
    }
    json_read_string(payload, "version", thing->物功能表版本号, sizeof(thing->物功能表版本号));
    if (thing->物功能表版本号[0] == '\0') {
        json_read_string(payload, "物功能表版本号", thing->物功能表版本号, sizeof(thing->物功能表版本号));
    }
    json_read_string(payload, "homeAddress", thing->户籍地址, sizeof(thing->户籍地址));
    if (thing->户籍地址[0] == '\0') {
        json_read_string(payload, "户籍地址", thing->户籍地址, sizeof(thing->户籍地址));
    }
    json_read_string(payload, "physicalAddress", thing->物理地址, sizeof(thing->物理地址));
    if (thing->物理地址[0] == '\0') {
        json_read_string(payload, "物理地址", thing->物理地址, sizeof(thing->物理地址));
    }
    json_read_string(payload, "keywords", thing->关键词, sizeof(thing->关键词));
    if (thing->关键词[0] == '\0') {
        json_read_string(payload, "关键词", thing->关键词, sizeof(thing->关键词));
    }
    json_read_string(payload, "description", thing->描述, sizeof(thing->描述));
    if (thing->描述[0] == '\0') {
        json_read_string(payload, "描述", thing->描述, sizeof(thing->描述));
    }
    json_read_string(payload, "source", thing->数据来源, sizeof(thing->数据来源));
    if (thing->数据来源[0] == '\0') {
        json_read_string(payload, "数据来源", thing->数据来源, sizeof(thing->数据来源));
    }

    thing->上次更新时间 = time(NULL);
    parse_functions_array(payload, out_items, out_count);
    return 0;
}
