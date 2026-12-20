// SPDX-License-Identifier: Apache-2.0
#include <stdlib.h>
#include <string.h>
#include "private/media_sink.h"

enum { SINK_FIRST_CAPACITY = 16 * 1024 };

static bool reserve(media_sink_t *sink, size_t extra)
{
    if (sink->failed) {
        return false;
    }
    if (sink->size + extra <= sink->capacity) {
        return true;
    }
    size_t capacity = sink->capacity ? sink->capacity : SINK_FIRST_CAPACITY;
    while (capacity < sink->size + extra) {
        capacity *= 2;
    }
    uint8_t *grown = realloc(sink->data, capacity);
    if (!grown) {
        sink->failed = true;
        return false;
    }
    sink->data = grown;
    sink->capacity = capacity;
    return true;
}

void media_sink_bytes(media_sink_t *sink, const void *bytes, size_t count)
{
    if (count && reserve(sink, count)) {
        memcpy(sink->data + sink->size, bytes, count);
        sink->size += count;
    }
}

void media_sink_byte(media_sink_t *sink, uint8_t byte)
{
    media_sink_bytes(sink, &byte, 1);
}

void media_sink_u16le(media_sink_t *sink, uint16_t value)
{
    const uint8_t b[2] = {(uint8_t)value, (uint8_t)(value >> 8)};
    media_sink_bytes(sink, b, 2);
}

void media_sink_u32be(media_sink_t *sink, uint32_t value)
{
    const uint8_t b[4] = {(uint8_t)(value >> 24), (uint8_t)(value >> 16), (uint8_t)(value >> 8),
                          (uint8_t)value
                         };
    media_sink_bytes(sink, b, 4);
}

void media_sink_free(media_sink_t *sink)
{
    free(sink->data);
    *sink = (media_sink_t) {
        0
    };
}
