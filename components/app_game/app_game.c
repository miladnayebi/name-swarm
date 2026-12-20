// SPDX-License-Identifier: Apache-2.0
/* Screens and touch: idle swarm -> keyboard -> name. Sharing screens are in
 * app_game_share.c, physics in app_game_swarm.c, letter layout in app_game_text.c. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "include/app_game.h"
#include "private/app_game_internal.h"
#include "private/app_game_text.h"

enum {
    TAP_MAX_TICKS = APP_GAME_TICK_HZ * 3 / 10,  /* 0.3 s */
    HOLD_TICKS = APP_GAME_TICK_HZ,              /* 1 s to type a new name */
    KEY_FLASH_TICKS = 4,
    SHAKE_COOLDOWN_TICKS = APP_GAME_TICK_HZ / 2,
    DEFAULT_SEED = 0x2F6E2B1U,
};

#define TAP_MOVE_LIMIT      10.0f   /* px a tap may drift */
#define GRAVITY_SMOOTHING   0.15f   /* low-pass weight per accelerometer sample */
#define BASELINE_SMOOTHING  0.02f   /* ~1 s at the Board's 20 ms samples */
#define SHAKE_THRESHOLD_G   0.85f   /* deviation from the smoothed reading */

/* Keyboard: 7 columns of 54x50 keys with 6 px gaps, then a wide OK button.
 * Left edge (480 - (7*54 + 6*6)) / 2 = 33; rows start at y = 196. */
#define KEY(i, letter) {33 + ((i) % 7) * 60, 196 + ((i) / 7) * 56, 54, 50, letter, APP_GAME_KEY_LETTER}
static const app_game_key_t s_keys[] = {
    KEY(0, 'A'), KEY(1, 'B'), KEY(2, 'C'), KEY(3, 'D'), KEY(4, 'E'), KEY(5, 'F'), KEY(6, 'G'),
    KEY(7, 'H'), KEY(8, 'I'), KEY(9, 'J'), KEY(10, 'K'), KEY(11, 'L'), KEY(12, 'M'), KEY(13, 'N'),
    KEY(14, 'O'), KEY(15, 'P'), KEY(16, 'Q'), KEY(17, 'R'), KEY(18, 'S'), KEY(19, 'T'), KEY(20, 'U'),
    KEY(21, 'V'), KEY(22, 'W'), KEY(23, 'X'), KEY(24, 'Y'), KEY(25, 'Z'),
    {33 + 5 * 60, 196 + 3 * 56, 54, 50, 0, APP_GAME_KEY_SPACE},
    {33 + 6 * 60, 196 + 3 * 56, 54, 50, 0, APP_GAME_KEY_BACKSPACE},
    {170, 424, 140, 42, 0, APP_GAME_KEY_OK},
};
#undef KEY
enum { KEY_COUNT = sizeof(s_keys) / sizeof(s_keys[0]) };

/* Keeps the particle count; everything else returns to the idle swarm. */
static void reset_state(app_game_handle_t game)
{
    const uint16_t count = game->state.particles;
    app_game_swarm_scatter(game->swarm);
    game->state = (app_game_snapshot_t) {
        .phase = APP_GAME_PHASE_IDLE,
        .pressed_key = -1,
        .particles = count,
        .bt_device = -1,
    };
    game->command_head = game->command_count = 0;
    game->next_anim = APP_GAME_ANIM_SWARM;
    game->touch = (app_game_touch_t) {
        0
    };
    game->gravity_valid = false;
    game->gravity_x = game->gravity_y = game->gravity_z = 0.0f;
    game->baseline_x = game->baseline_y = 0.0f;
    game->last_shake_tick = 0;
    game->key_flash = 0;
}

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *ret_handle)
{
    if (!ret_handle) {
        return APP_GAME_INVALID_ARGUMENT;
    }
    *ret_handle = NULL;
    if (!config || !config->width || !config->height || config->particle_count > APP_GAME_MAX_PARTICLES
            || (!config->alloc) != (!config->release)) {
        return APP_GAME_INVALID_ARGUMENT;
    }
    app_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return APP_GAME_NO_MEMORY;
    }
    game->config = *config;
    const uint16_t count = config->particle_count ? config->particle_count : APP_GAME_DEFAULT_PARTICLES;
    game->swarm = app_game_swarm_create(config, count, config->seed ? config->seed : DEFAULT_SEED);
    if (!game->swarm) {
        free(game);
        return APP_GAME_NO_MEMORY;
    }
    game->state.particles = count;
    reset_state(game);
    *ret_handle = game;
    return APP_GAME_OK;
}

void app_game_destroy(app_game_handle_t *handle)
{
    if (handle && *handle) {
        app_game_swarm_destroy((*handle)->swarm, &(*handle)->config);
        free(*handle);
        *handle = NULL;
    }
}

void app_game_reset(app_game_handle_t game)
{
    if (game) {
        reset_state(game);
    }
}

static bool show_name(app_game_handle_t game);

