// SPDX-License-Identifier: Apache-2.0
/* Sharing screens, as confirmed in docs/design/share-mockup.html. Layout
 * rectangles come from the model so taps and drawing always agree. */
#include <math.h>
#include <stdio.h>
#include "private/dot_draw.h"
#include "private/game_config.h"
#include "private/game_view.h"
#include "private/game_view_style.h"

enum {
    ICON_CENTRE_Y = 428,
    PROGRESS_DOTS = 48,
    PROGRESS_RADIUS = 120,
    PROGRESS_CENTRE_Y = 230,
    QR_LEFT = 150,
    QR_TOP = 124,
    QR_SIZE = 180,
    QR_QUIET = 10,
    LIST_STATUS_Y = 372,
    SEARCH_BLINK_TICKS = 15,
};

#define PROGRESS_DOT_RADIUS  3.5f
#define ICON_DOT_DIAMETER    4.4f
#define ICON_LEVEL           0.75f
#define LABEL_PITCH          3.0f
#define SMALL_PITCH          2.8f
#define MEDIUM_PITCH         3.2f
#define LARGE_PITCH          4.0f
#define SOFT                 0.8f    /* secondary text brightness */

static void dot(float x, float y)
{
    dot_draw_dot(x, y, ICON_DOT_DIAMETER, game_view_scale(COLOUR_WHITE, ICON_LEVEL));
}

void game_view_draw_share_icon(uint32_t tick)
{
    (void)tick;
    /* Open tray with an arrow leaving it, all in dots. */
    const float cx = GAME_WIDTH / 2.0f, cy = ICON_CENTRE_Y;
    for (int i = 0; i < 6; ++i) {
        dot(cx, cy - 4 - i * 5);
    }
    dot(cx - 5, cy - 24);
    dot(cx + 5, cy - 24);
    dot(cx - 10, cy - 19);
    dot(cx + 10, cy - 19);
    for (int i = 0; i <= 6; ++i) {
        dot(cx - 15 + i * 5, cy + 10);
    }
    dot(cx - 15, cy + 5);
    dot(cx - 15, cy);
    dot(cx + 15, cy + 5);
    dot(cx + 15, cy);
}

static void button(app_game_button_t which, const char *label, bool primary, bool pressed)
{
    const app_game_rect_t r = app_game_button_rect(which);
    const bool lit = primary || pressed;
    game_view_button(r.x, r.y, r.w, r.h, label, lit ? COLOUR_ORANGE : COLOUR_KEY,
                     lit ? COLOUR_BLACK : COLOUR_WHITE, LABEL_PITCH);
}

static bool pressed(const app_game_snapshot_t *s, app_game_button_t which)
{
    return s->pressed_key == APP_GAME_FLASH_BUTTON_BASE + (int)which;
}

static void progress_ring(float progress)
{
    for (int i = 0; i < PROGRESS_DOTS; ++i) {
        const float a = -1.57079633f + 6.28318531f * i / PROGRESS_DOTS;
        const Color c = (float)i / PROGRESS_DOTS < progress ? COLOUR_ORANGE : COLOUR_RING;
        DrawCircleV((Vector2) {
            GAME_WIDTH / 2.0f + cosf(a) * PROGRESS_RADIUS, PROGRESS_CENTRE_Y + sinf(a) * PROGRESS_RADIUS
        }, PROGRESS_DOT_RADIUS, c);
    }
}

static void percent(float progress, float centre_y)
{
    char text[8];
    int value = (int)(progress * 100.0f);
    value = value < 0 ? 0 : (value > 100 ? 100 : value);
    snprintf(text, sizeof(text), "%d%%", value);
    game_view_text(text, centre_y, LARGE_PITCH, COLOUR_ORANGE);
}

static void qr_code(const game_view_share_t *share)
{
    DrawRectangle(QR_LEFT - QR_QUIET, QR_TOP - QR_QUIET, QR_SIZE + 2 * QR_QUIET, QR_SIZE + 2 * QR_QUIET,
                  COLOUR_WHITE);
    const int n = share->qr_size;
    const int module = QR_SIZE / n;     /* whole pixels keep modules crisp */
    const int left = QR_LEFT + (QR_SIZE - module * n) / 2, top = QR_TOP + (QR_SIZE - module * n) / 2;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            if (share->qr_modules[y * n + x]) {
                DrawRectangle(left + x * module, top + y * module, module, module, COLOUR_BLACK);
            }
        }
    }
}

