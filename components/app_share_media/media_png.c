// SPDX-License-Identifier: Apache-2.0
#include <string.h>
#include "private/media_png.h"

enum {
    MATCH_MIN = 3,
    MATCH_MAX = 258,
    END_OF_BLOCK = 256,
};

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t size)
{
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

/* Bits are packed LSB first; Huffman codes are sent most significant bit first. */
typedef struct {
    media_sink_t *sink;
    uint32_t bits;
    int count;
} bit_writer_t;

static void put_bits(bit_writer_t *w, uint32_t value, int count)
{
    w->bits |= value << w->count;
    w->count += count;
    while (w->count >= 8) {
        media_sink_byte(w->sink, (uint8_t)w->bits);
        w->bits >>= 8;
        w->count -= 8;
    }
}

static void put_huffman(bit_writer_t *w, uint32_t code, int length)
{
    uint32_t reversed = 0;
    for (int i = 0; i < length; ++i) {
        reversed = (reversed << 1) | ((code >> i) & 1U);
    }
    put_bits(w, reversed, length);
}

/* Fixed literal/length code (RFC 1951 3.2.6). */
static void put_symbol(bit_writer_t *w, int symbol)
{
    if (symbol < 144) {
        put_huffman(w, 0x30U + (uint32_t)symbol, 8);
    } else if (symbol < 256) {
        put_huffman(w, 0x190U + (uint32_t)(symbol - 144), 9);
    } else if (symbol < 280) {
        put_huffman(w, (uint32_t)(symbol - 256), 7);
    } else {
        put_huffman(w, 0xC0U + (uint32_t)(symbol - 280), 8);
    }
}

static const uint16_t s_length_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uint8_t s_length_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

/* A copy of the previous byte, `length` times (distance 1). */
static void put_run(bit_writer_t *w, int length)
{
    int code = 28;
    while (s_length_base[code] > length) {
        --code;
    }
    put_symbol(w, 257 + code);
    if (s_length_extra[code]) {
        put_bits(w, (uint32_t)(length - s_length_base[code]), s_length_extra[code]);
    }
    put_huffman(w, 0, 5);   /* distance code 0 = distance 1 */
}

typedef struct {
    bit_writer_t w;
    uint32_t adler_a, adler_b;
    int previous;           /* last byte emitted, -1 at the start */
    int run;                /* pending repeats of `previous` */
} deflater_t;

static void flush_run(deflater_t *d)
{
    while (d->run >= MATCH_MIN) {
        const int length = d->run > MATCH_MAX ? MATCH_MAX : d->run;
        put_run(&d->w, length);
        d->run -= length;
    }
    for (; d->run > 0; --d->run) {   /* 1 or 2 left: cheaper as literals */
        put_symbol(&d->w, d->previous);
    }
}

static void deflate_byte(deflater_t *d, uint8_t byte)
{
    d->adler_a = (d->adler_a + byte) % 65521U;
    d->adler_b = (d->adler_b + d->adler_a) % 65521U;
    if (byte == d->previous) {
        ++d->run;
        return;
    }
    flush_run(d);
    put_symbol(&d->w, byte);
    d->previous = byte;
}

static void chunk(media_sink_t *sink, const char type[4], const uint8_t *data, size_t size)
{
    media_sink_u32be(sink, (uint32_t)size);
    media_sink_bytes(sink, type, 4);
    media_sink_bytes(sink, data, size);
    uint32_t crc = crc32_update(0, (const uint8_t *)type, 4);
    crc = crc32_update(crc, data, size);
    media_sink_u32be(sink, crc);
}

void media_png_write(media_sink_t *sink, const uint8_t *pixels)
{
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    media_sink_bytes(sink, signature, sizeof(signature));
    const uint8_t header[13] = {0, 0, MEDIA_SIZE >> 8, MEDIA_SIZE & 0xFF, 0, 0, MEDIA_SIZE >> 8,
                                MEDIA_SIZE & 0xFF, 8, 3, 0, 0, 0
                               };   /* 8-bit palette, deflate, no filter method, no interlace */
    chunk(sink, "IHDR", header, sizeof(header));
    chunk(sink, "PLTE", &media_palette[0][0], sizeof(media_palette));

    /* Build the IDAT payload in a separate sink so its length is known. */
    media_sink_t idat = {0};
    deflater_t d = {.w = {.sink = &idat}, .adler_a = 1, .adler_b = 0, .previous = -1};
    media_sink_byte(&idat, 0x78);
    media_sink_byte(&idat, 0x01);
    put_bits(&d.w, 1, 1);           /* final block */
    put_bits(&d.w, 1, 2);           /* fixed Huffman */
    for (int y = 0; y < MEDIA_SIZE; ++y) {
        deflate_byte(&d, 0);        /* filter: none */
        const uint8_t *row = pixels + (size_t)y * MEDIA_SIZE;
        for (int x = 0; x < MEDIA_SIZE; ++x) {
            deflate_byte(&d, row[x]);
        }
    }
    flush_run(&d);
    put_symbol(&d.w, END_OF_BLOCK);
    if (d.w.count) {
        put_bits(&d.w, 0, 8 - d.w.count);
    }
    media_sink_u32be(&idat, (d.adler_b << 16) | d.adler_a);
    if (idat.failed) {
        sink->failed = true;
    } else {
        chunk(sink, "IDAT", idat.data, idat.size);
    }
    media_sink_free(&idat);
    chunk(sink, "IEND", NULL, 0);
}
