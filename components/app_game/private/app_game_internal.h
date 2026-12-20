// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Model instance shared by app_game.c (screens, touch, motion) and
 * app_game_share.c (sharing screens). Not visible outside this component. */
#include "../include/app_game.h"
#include "app_game_swarm.h"

enum { APP_GAME_COMMAND_QUEUE = 8 };

typedef struct {
    bool down;
    bool consumed;          /* a press or hold already acted; ignore until release */
    bool moved;
    float x, y, start_x, start_y;
    uint32_t start_tick;
} app_game_touch_t;

struct app_game {
    app_game_config_t config;
    app_game_swarm_t *swarm;
    app_game_snapshot_t state;
    app_game_anim_t next_anim;
    app_game_touch_t touch;
    bool gravity_valid;
    float gravity_x, gravity_y, gravity_z;   /* smoothed reading, g */
    float baseline_x, baseline_y;            /* slow average: the resting pose */
    uint32_t last_shake_tick;
    uint8_t key_flash;
    app_game_command_t commands[APP_GAME_COMMAND_QUEUE];  /* ring, oldest at head */
    uint8_t command_head;
    uint8_t command_count;
};

/* app_game.c */
/** Form state.name again with the next arrival animation. */
bool app_game_form_name(app_game_handle_t game);
/** Switch phase and remember when it started. */
void app_game_enter_phase(app_game_handle_t game, app_game_phase_t phase);
/** Flash a pressed button (index >= 0) like a key. */
void app_game_flash(app_game_handle_t game, int8_t index);

/* app_game_share.c */
bool app_game_share_hit_icon(float x, float y);
void app_game_share_open(app_game_handle_t game);
void app_game_share_press(app_game_handle_t game, float x, float y);
void app_game_share_tick(app_game_handle_t game);
