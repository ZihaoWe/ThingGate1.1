#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <winsock2.h>
#include "ws_handler.h"
#include "net_utils.h"
#include "json_parse.h"
#include "db_queries.h"
#include "telemetry.h"

#define WS_MAX_PAYLOAD 65535

typedef struct {
    uint32_t state[5];
    uint64_t count;
    unsigned char buffer[64];
} sha1_ctx;

static void sha1_transform(uint32_t state[5], const unsigned char buffer[64]) {
    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];
    uint32_t w[80];

    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)buffer[i * 4] << 24) |
               ((uint32_t)buffer[i * 4 + 1] << 16) |
               ((uint32_t)buffer[i * 4 + 2] << 8) |
               ((uint32_t)buffer[i * 4 + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        uint32_t v = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
        w[i] = (v << 1) | (v >> 31);
    }

    for (int i = 0; i < 80; ++i) {
        uint32_t f;
        uint32_t k;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        uint32_t temp = ((a << 5) | (a >> 27)) + f + e + k + w[i];
        e = d;
        d = c;
        c = (b << 30) | (b >> 2);
        b = a;
        a = temp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

static void sha1_init(sha1_ctx *ctx) {
    ctx->state[0] = 0x67452301;
    ctx->state[1] = 0xEFCDAB89;
    ctx->state[2] = 0x98BADCFE;
    ctx->state[3] = 0x10325476;
    ctx->state[4] = 0xC3D2E1F0;
    ctx->count = 0;
}

static void sha1_update(sha1_ctx *ctx, const unsigned char *data, size_t len) {
    size_t i = 0;
    size_t index = (size_t)((ctx->count >> 3) & 63);
    ctx->count += (uint64_t)len << 3;

    size_t part_len = 64 - index;
    if (len >= part_len) {
        memcpy(&ctx->buffer[index], data, part_len);
        sha1_transform(ctx->state, ctx->buffer);
        for (i = part_len; i + 63 < len; i += 64) {
            sha1_transform(ctx->state, &data[i]);
        }
        index = 0;
    }

    if (i < len) {
        memcpy(&ctx->buffer[index], &data[i], len - i);
    }
}

static void sha1_final(sha1_ctx *ctx, unsigned char digest[20]) {
    unsigned char bits[8];
    for (int i = 0; i < 8; ++i) {
        bits[i] = (unsigned char)((ctx->count >> ((7 - i) * 8)) & 0xFF);
    }

    size_t index = (size_t)((ctx->count >> 3) & 63);
    size_t pad_len = (index < 56) ? (56 - index) : (120 - index);
    unsigned char pad[64] = {0x80};
    sha1_update(ctx, pad, pad_len);
    sha1_update(ctx, bits, 8);

    for (int i = 0; i < 5; ++i) {
        digest[i * 4] = (unsigned char)((ctx->state[i] >> 24) & 0xFF);
        digest[i * 4 + 1] = (unsigned char)((ctx->state[i] >> 16) & 0xFF);
        digest[i * 4 + 2] = (unsigned char)((ctx->state[i] >> 8) & 0xFF);
        digest[i * 4 + 3] = (unsigned char)(ctx->state[i] & 0xFF);
    }
}

static void base64_encode(const unsigned char *src, size_t len, char *out, size_t out_size) {
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t out_len = 0;

    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = 0;
        int rem = (int)(len - i);
        v |= (uint32_t)src[i] << 16;
        if (rem > 1) {
            v |= (uint32_t)src[i + 1] << 8;
        }
        if (rem > 2) {
            v |= (uint32_t)src[i + 2];
        }

        for (int j = 0; j < 4; ++j) {
            if (out_len + 1 >= out_size) {
                out[out_len] = '\0';
                return;
            }
            if (j <= rem) {
                out[out_len++] = table[(v >> (18 - 6 * j)) & 0x3F];
            } else {
                out[out_len++] = '=';
            }
        }
    }

    if (out_len < out_size) {
        out[out_len] = '\0';
    }
}

static int ws_header_value(const char *req, const char *header, char *out, size_t out_size) {
    if (!req || !header || !out || out_size == 0) {
        return -1;
    }
    const char *pos = strstr(req, header);
    if (!pos) {
        return -1;
    }
    pos += strlen(header);
    while (*pos == ' ' || *pos == '\t') {
        ++pos;
    }
    const char *end = strstr(pos, "\r\n");
    if (!end) {
        return -1;
    }
    size_t len = (size_t)(end - pos);
    if (len >= out_size) {
        len = out_size - 1;
    }
    memcpy(out, pos, len);
    out[len] = '\0';
    return 0;
}

int ws_send_text(SOCKET fd, const char *text) {
    size_t len = strlen(text);
    if (len > WS_MAX_PAYLOAD) {
        return -1;
    }

    unsigned char header[4] = {0};
    size_t header_len = 0;
    header[0] = 0x81;
    if (len <= 125) {
        header[1] = (unsigned char)len;
        header_len = 2;
    } else {
        header[1] = 126;
        header[2] = (unsigned char)((len >> 8) & 0xFF);
        header[3] = (unsigned char)(len & 0xFF);
        header_len = 4;
    }

    if (send(fd, (const char *)header, (int)header_len, 0) <= 0) {
        return -1;
    }
    if (send(fd, text, (int)len, 0) <= 0) {
        return -1;
    }
    return 0;
}

int ws_handle_session(SOCKET fd, sqlite3 *db, const char *client_ip) {
    数据访问层 dao;
    dao.db = db;
    while (1) {
        unsigned char header[2] = {0};
        if (recv_all(fd, header, 2) != 0) {
            return -1;
        }

        unsigned char opcode = header[0] & 0x0F;
        unsigned char masked = header[1] & 0x80;
        uint64_t payload_len = header[1] & 0x7F;

        if (payload_len == 126) {
            unsigned char ext[2];
            if (recv_all(fd, ext, 2) != 0) {
                return -1;
            }
            payload_len = ((uint64_t)ext[0] << 8) | ext[1];
        } else if (payload_len == 127) {
            unsigned char ext[8];
            if (recv_all(fd, ext, 8) != 0) {
                return -1;
            }
            payload_len = 0;
            for (int i = 0; i < 8; ++i) {
                payload_len = (payload_len << 8) | ext[i];
            }
        }

        if (!masked || payload_len > WS_MAX_PAYLOAD) {
            return -1;
        }

        unsigned char mask[4] = {0};
        if (recv_all(fd, mask, 4) != 0) {
            return -1;
        }

        unsigned char *payload = (unsigned char *)calloc((size_t)payload_len + 1, 1);
        if (!payload) {
            return -1;
        }
        if (recv_all(fd, payload, (size_t)payload_len) != 0) {
            free(payload);
            return -1;
        }

        for (uint64_t i = 0; i < payload_len; ++i) {
            payload[i] ^= mask[i % 4];
        }

        if (opcode == 0x8) {
            free(payload);
            return 0;
        } else if (opcode == 0x1) {
            payload[payload_len] = '\0';
            telemetry_logf("WS_MSG", "ip=%s bytes=%llu", client_ip ? client_ip : "", (unsigned long long)payload_len);
            物功能表 thing;
            物功能项 *items = NULL;
            uint16_t item_count = 0;
            if (ws_payload_to_thing((const char *)payload, &thing, &items, &item_count) == 0) {
                thing.物功能列表 = items;
                thing.物功能数量 = item_count;
                if (增加物功能表(&dao, &thing) == 0) {
                    ws_send_text(fd, "inserted");
                } else {
                    ws_insert_message(db, client_ip, (const char *)payload);
                    ws_send_text(fd, "stored_raw");
                }
            } else {
                ws_insert_message(db, client_ip, (const char *)payload);
                ws_send_text(fd, "stored_raw");
            }
            free(items);
        }

        free(payload);
    }
}

int ws_handshake(SOCKET fd, const char *req) {
    char key[256] = {0};
    if (ws_header_value(req, "Sec-WebSocket-Key:", key, sizeof(key)) != 0) {
        return -1;
    }

    char input[256] = {0};
    snprintf(input, sizeof(input), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);

    unsigned char digest[20];
    sha1_ctx ctx;
    sha1_init(&ctx);
    sha1_update(&ctx, (const unsigned char *)input, strlen(input));
    sha1_final(&ctx, digest);

    char accept_key[64] = {0};
    base64_encode(digest, sizeof(digest), accept_key, sizeof(accept_key));

    char response[256] = {0};
    snprintf(response, sizeof(response),
             "HTTP/1.1 101 Switching Protocols\r\n"
             "Upgrade: websocket\r\n"
             "Connection: Upgrade\r\n"
             "Sec-WebSocket-Accept: %s\r\n\r\n",
             accept_key);

    return send(fd, response, (int)strlen(response), 0) > 0 ? 0 : -1;
}
