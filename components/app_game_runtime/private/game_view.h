// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Draws one frame from the model. Call between BeginDrawing/EndDrawing. */
#include <stdint.h>
#include "../../app_game/include/app_game.h"

/** What the sharing screens need from outside the model. */
typedef struct {
    uint8_t qr_size;                /**< Modules per side; 0 = no QR code yet. */
    const uint8_t *qr_modules;      /**< qr_size^2 bytes, row-major, nonzero = dark. */
} game_view_share_t;

/** Precompute colour ramps; call once before the first frame. */
void game_view_init(void);
/** Draw the particles and the overlay for the current phase. `share` may be NULL. */
void game_view_draw(app_game_handle_t game, const game_view_share_t *share);

/* game_view_share.c */
void game_view_draw_share_icon(uint32_t tick);
void game_view_draw_share(const app_game_snapshot_t *s, const game_view_share_t *share);
void game_view_draw_bluetooth(const app_game_snapshot_t *s);
