// SPDX-License-Identifier: Apache-2.0
/* Sharing screens: what each tap means and which request it sends. The
 * runtime does the work and reports back through app_game_set_share_status(). */
#include <string.h>
#include "private/app_game_internal.h"

enum {
    SENT_SHOWN_TICKS = APP_GAME_TICK_HZ * 2,    /* "SENT" stays 2 s */
    DEVICE_ROW_TOP = 110,
    DEVICE_ROW_PITCH = 62,
};

static const app_game_rect_t s_buttons[APP_GAME_BUTTON_COUNT] = {
    [APP_GAME_BUTTON_SHARE] = {200, 392, 80, 72},
    [APP_GAME_BUTTON_GIF] = {130, 56, 106, 40},
    [APP_GAME_BUTTON_PHOTO] = {244, 56, 106, 40},
    [APP_GAME_BUTTON_BACK] = {82, 404, 150, 44},
    [APP_GAME_BUTTON_ACTION] = {248, 404, 150, 44},
    [APP_GAME_BUTTON_CANCEL] = {170, 404, 140, 44},
};

app_game_rect_t app_game_button_rect(app_game_button_t button)
{
    return button < APP_GAME_BUTTON_COUNT ? s_buttons[button] : (app_game_rect_t) {
        0
    };
}

app_game_rect_t app_game_device_rect(uint8_t index)
{
    return (app_game_rect_t) {
        70, (int16_t)(DEVICE_ROW_TOP + index * DEVICE_ROW_PITCH), 340, 50
    };
}

