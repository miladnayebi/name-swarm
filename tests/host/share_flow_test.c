// SPDX-License-Identifier: Apache-2.0
/* Host check of the sharing screens: taps, requests and status handling. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../components/app_game/include/app_game.h"

static void tap(app_game_handle_t g, int x, int y)
{
    app_game_set_pointer(g, x, y, true);
    app_game_update(g);
    app_game_set_pointer(g, x, y, false);
    app_game_update(g);
}

static void tap_rect(app_game_handle_t g, app_game_rect_t r)
{
    tap(g, r.x + r.w / 2, r.y + r.h / 2);
}

static app_game_command_kind_t next(app_game_handle_t g, app_game_command_t *out)
{
    app_game_command_t c = {0};
    if (!app_game_take_command(g, &c)) {
        return 0;
    }
    if (out) {
        *out = c;
    }
    return c.kind;
}

int main(void)
{
    const app_game_config_t config = {.width = 480, .height = 480};
    app_game_handle_t g = NULL;
    assert(app_game_create(&config, &g) == APP_GAME_OK);
    assert(app_game_present_name(g, "MOSAICO", APP_GAME_ANIM_SWARM));
    assert(app_game_read(g).phase == APP_GAME_PHASE_NAME);

    /* A tap away from the icon still bursts. */
    tap(g, 240, 100);
    assert(app_game_read(g).bursts == 1 && next(g, NULL) == 0);

    /* The share icon opens sharing on press: holding it never fills the
     * hold ring or opens the keyboard. */
    const app_game_rect_t icon = app_game_button_rect(APP_GAME_BUTTON_SHARE);
    app_game_set_pointer(g, icon.x + icon.w / 2, icon.y + icon.h / 2, true);
    assert(app_game_read(g).phase == APP_GAME_PHASE_SHARE);
    for (int i = 0; i < 2 * APP_GAME_TICK_HZ; ++i) {
        app_game_update(g);
        assert(app_game_read(g).phase == APP_GAME_PHASE_SHARE && app_game_read(g).hold == 0.0f);
    }
    app_game_set_pointer(g, icon.x + icon.w / 2, icon.y + icon.h / 2, false);
    app_game_update(g);
    assert(app_game_read(g).phase == APP_GAME_PHASE_SHARE);
    assert(next(g, NULL) == APP_GAME_CMD_WIFI_START);
    app_game_command_t c;
    assert(next(g, &c) == APP_GAME_CMD_MEDIA && c.format == APP_GAME_SHARE_GIF);

    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_PHOTO));
    assert(next(g, &c) == APP_GAME_CMD_MEDIA && c.format == APP_GAME_SHARE_PHOTO);
    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_PHOTO));   /* same format: nothing */
    assert(next(g, NULL) == 0);

    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_ACTION));  /* BLUETOOTH */
    assert(app_game_read(g).phase == APP_GAME_PHASE_BLUETOOTH);
    assert(next(g, NULL) == APP_GAME_CMD_BT_SCAN);

    app_game_share_status_t s = {.bt = APP_GAME_BT_LISTED, .bt_count = 2};
    strcpy(s.bt_names[0], "PHONE");
    strcpy(s.bt_names[1], "LAPTOP");
    app_game_set_share_status(g, &s);
    tap_rect(g, app_game_device_rect(3));                        /* empty row: nothing */
    assert(next(g, NULL) == 0);
    tap_rect(g, app_game_device_rect(1));
    assert(next(g, &c) == APP_GAME_CMD_BT_SEND && c.device == 1 && c.format == APP_GAME_SHARE_PHOTO);
    assert(app_game_read(g).bt_device == 1);

    s.bt = APP_GAME_BT_FAILED;
    s.bt_error = APP_GAME_BT_ERROR_DECLINED;
    app_game_set_share_status(g, &s);
    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_ACTION));  /* TRY AGAIN */
    assert(next(g, &c) == APP_GAME_CMD_BT_SEND && c.device == 1);

    s.bt = APP_GAME_BT_SENDING;
    app_game_set_share_status(g, &s);
    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_ACTION));  /* ignored while sending */
    assert(next(g, NULL) == 0);
    s.bt = APP_GAME_BT_SENT;
    app_game_set_share_status(g, &s);
    for (int i = 0; i < APP_GAME_TICK_HZ * 2; ++i) {
        app_game_update(g);
    }
    assert(app_game_read(g).phase == APP_GAME_PHASE_NAME);      /* SENT closes itself */
    assert(next(g, NULL) == APP_GAME_CMD_SHARE_CLOSE);

    /* BACK from the share screen re-forms the name. */
    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_SHARE));
    while (next(g, NULL)) {
    }
    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_BACK));
    assert(app_game_read(g).phase == APP_GAME_PHASE_NAME);
    assert(next(g, NULL) == APP_GAME_CMD_SHARE_CLOSE);

    /* Shake does nothing on the sharing screens. */
    tap_rect(g, app_game_button_rect(APP_GAME_BUTTON_SHARE));
    const uint32_t shakes = app_game_read(g).shakes;
    app_game_shake(g);
    assert(app_game_read(g).shakes == shakes);

    app_game_destroy(&g);
    puts("share flow: ok");
    return 0;
}