static void wifi_panel(const app_game_snapshot_t *s, const game_view_share_t *share)
{
    const Color soft = game_view_scale(COLOUR_WHITE, SOFT);
    if (s->share.wifi == APP_GAME_WIFI_READY && share && share->qr_size && share->qr_modules) {
        qr_code(share);
        game_view_text("SCAN ON THE SAME WI-FI", 345, SMALL_PITCH, soft);
        return;
    }
    switch (s->share.wifi) {
    case APP_GAME_WIFI_READY:   /* page is up but no code yet */
    case APP_GAME_WIFI_OFF:
    case APP_GAME_WIFI_CONNECTING:
        game_view_text("JOINING WI-FI...", 230, MEDIUM_PITCH, COLOUR_WHITE);
        return;
    case APP_GAME_WIFI_NOT_SET:
        game_view_text("NO WI-FI", 200, 5.0f, COLOUR_WHITE);
        game_view_text("SET IT UP IN VIBE MODE", 250, SMALL_PITCH, soft);
        game_view_text("OR USE BLUETOOTH", 280, SMALL_PITCH, soft);
        return;
    case APP_GAME_WIFI_FAILED:
        game_view_text("WI-FI NOT FOUND", 200, LARGE_PITCH, COLOUR_WHITE);
        game_view_text("CHECK IT IN VIBE MODE", 250, SMALL_PITCH, soft);
        game_view_text("OR USE BLUETOOTH", 280, SMALL_PITCH, soft);
        return;
    }
}

void game_view_draw_share(const app_game_snapshot_t *s, const game_view_share_t *share)
{
    const bool gif = s->share_format == APP_GAME_SHARE_GIF;
    button(APP_GAME_BUTTON_GIF, "GIF", gif, false);
    button(APP_GAME_BUTTON_PHOTO, "PHOTO", !gif, false);
    if (s->share.media_failed) {
        game_view_text("COULD NOT MAKE IT", 220, MEDIUM_PITCH, COLOUR_WHITE);
        game_view_text("NOT ENOUGH MEMORY", 260, SMALL_PITCH, game_view_scale(COLOUR_WHITE, SOFT));
    } else if (!s->share.media_ready) {
        progress_ring(s->share.media_progress);
        game_view_text(gif ? "MAKING GIF" : "MAKING PHOTO", 215, LARGE_PITCH, COLOUR_WHITE);
        percent(s->share.media_progress, 255);
    } else {
        wifi_panel(s, share);
    }
    button(APP_GAME_BUTTON_BACK, "BACK", false, pressed(s, APP_GAME_BUTTON_BACK));
    button(APP_GAME_BUTTON_ACTION, "BLUETOOTH", true, false);
}

static const char *device_name(const app_game_snapshot_t *s)
{
    if (s->bt_device >= 0 && s->bt_device < s->share.bt_count) {
        return s->share.bt_names[s->bt_device];
    }
    return "PHONE";
}

static const char *error_text(app_game_bt_error_t error)
{
    switch (error) {
    case APP_GAME_BT_ERROR_DECLINED:
        return "DECLINED ON THE PHONE";
    case APP_GAME_BT_ERROR_NOT_SUPPORTED:
        return "IT CANNOT RECEIVE FILES";
    case APP_GAME_BT_ERROR_NO_FILE:
        return "THE IMAGE IS NOT READY";
    case APP_GAME_BT_ERROR_NO_ANSWER:
    case APP_GAME_BT_ERROR_NONE:
    default:
        return "NO ANSWER - KEEP IT CLOSE";
    }
}

