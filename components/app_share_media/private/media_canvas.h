// SPDX-License-Identifier: Apache-2.0
#pragma once
/* 8-colour indexed canvas in the app's palette, drawn from a particle view. */
#include <stdint.h>
#include "../../app_game/include/app_game.h"

enum {
    MEDIA_SIZE = 480,               /**< Canvas width and height in pixels. */
    MEDIA_PALETTE_SIZE = 8,
};

/** RGB triplets for MEDIA_PALETTE_SIZE colours; index 0 is black. */
extern const uint8_t media_palette[MEDIA_PALETTE_SIZE][3];

/** Clear `pixels` (MEDIA_SIZE^2 bytes) and draw the particles at `tick`
 * (drives the same twinkle as the screen). */
void media_canvas_draw(uint8_t *pixels, const app_game_particles_t *particles, uint32_t tick);