static bool inside(app_game_rect_t r, float x, float y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

bool app_game_share_hit_icon(float x, float y)
{
    return inside(s_buttons[APP_GAME_BUTTON_SHARE], x, y);
}

static void push(app_game_handle_t game, app_game_command_kind_t kind, uint8_t device)
{
    if (game->command_count == APP_GAME_COMMAND_QUEUE) {
        /* Drop the oldest: newer requests supersede it. */
        game->command_head = (uint8_t)((game->command_head + 1) % APP_GAME_COMMAND_QUEUE);
        --game->command_count;
    }
    const uint8_t slot = (uint8_t)((game->command_head + game->command_count) % APP_GAME_COMMAND_QUEUE);
    game->commands[slot] = (app_game_command_t) {
        .kind = kind, .format = game->state.share_format, .device = device
    };
    ++game->command_count;
}

bool app_game_take_command(app_game_handle_t game, app_game_command_t *command)
{
    if (!game || !command || !game->command_count) {
        return false;
    }
    *command = game->commands[game->command_head];
    game->command_head = (uint8_t)((game->command_head + 1) % APP_GAME_COMMAND_QUEUE);
    --game->command_count;
    return true;
}

void app_game_set_share_status(app_game_handle_t game, const app_game_share_status_t *status)
{
    if (!game || !status) {
        return;
    }
    if (status->bt != game->state.share.bt && game->state.phase == APP_GAME_PHASE_BLUETOOTH) {
        game->state.phase_tick = game->state.tick;   /* times the SENT screen */
    }
    game->state.share = *status;
    if (game->state.share.bt_count > APP_GAME_BT_MAX_DEVICES) {
        game->state.share.bt_count = APP_GAME_BT_MAX_DEVICES;
    }
    for (int i = 0; i < APP_GAME_BT_MAX_DEVICES; ++i) {
        game->state.share.bt_names[i][APP_GAME_BT_NAME_MAX] = '\0';
    }
}

void app_game_share_open(app_game_handle_t game)
{
    app_game_enter_phase(game, APP_GAME_PHASE_SHARE);
    app_game_swarm_release(game->swarm);   /* the name dissolves behind the panel */
    game->state.bt_device = -1;
    push(game, APP_GAME_CMD_WIFI_START, 0);
    push(game, APP_GAME_CMD_MEDIA, 0);
}

static void close_share(app_game_handle_t game)
{
    push(game, APP_GAME_CMD_SHARE_CLOSE, 0);
    game->state.bt_device = -1;
    app_game_form_name(game);
}

static void choose_format(app_game_handle_t game, app_game_share_format_t format)
{
    if (game->state.share_format != format) {
        game->state.share_format = format;
        game->state.share.media_ready = false;
        game->state.share.media_failed = false;
        game->state.share.media_progress = 0.0f;
        push(game, APP_GAME_CMD_MEDIA, 0);
    }
}

static void start_scan(app_game_handle_t game)
{
    game->state.bt_device = -1;
    push(game, APP_GAME_CMD_BT_SCAN, 0);
}

static void press_share_screen(app_game_handle_t game, float x, float y)
{
    if (inside(s_buttons[APP_GAME_BUTTON_GIF], x, y)) {
        choose_format(game, APP_GAME_SHARE_GIF);
    } else if (inside(s_buttons[APP_GAME_BUTTON_PHOTO], x, y)) {
        choose_format(game, APP_GAME_SHARE_PHOTO);
    } else if (inside(s_buttons[APP_GAME_BUTTON_BACK], x, y)) {
        app_game_flash(game, APP_GAME_FLASH_BUTTON_BASE + APP_GAME_BUTTON_BACK);
        close_share(game);
    } else if (inside(s_buttons[APP_GAME_BUTTON_ACTION], x, y)) {
        app_game_flash(game, APP_GAME_FLASH_BUTTON_BASE + APP_GAME_BUTTON_ACTION);
        app_game_enter_phase(game, APP_GAME_PHASE_BLUETOOTH);
        start_scan(game);
    }
}

static void back_to_share(app_game_handle_t game)
{
    push(game, APP_GAME_CMD_BT_CANCEL, 0);
    game->state.bt_device = -1;
    app_game_enter_phase(game, APP_GAME_PHASE_SHARE);
}

static void press_bluetooth_screen(app_game_handle_t game, float x, float y)
{
    const app_game_share_status_t *s = &game->state.share;
    switch (s->bt) {
    case APP_GAME_BT_PAIRING:
    case APP_GAME_BT_CONNECTING:
    case APP_GAME_BT_SENDING:
        if (inside(s_buttons[APP_GAME_BUTTON_CANCEL], x, y)) {
            app_game_flash(game, APP_GAME_FLASH_BUTTON_BASE + APP_GAME_BUTTON_CANCEL);
            back_to_share(game);
        }
        return;
    case APP_GAME_BT_SENT:
        close_share(game);
        return;
    default:
        break;
    }
    if (inside(s_buttons[APP_GAME_BUTTON_BACK], x, y)) {
        app_game_flash(game, APP_GAME_FLASH_BUTTON_BASE + APP_GAME_BUTTON_BACK);
        back_to_share(game);
        return;
    }
    if (inside(s_buttons[APP_GAME_BUTTON_ACTION], x, y) && s->bt != APP_GAME_BT_UNAVAILABLE) {
        app_game_flash(game, APP_GAME_FLASH_BUTTON_BASE + APP_GAME_BUTTON_ACTION);
        if (s->bt == APP_GAME_BT_FAILED && game->state.bt_device >= 0) {
            push(game, APP_GAME_CMD_BT_SEND, (uint8_t)game->state.bt_device);   /* TRY AGAIN */
        } else {
            start_scan(game);                                                     /* SCAN AGAIN */
        }
        return;
    }
    if (s->bt != APP_GAME_BT_SCANNING && s->bt != APP_GAME_BT_LISTED) {
        return;
    }
    for (uint8_t i = 0; i < s->bt_count; ++i) {
        if (inside(app_game_device_rect(i), x, y)) {
            app_game_flash(game, (int8_t)(APP_GAME_FLASH_DEVICE_BASE + i));
            game->state.bt_device = (int8_t)i;
            push(game, APP_GAME_CMD_BT_SEND, i);
            return;
        }
    }
}

void app_game_share_press(app_game_handle_t game, float x, float y)
{
    if (game->state.phase == APP_GAME_PHASE_SHARE) {
        press_share_screen(game, x, y);
    } else {
        press_bluetooth_screen(game, x, y);
    }
}

void app_game_share_tick(app_game_handle_t game)
{
    if (game->state.phase == APP_GAME_PHASE_BLUETOOTH && game->state.share.bt == APP_GAME_BT_SENT
            && game->state.tick - game->state.phase_tick >= SENT_SHOWN_TICKS) {
        close_share(game);
    }
}
