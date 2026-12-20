// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Dot-matrix drawing in the style of the ESP-Mosaico boot splash:
 * 5x6 glyphs of round dots, each dot 2/3 of the pitch wide. */
#include "raylib_lite_raylib.h"

/** Draw one dot of the given diameter centred at (x, y). */
void dot_draw_dot(float x, float y, float diameter, Color color);

/** Pixel width of `text` at `pitch` pixels per grid cell. */
float dot_draw_text_width(const char *text, float pitch);

/** Draw `text` with its top edge at `top`, horizontally centred on `centre_x`.
 * Characters without a glyph draw as blanks. */
void dot_draw_text_centred(const char *text, float centre_x, float top, float pitch, Color color);
