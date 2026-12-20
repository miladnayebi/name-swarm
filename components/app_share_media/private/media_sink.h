// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Growable byte buffer; after a failed allocation every write is ignored and
 * `failed` stays set, so encoders check once at the end. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    size_t size;
    size_t capacity;
    bool failed;
} media_sink_t;

void media_sink_bytes(media_sink_t *sink, const void *bytes, size_t count);
void media_sink_byte(media_sink_t *sink, uint8_t byte);
void media_sink_u16le(media_sink_t *sink, uint16_t value);
void media_sink_u32be(media_sink_t *sink, uint32_t value);
void media_sink_free(media_sink_t *sink);