bool app_game_present_name(app_game_handle_t game, const char *name, app_game_anim_t anim)
{
    if (!game || !name || anim >= APP_GAME_ANIM_COUNT) {
        return false;
    }
    reset_state(game);
    strncpy(game->state.typed, name, APP_GAME_NAME_MAX);
    game->state.typed[APP_GAME_NAME_MAX] = '\0';
    game->next_anim = anim;
    return show_name(game);
}

void app_game_set_paused(app_game_handle_t game, bool paused)
{
    if (game) {
        game->state.paused = paused;
        game->touch.down = false;
    }
}

void app_game_enter_phase(app_game_handle_t game, app_game_phase_t phase)
{
    game->state.phase = phase;
    game->state.phase_tick = game->state.tick;
}

void app_game_flash(app_game_handle_t game, int8_t index)
{
    game->state.pressed_key = index;
    game->key_flash = KEY_FLASH_TICKS;
}

static void open_keyboard(app_game_handle_t game, const char *prefill)
{
    app_game_enter_phase(game, APP_GAME_PHASE_KEYBOARD);
    strncpy(game->state.typed, prefill, APP_GAME_NAME_MAX);
    game->state.typed[APP_GAME_NAME_MAX] = '\0';
    game->state.hold = 0.0f;
    app_game_swarm_release(game->swarm);
}

static bool show_name(app_game_handle_t game)
{
    app_game_text_layout_t layout;
    if (!app_game_text_layout(game->state.typed, game->config.width, game->config.height, &layout)) {
        return false;
    }
    /* Store the cleaned text the layout actually shows. */
    memcpy(game->state.name, layout.lines[0].chars, sizeof(game->state.name));
    return app_game_form_name(game);
}

bool app_game_form_name(app_game_handle_t game)
{
    app_game_text_layout_t layout;
    if (!app_game_text_layout(game->state.name, game->config.width, game->config.height, &layout)) {
        return false;
    }
    app_game_enter_phase(game, APP_GAME_PHASE_NAME);
    game->state.anim = game->next_anim;
    app_game_swarm_form(game->swarm, &layout, game->next_anim);
    game->next_anim = (app_game_anim_t)((game->next_anim + 1) % APP_GAME_ANIM_COUNT);
    return true;
}

static void burst(app_game_handle_t game)
{
    ++game->state.bursts;
    if (game->state.phase == APP_GAME_PHASE_NAME) {
        game->state.anim = game->next_anim;
        app_game_swarm_burst(game->swarm, game->next_anim);
        game->next_anim = (app_game_anim_t)((game->next_anim + 1) % APP_GAME_ANIM_COUNT);
    } else {
        app_game_swarm_burst(game->swarm, game->state.anim);
    }
}

static void press_key(app_game_handle_t game, int index)
{
    const app_game_key_t *key = &s_keys[index];
    char *typed = game->state.typed;
    const size_t length = strlen(typed);
    app_game_flash(game, (int8_t)index);
    switch (key->kind) {
    case APP_GAME_KEY_LETTER:
        if (length < APP_GAME_NAME_MAX) {
            typed[length] = key->letter;
            typed[length + 1] = '\0';
        }
        break;
    case APP_GAME_KEY_SPACE:
        if (length > 0 && length < APP_GAME_NAME_MAX && typed[length - 1] != ' ') {
            typed[length] = ' ';
            typed[length + 1] = '\0';
        }
        break;
    case APP_GAME_KEY_BACKSPACE:
        if (length > 0) {
            typed[length - 1] = '\0';
        }
        break;
    case APP_GAME_KEY_OK:
        show_name(game);   /* no letters: OK stays inert */
        break;
    }
}

static int key_at(float x, float y)
{
    for (int i = 0; i < KEY_COUNT; ++i) {
        const app_game_key_t *k = &s_keys[i];
        if (x >= k->x && x < k->x + k->w && y >= k->y && y < k->y + k->h) {
            return i;
        }
    }
    return -1;
}

