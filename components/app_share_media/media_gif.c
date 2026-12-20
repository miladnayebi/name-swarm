// SPDX-License-Identifier: Apache-2.0
/* LZW with a hashed dictionary; code-size rules follow the widely used
 * public-domain gif.h by Charlie Tangora. */
#include <stdlib.h>
#include <string.h>
#include "private/media_gif.h"

enum {
    MIN_CODE_SIZE = 3,          /* 8 colours */
    MAX_CODE = 4095,
    HASH_SIZE = 5003,           /* prime, > 4096 */
    SUBBLOCK = 255,
};

struct media_gif {
    media_sink_t *sink;
    int32_t keys[HASH_SIZE];    /* (prefix << 8 | byte), -1 when empty */
    uint16_t codes[HASH_SIZE];
    uint8_t block[SUBBLOCK];
    int block_len;
    uint32_t bits;
    int bit_count;
};

static void flush_block(media_gif_t *g)
{
    if (g->block_len) {
        media_sink_byte(g->sink, (uint8_t)g->block_len);
        media_sink_bytes(g->sink, g->block, (size_t)g->block_len);
        g->block_len = 0;
    }
}

static void write_code(media_gif_t *g, uint32_t code, int size)
{
    g->bits |= code << g->bit_count;
    g->bit_count += size;
    while (g->bit_count >= 8) {
        g->block[g->block_len++] = (uint8_t)g->bits;
        g->bits >>= 8;
        g->bit_count -= 8;
        if (g->block_len == SUBBLOCK) {
            flush_block(g);
        }
    }
}

static void clear_dictionary(media_gif_t *g)
{
    memset(g->keys, 0xFF, sizeof(g->keys));
}

media_gif_t *media_gif_begin(media_sink_t *sink)
{
    media_gif_t *g = calloc(1, sizeof(*g));
    if (!g) {
        return NULL;
    }
    g->sink = sink;
    media_sink_bytes(sink, "GIF89a", 6);
    media_sink_u16le(sink, MEDIA_SIZE);
    media_sink_u16le(sink, MEDIA_SIZE);
    media_sink_byte(sink, 0xF2);    /* global table, 8-bit colour resolution, 8 entries */
    media_sink_byte(sink, 0);       /* background index */
    media_sink_byte(sink, 0);       /* square pixels */
    media_sink_bytes(sink, media_palette, sizeof(media_palette));
    /* NETSCAPE2.0: loop forever. */
    static const uint8_t loop[] = {0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E',
                                   '2', '.', '0', 0x03, 0x01, 0x00, 0x00, 0x00
                                  };
    media_sink_bytes(sink, loop, sizeof(loop));
    return g;
}

void media_gif_frame(media_gif_t *g, const uint8_t *pixels, uint16_t delay_cs)
{
    media_sink_t *sink = g->sink;
    static const uint8_t gce_head[] = {0x21, 0xF9, 0x04, 0x04};  /* do not dispose */
    media_sink_bytes(sink, gce_head, sizeof(gce_head));
    media_sink_u16le(sink, delay_cs);
    media_sink_byte(sink, 0);
    media_sink_byte(sink, 0);
    media_sink_byte(sink, 0x2C);
    media_sink_u16le(sink, 0);
    media_sink_u16le(sink, 0);
    media_sink_u16le(sink, MEDIA_SIZE);
    media_sink_u16le(sink, MEDIA_SIZE);
    media_sink_byte(sink, 0);       /* no local table, not interlaced */
    media_sink_byte(sink, MIN_CODE_SIZE);

    const uint32_t clear = 1U << MIN_CODE_SIZE, end = clear + 1U;
    int code_size = MIN_CODE_SIZE + 1;
    uint32_t max_code = end;
    g->bits = 0;
    g->bit_count = 0;
    g->block_len = 0;
    clear_dictionary(g);
    write_code(g, clear, code_size);

    const size_t count = (size_t)MEDIA_SIZE * MEDIA_SIZE;
    uint32_t prefix = pixels[0];
    for (size_t i = 1; i < count; ++i) {
        const uint8_t c = pixels[i];
        const int32_t key = (int32_t)((prefix << 8) | c);
        uint32_t h = ((uint32_t)c << 12 ^ prefix) % HASH_SIZE;
        while (g->keys[h] != -1 && g->keys[h] != key) {
            h = h + 1 == HASH_SIZE ? 0 : h + 1;
        }
        if (g->keys[h] == key) {
            prefix = g->codes[h];
            continue;
        }
        write_code(g, prefix, code_size);
        g->keys[h] = key;
        g->codes[h] = (uint16_t)++max_code;
        if (max_code >= (1U << code_size)) {
            ++code_size;
        }
        if (max_code == MAX_CODE) {
            write_code(g, clear, code_size);
            clear_dictionary(g);
            code_size = MIN_CODE_SIZE + 1;
            max_code = end;
        }
        prefix = c;
    }
    write_code(g, prefix, code_size);
    write_code(g, end, code_size);
    if (g->bit_count) {
        write_code(g, 0, 8 - g->bit_count);
    }
    flush_block(g);
    media_sink_byte(sink, 0);       /* end of image data */
}

void media_gif_end(media_gif_t *g)
{
    if (g) {
        media_sink_byte(g->sink, 0x3B);
        free(g);
    }
}
