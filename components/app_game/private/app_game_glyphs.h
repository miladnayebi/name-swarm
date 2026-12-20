// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Baked 1-bit masks of bold A-Z (see tools/gen_glyphs.py). */
#include <stdint.h>

enum {
    APP_GAME_GLYPH_COUNT = 26,
    APP_GAME_GLYPH_ROWS = 72,   /**< Mask rows; row APP_GAME_GLYPH_CAP is the baseline. */
    APP_GAME_GLYPH_CAP = 64,    /**< Cap height in mask rows. */
};

typedef struct {
    uint8_t advance;     /**< Pen advance in mask pixels. */
    int8_t left;         /**< Ink start relative to the pen. */
    uint8_t width;       /**< Mask width in pixels. */
    uint8_t stride;      /**< Bytes per mask row, MSB leftmost. */
    const uint8_t *bits; /**< APP_GAME_GLYPH_ROWS * stride bytes. */
} app_game_glyph_t;

extern const app_game_glyph_t app_game_glyphs[APP_GAME_GLYPH_COUNT];
extern const uint8_t app_game_glyph_space_advance;