void app_game_set_pointer(app_game_handle_t game, int32_t x, int32_t y, bool pressed)
{
    if (!game || game->state.paused) {
        return;
    }
    const int32_t w = game->config.width, h = game->config.height;
    x = x < 0 ? 0 : (x >= w ? w - 1 : x);
    y = y < 0 ? 0 : (y >= h ? h - 1 : y);
    game->state.pointer_x = x;
    game->state.pointer_y = y;
    game->state.pointer_down = pressed;
    app_game_touch_t *touch = &game->touch;
    if (pressed && !touch->down) {
        *touch = (app_game_touch_t) {
            .down = true, .x = (float)x, .y = (float)y, .start_x = (float)x, .start_y = (float)y,
            .start_tick = game->state.tick,
        };
        if (game->state.phase == APP_GAME_PHASE_KEYBOARD) {
            const int key = key_at((float)x, (float)y);
            if (key >= 0) {
                press_key(game, key);
            }
            touch->consumed = true;   /* keys act on press, like the prototype */
        } else if (game->state.phase == APP_GAME_PHASE_SHARE
                   || game->state.phase == APP_GAME_PHASE_BLUETOOTH) {
            app_game_share_press(game, (float)x, (float)y);
            touch->consumed = true;
        } else if (game->state.phase == APP_GAME_PHASE_NAME
                   && app_game_share_hit_icon((float)x, (float)y)) {
            /* The share icon acts on press, so the hold ring never starts on it. */
            app_game_share_open(game);
            touch->consumed = true;
        }
        return;
    }
    if (pressed) {
        touch->x = (float)x;
        touch->y = (float)y;
        const float dx = touch->x - touch->start_x, dy = touch->y - touch->start_y;
        if (dx * dx + dy * dy > TAP_MOVE_LIMIT * TAP_MOVE_LIMIT) {
            touch->moved = true;
        }
        return;
    }
    if (!touch->down) {
        return;
    }
    touch->down = false;
    game->state.hold = 0.0f;
    const bool tap = !touch->consumed && !touch->moved
                     && game->state.tick - touch->start_tick <= TAP_MAX_TICKS;
    if (!tap) {
        return;
    }
    if (game->state.phase == APP_GAME_PHASE_IDLE) {
        open_keyboard(game, "");
    } else if (game->state.phase == APP_GAME_PHASE_NAME) {
        burst(game);
    }
}

void app_game_push_accel(app_game_handle_t game, float ax, float ay, float az)
{
    if (!game || game->state.paused) {
        return;
    }
    if (!game->gravity_valid) {
        game->gravity_x = ax;
        game->gravity_y = ay;
        game->gravity_z = az;
        game->baseline_x = ax;
        game->baseline_y = ay;
        game->gravity_valid = true;
        return;
    }
    const float dx = ax - game->gravity_x, dy = ay - game->gravity_y, dz = az - game->gravity_z;
    const float jolt = sqrtf(dx * dx + dy * dy + dz * dz);
    game->gravity_x += dx * GRAVITY_SMOOTHING;
    game->gravity_y += dy * GRAVITY_SMOOTHING;
    game->gravity_z += dz * GRAVITY_SMOOTHING;
    game->baseline_x += (game->gravity_x - game->baseline_x) * BASELINE_SMOOTHING;
    game->baseline_y += (game->gravity_y - game->baseline_y) * BASELINE_SMOOTHING;
    if (jolt > SHAKE_THRESHOLD_G) {
        app_game_shake(game);
    }
}

void app_game_shake(app_game_handle_t game)
{
    if (!game || game->state.paused
            || (game->state.phase != APP_GAME_PHASE_IDLE && game->state.phase != APP_GAME_PHASE_NAME)) {
        return;
    }
    if (game->state.shakes && game->state.tick - game->last_shake_tick < SHAKE_COOLDOWN_TICKS) {
        return;
    }
    game->last_shake_tick = game->state.tick;
    ++game->state.shakes;
    burst(game);
}

static void update_hold(app_game_handle_t game)
{
    app_game_touch_t *touch = &game->touch;
    if (game->state.phase != APP_GAME_PHASE_NAME || !touch->down || touch->consumed || touch->moved) {
        game->state.hold = 0.0f;
        return;
    }
    const uint32_t held = game->state.tick - touch->start_tick;
    game->state.hold = held >= HOLD_TICKS ? 1.0f : (float)held / HOLD_TICKS;
    if (held >= HOLD_TICKS) {
        touch->consumed = true;
        open_keyboard(game, game->state.name);
    }
}

void app_game_update(app_game_handle_t game)
{
    if (!game || game->state.paused) {
        return;
    }
    ++game->state.tick;
    update_hold(game);
    app_game_share_tick(game);
    if (game->key_flash && --game->key_flash == 0) {
        game->state.pressed_key = -1;
    }
    const app_game_touch_t *touch = &game->touch;
    const bool touch_moves_particles = game->state.phase == APP_GAME_PHASE_IDLE
                                       || game->state.phase == APP_GAME_PHASE_NAME;
    const app_game_swarm_pusher_t pusher = {
        .active = touch->down && !touch->consumed && touch_moves_particles,
        .x = touch->x, .y = touch->y,
    };
    /* Tilt away from the resting pose, so a board standing upright does not
     * pull everything down; zero until the accelerometer reports. */
    const float gx = game->gravity_valid ? game->gravity_x - game->baseline_x : 0.0f;
    const float gy = game->gravity_valid ? game->gravity_y - game->baseline_y : 0.0f;
    app_game_swarm_update(game->swarm, &pusher, gx, gy);
    game->state.homed = app_game_swarm_homed(game->swarm);
    game->state.settled = app_game_swarm_settled(game->swarm);
}

app_game_snapshot_t app_game_read(app_game_handle_t game)
{
    return game ? game->state : (app_game_snapshot_t) {
        0
    };
}

app_game_particles_t app_game_particles(app_game_handle_t game)
{
    return game ? app_game_swarm_view(game->swarm) : (app_game_particles_t) {
        0
    };
}

const app_game_key_t *app_game_keys(size_t *count)
{
    if (count) {
        *count = KEY_COUNT;
    }
    return s_keys;
}
