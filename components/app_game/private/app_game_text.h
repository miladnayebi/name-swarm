// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Lays a name out in one or two centred lines of baked bold letters and
 * answers whether a screen point lies on a letter. */
#include <stdbool.h>
#include "../include/app_game.h"

enum { APP_GAME_TEXT_MAX_LINES = 2 };

typedef struct {
    char chars[APP_GAME_NAME_MAX + 1];
    uint8_t start;          /**< First char index of this line in `chars`. */
    uint8_t length;
    float left;             /**< Screen x of the line's pen start. */
    float top;              /**< Screen y of mask row 0. */
} app_game_text_line_t;

typedef struct {
    app_game_text_line_t lines[APP_GAME_TEXT_MAX_LINES];
    uint8_t line_count;
    float scale;            /**< Screen pixels per mask pixel. */
    float min_x, min_y, max_x, max_y;   /**< Screen bounds of all letter boxes. */
} app_game_text_layout_t;

/** Lay out `name` (A-Z and spaces) centred in a width x height viewport.
 * Returns false when it has no letters. */
bool app_game_text_layout(const char *name, uint16_t width, uint16_t height,
                          app_game_text_layout_t *layout);

/** True when screen point (x, y) is inside a letter's ink. */
bool app_game_text_ink(const app_game_text_layout_t *layout, float x, float y);
