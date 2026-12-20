// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <string.h>
#include "private/media_canvas.h"

enum {
    BLACK = 0, WHITE_DIM = 1, WHITE_LOW = 2, WHITE_MID = 3, WHITE_HIGH = 4,
    ORANGE_DIM = 5, ORANGE_HIGH = 6, WHITE_FULL = 7,
    TWINKLE_STEP_X4 = 11,   /* matches game_view.c: ~2 rad/s */
};

/* Shades of the screen colours: white 255,255,255 and orange 255,76,0. */
const uint8_t media_palette[MEDIA_PALETTE_SIZE][3] = {
    {0, 0, 0}, {77, 77, 77}, {110, 110, 110}, {191, 191, 191}, {242, 242, 242},
    {97, 29, 0}, {242, 72, 0}, {255, 255, 255},
};

static void put(uint8_t *pixels, int x, int y, int size, uint8_t index)
{
    for (int dy = 0; dy < size; ++dy) {
        if (y + dy < 0 || y + dy >= MEDIA_SIZE) {
            continue;
        }
        uint8_t *row = pixels + (size_t)(y + dy) * MEDIA_SIZE;
        for (int dx = 0; dx < size; ++dx) {
            if (x + dx >= 0 && x + dx < MEDIA_SIZE && row[x + dx] < index) {
                row[x + dx] = index;    /* brighter wins where dots overlap */
            }
        }
    }
}

void media_canvas_draw(uint8_t *pixels, const app_game_particles_t *p, uint32_t tick)
{
    memset(pixels, BLACK, (size_t)MEDIA_SIZE * MEDIA_SIZE);
    const uint32_t twinkle = tick * TWINKLE_STEP_X4 / 4U;
    for (uint16_t i = 0; i < p->count; ++i) {
        const uint8_t flags = p->flags[i];
        const bool homed = flags & APP_GAME_PARTICLE_HOMED;
        const bool orange = flags & APP_GAME_PARTICLE_ORANGE;
        /* Upper half of the twinkle cycle shows the brighter shade. */
        const bool bright = ((uint8_t)(p->phase[i] + twinkle)) < 128;
        uint8_t index;
        if (orange) {
            index = homed ? ORANGE_HIGH : ORANGE_DIM;
        } else if (homed) {
            index = bright ? WHITE_HIGH : WHITE_MID;
        } else {
            index = bright ? WHITE_LOW : WHITE_DIM;
        }
        const int size = homed ? 2 : ((flags & APP_GAME_PARTICLE_BIG) ? 2 : 1);
        put(pixels, (int)p->x[i], (int)p->y[i], size, index);
    }
}