static void device_list(const app_game_snapshot_t *s)
{
    game_view_text("NEARBY DEVICES", 72, MEDIUM_PITCH, COLOUR_WHITE);
    for (uint8_t i = 0; i < s->share.bt_count; ++i) {
        const app_game_rect_t r = app_game_device_rect(i);
        const bool lit = s->pressed_key == APP_GAME_FLASH_DEVICE_BASE + i;
        game_view_button(r.x, r.y, r.w, r.h, s->share.bt_names[i], lit ? COLOUR_ORANGE : COLOUR_KEY,
                         lit ? COLOUR_BLACK : COLOUR_WHITE, MEDIUM_PITCH);
    }
    const Color soft = game_view_scale(COLOUR_ORANGE, 0.9f);
    if (s->share.bt == APP_GAME_BT_SCANNING) {
        if ((s->tick / SEARCH_BLINK_TICKS) % 4 != 3) {
            game_view_text("SEARCHING...", LIST_STATUS_Y, SMALL_PITCH, soft);
        }
    } else if (s->share.bt_count == 0) {
        game_view_text("NOTHING FOUND", 200, MEDIUM_PITCH, COLOUR_WHITE);
        game_view_text("MAKE YOUR PHONE VISIBLE", 240, SMALL_PITCH, game_view_scale(COLOUR_WHITE, SOFT));
        game_view_text("IN ITS BLUETOOTH SETTINGS", 268, SMALL_PITCH, game_view_scale(COLOUR_WHITE, SOFT));
    } else {
        game_view_text("TAP ONE TO SEND", LIST_STATUS_Y, SMALL_PITCH, game_view_scale(COLOUR_WHITE, SOFT));
    }
    button(APP_GAME_BUTTON_BACK, "BACK", false, pressed(s, APP_GAME_BUTTON_BACK));
    button(APP_GAME_BUTTON_ACTION, "SCAN AGAIN", true, false);
}

static void pair_code(const app_game_snapshot_t *s)
{
    const Color soft = game_view_scale(COLOUR_WHITE, SOFT);
    char code[8];
    snprintf(code, sizeof(code), "%03u %03u", (unsigned)(s->share.pair_code / 1000U % 1000U),
             (unsigned)(s->share.pair_code % 1000U));
    game_view_text("PAIR WITH", 110, MEDIUM_PITCH, soft);
    game_view_text(device_name(s), 145, LARGE_PITCH, COLOUR_WHITE);
    game_view_text(code, 225, 7.0f, COLOUR_ORANGE);
    game_view_text("SAME CODE ON YOUR PHONE?", 300, SMALL_PITCH, soft);
    game_view_text("ACCEPT IT THERE", 328, SMALL_PITCH, soft);
}

void game_view_draw_bluetooth(const app_game_snapshot_t *s)
{
    const Color soft = game_view_scale(COLOUR_WHITE, SOFT);
    char line[APP_GAME_BT_NAME_MAX + 4];
    switch (s->share.bt) {
    case APP_GAME_BT_IDLE:
    case APP_GAME_BT_SCANNING:
    case APP_GAME_BT_LISTED:
        device_list(s);
        return;
    case APP_GAME_BT_PAIRING:
        pair_code(s);
        break;
    case APP_GAME_BT_CONNECTING:
        progress_ring(0.0f);
        game_view_text("CONNECTING", 215, LARGE_PITCH, COLOUR_WHITE);
        game_view_text(device_name(s), 255, MEDIUM_PITCH, soft);
        break;
    case APP_GAME_BT_SENDING:
        progress_ring(s->share.send_progress);
        game_view_text("SENDING", 200, LARGE_PITCH, COLOUR_WHITE);
        percent(s->share.send_progress, 240);
        game_view_text("ACCEPT ON YOUR PHONE", 378, SMALL_PITCH, soft);
        break;
    case APP_GAME_BT_SENT:
        progress_ring(1.0f);
        game_view_text("SENT", 220, 6.0f, COLOUR_WHITE);
        snprintf(line, sizeof(line), "TO %s", device_name(s));
        game_view_text(line, 270, LABEL_PITCH, soft);
        return;
    case APP_GAME_BT_FAILED:
        game_view_text("NOT SENT", 190, 5.0f, COLOUR_WHITE);
        game_view_text(error_text(s->share.bt_error), 245, SMALL_PITCH, soft);
        button(APP_GAME_BUTTON_BACK, "BACK", false, pressed(s, APP_GAME_BUTTON_BACK));
        button(APP_GAME_BUTTON_ACTION, s->bt_device >= 0 ? "TRY AGAIN" : "SCAN AGAIN", true, false);
        return;
    case APP_GAME_BT_UNAVAILABLE:
        game_view_text("NO BLUETOOTH", 200, LARGE_PITCH, COLOUR_WHITE);
        game_view_text("IT COULD NOT START", 245, SMALL_PITCH, soft);
        button(APP_GAME_BUTTON_BACK, "BACK", false, pressed(s, APP_GAME_BUTTON_BACK));
        return;
    }
    button(APP_GAME_BUTTON_CANCEL, "CANCEL", false, pressed(s, APP_GAME_BUTTON_CANCEL));
}
