// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Colours and small widgets shared by the view's source files. */
#include "raylib_lite_raylib.h"

#define COLOUR_WHITE   ((Color){255, 255, 255, 255})
#define COLOUR_ORANGE  ((Color){255, 76, 0, 255})
#define COLOUR_KEY     ((Color){22, 22, 22, 255})
#define COLOUR_OK_OFF  ((Color){72, 22, 0, 255})
#define COLOUR_RULE    ((Color){64, 64, 64, 255})
#define COLOUR_RING    ((Color){46, 46, 46, 255})
#define COLOUR_BLACK   ((Color){0, 0, 0, 255})

/** `c` with its RGB scaled by k (0..1). */
Color game_view_scale(Color c, float k);
/** Rounded button with a centred dot-matrix label. */
void game_view_button(int x, int y, int w, int h, const char *label, Color fill, Color ink,
                      float pitch);
/** Dot text whose vertical centre is at `centre_y`. */
void game_view_text(const char *text, float centre_y, float pitch, Color colour);
