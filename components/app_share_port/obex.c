// SPDX-License-Identifier: Apache-2.0
#include <string.h>
#include "private/obex.h"

enum {
    OP_CONNECT = 0x80,
    OP_DISCONNECT = 0x81,
    OP_PUT = 0x02,
    OP_PUT_FINAL = 0x82,
    VERSION_1_0 = 0x10,
    HEADER_NAME = 0x01,             /* null-terminated UTF-16BE */
    HEADER_TYPE = 0x42,             /* null-terminated bytes */
    HEADER_LENGTH = 0xC3,           /* 4-byte object length */
    HEADER_BODY = 0x48,
    HEADER_END_OF_BODY = 0x49,
    HEADER_CONNECTION_ID = 0xCB,
    HEADER_KIND_MASK = 0xC0,        /* top bits select the header encoding */
    KIND_UNICODE = 0x00,
    KIND_BYTES = 0x40,
    KIND_ONE_BYTE = 0x80,
    KIND_FOUR_BYTES = 0xC0,
    PREFIX = 3,                     /* opcode + 16-bit length */
    CONNECT_FIELDS = 4,             /* version, flags, 16-bit max packet */
    BODY_HEADER = 3,
};

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    put_u16(p, (uint16_t)(v >> 16));
    put_u16(p + 2, (uint16_t)v);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

size_t obex_reader_feed(obex_reader_t *r, const uint8_t *data, size_t size, bool *done)
{
    size_t used = 0;
    *done = false;
    while (used < size) {
        if (r->length && r->have >= r->length) {
            break;
        }
        if (r->have < OBEX_READER_KEEP) {
            r->bytes[r->have] = data[used];
        }
        ++r->have;
        ++used;
        if (r->have == PREFIX) {
            r->length = get_u16(&r->bytes[1]);
            if (r->length < PREFIX) {
                r->length = PREFIX;     /* malformed: end the reply here */
            }
        }
    }
    *done = r->length && r->have >= r->length;
    return used;
}

bool obex_reader_parse(const obex_reader_t *r, bool connect_reply, obex_response_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!r->length || r->have < r->length) {
        return false;
    }
    out->code = r->bytes[0];
    const size_t kept = r->length < OBEX_READER_KEEP ? r->length : OBEX_READER_KEEP;
    size_t i = PREFIX;
    if (connect_reply) {
        if (kept < PREFIX + CONNECT_FIELDS) {
            return true;
        }
        out->max_packet = get_u16(&r->bytes[PREFIX + 2]);
        i += CONNECT_FIELDS;
    }
    while (i < kept) {
        const uint8_t id = r->bytes[i];
        size_t length;
        switch (id & HEADER_KIND_MASK) {
        case KIND_ONE_BYTE:
            length = 2;
            break;
        case KIND_FOUR_BYTES:
            length = 5;
            break;
        default:
            if (i + 3 > kept) {
                return true;
            }
            length = get_u16(&r->bytes[i + 1]);
            break;
        }
        if (length == 0 || i + length > kept) {
            return true;
        }
        if (id == HEADER_CONNECTION_ID) {
            out->has_connection_id = true;
            out->connection_id = ((uint32_t)get_u16(&r->bytes[i + 1]) << 16) | get_u16(&r->bytes[i + 3]);
        }
        i += length;
    }
    return true;
}

size_t obex_connect_request(uint8_t *out, size_t capacity, uint16_t max_packet)
{
    const size_t length = PREFIX + CONNECT_FIELDS;
    if (capacity < length) {
        return 0;
    }
    out[0] = OP_CONNECT;
    put_u16(&out[1], (uint16_t)length);
    out[3] = VERSION_1_0;
    out[4] = 0;
    put_u16(&out[5], max_packet);
    return length;
}

size_t obex_disconnect_request(uint8_t *out, size_t capacity, const obex_response_t *connection)
{
    const bool id = connection && connection->has_connection_id;
    const size_t length = PREFIX + (id ? 5 : 0);
    if (capacity < length) {
        return 0;
    }
    out[0] = OP_DISCONNECT;
    put_u16(&out[1], (uint16_t)length);
    if (id) {
        out[3] = HEADER_CONNECTION_ID;
        put_u32(&out[4], connection->connection_id);
    }
    return length;
}

void obex_put_begin(obex_put_t *put, const uint8_t *data, size_t size, const char *name, const char *type,
                    uint16_t packet_max, const obex_response_t *connection)
{
    *put = (obex_put_t) {
        .data = data, .size = size, .name = name, .type = type,
        .packet_max = packet_max < OBEX_PACKET_MIN ? OBEX_PACKET_MIN : packet_max,
        .has_connection_id = connection && connection->has_connection_id,
        .connection_id = connection ? connection->connection_id : 0,
    };
}

/* Name, Type and Length headers; only in the first packet. */
static size_t object_headers(const obex_put_t *put, uint8_t *out, size_t room)
{
    const size_t name_chars = strlen(put->name) + 1;     /* with the terminator */
    const size_t type_bytes = strlen(put->type) + 1;
    const size_t need = 3 + 2 * name_chars + 3 + type_bytes + 5;
    if (need > room) {
        return 0;
    }
    uint8_t *p = out;
    *p++ = HEADER_NAME;
    put_u16(p, (uint16_t)(3 + 2 * name_chars));
    p += 2;
    for (size_t i = 0; i < name_chars; ++i) {
        *p++ = 0;                                       /* ASCII as UTF-16BE */
        *p++ = (uint8_t)put->name[i];
    }
    *p++ = HEADER_TYPE;
    put_u16(p, (uint16_t)(3 + type_bytes));
    p += 2;
    memcpy(p, put->type, type_bytes);
    p += type_bytes;
    *p++ = HEADER_LENGTH;
    put_u32(p, (uint32_t)put->size);
    p += 4;
    return (size_t)(p - out);
}

size_t obex_put_next(obex_put_t *put, uint8_t *out, size_t capacity, bool *final)
{
    *final = false;
    if (put->finished || capacity < put->packet_max) {
        return 0;
    }
    size_t at = PREFIX;
    if (put->has_connection_id) {
        out[at] = HEADER_CONNECTION_ID;
        put_u32(&out[at + 1], put->connection_id);
        at += 5;
    }
    if (!put->headers_sent) {
        const size_t headers = object_headers(put, out + at, put->packet_max - at - BODY_HEADER);
        if (!headers) {
            return 0;       /* name too long for the packet size */
        }
        at += headers;
        put->headers_sent = true;
    }
    const size_t room = put->packet_max - at - BODY_HEADER;
    const size_t left = put->size - put->sent;
    const bool last = left <= room;
    const size_t chunk = last ? left : room;
    out[at] = last ? HEADER_END_OF_BODY : HEADER_BODY;
    put_u16(&out[at + 1], (uint16_t)(BODY_HEADER + chunk));
    memcpy(&out[at + BODY_HEADER], put->data + put->sent, chunk);
    at += BODY_HEADER + chunk;
    put->sent += chunk;
    out[0] = last ? OP_PUT_FINAL : OP_PUT;
    put_u16(&out[1], (uint16_t)at);
    put->finished = last;
    *final = last;
    return at;
}
