// SPDX-License-Identifier: Apache-2.0
/* Simulator port: no radios. Wi-Fi "joins" after a moment and shows a sample
 * QR pattern; Bluetooth lists three fake devices that cover the outcomes:
 * row 0 pairs and receives, row 1 declines, row 2 cannot receive files.
 * Times are counted in status polls (one per 30 Hz tick). */
#include <string.h>
#include "include/share_port.h"

enum {
    WIFI_JOIN_TICKS = 20,
    SCAN_FOUND_TICKS = 20,      /* one device per 2/3 s */
    SCAN_TICKS = 75,
    PAIR_TICKS = 60,
    CONNECT_TICKS = 15,
    SEND_TICKS = 60,
    FAKE_DEVICES = 3,
    FAKE_QR_SIZE = 25,
    FAKE_PAIR_CODE = 482913,
};

static const char *const s_fake_names[FAKE_DEVICES] = {"Pixel 8", "Galaxy S24", "laptop-ü"};

static struct {
    share_port_status_t status;
    uint32_t stage_ticks;
    bool wifi_started;
    uint32_t wifi_ticks;
    uint8_t target;
    share_blob_t *served[APP_SHARE_FORMAT_COUNT];
    share_blob_t *sending;
} s_port;

static void set_bt(app_game_bt_stage_t stage, app_game_bt_error_t error)
{
    s_port.status.bt = stage;
    s_port.status.bt_error = error;
    s_port.stage_ticks = 0;
}

static void drop_sending(void)
{
    share_blob_unref(s_port.sending);
    s_port.sending = NULL;
}

bool share_port_init(void)
{
    memset(&s_port, 0, sizeof(s_port));
    return true;
}

void share_port_unpublish(void)
{
    for (int i = 0; i < APP_SHARE_FORMAT_COUNT; ++i) {
        share_blob_unref(s_port.served[i]);
        s_port.served[i] = NULL;
    }
}

void share_port_deinit(void)
{
    share_port_unpublish();
    drop_sending();
}

void share_port_wifi_start(void)
{
    if (!s_port.wifi_started) {
        s_port.wifi_started = true;
        s_port.status.wifi = APP_GAME_WIFI_CONNECTING;
    }
}

void share_port_publish(share_blob_t *blob, const char *file_name)
{
    (void)file_name;
    const app_share_format_t format = share_blob_format(blob);
    share_blob_unref(s_port.served[format]);
    s_port.served[format] = share_blob_ref(blob);
}

void share_port_show(app_share_format_t format)
{
    (void)format;
}

/* Finder squares: rings at Chebyshev distance 3 and the 3x3 centre are dark,
 * with a light separator row/column around each square. */
static int finder_module(int x, int y, int n)
{
    const int left = x < 8, top = y < 8, right = x >= n - 8, bottom = y >= n - 8;
    if (!((left && top) || (right && top) || (left && bottom))) {
        return -1;
    }
    const int fx = left ? x : x - (n - 7), fy = top ? y : y - (n - 7);
    if (fx < 0 || fy < 0 || fx > 6 || fy > 6) {
        return 0;
    }
    const int dx = fx > 3 ? fx - 3 : 3 - fx, dy = fy > 3 ? fy - 3 : 3 - fy;
    const int d = dx > dy ? dx : dy;
    return d == 3 || d <= 1;
}

uint8_t share_port_qr(uint8_t *modules, size_t capacity)
{
    const int n = FAKE_QR_SIZE;
    if (s_port.status.wifi != APP_GAME_WIFI_READY || capacity < (size_t)(n * n)) {
        return 0;
    }
    uint32_t r = 0x1234567U;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            r ^= r << 13;
            r ^= r >> 17;
            r ^= r << 5;
            const int f = finder_module(x, y, n);
            modules[y * n + x] = (uint8_t)(f < 0 ? (int)(r & 1U) : f);
        }
    }
    return (uint8_t)n;
}

void share_port_bt_scan(void)
{
    drop_sending();
    s_port.status.bt_count = 0;
    set_bt(APP_GAME_BT_SCANNING, APP_GAME_BT_ERROR_NONE);
}

void share_port_bt_send(uint8_t index, share_blob_t *blob, const char *file_name)
{
    (void)file_name;
    drop_sending();
    if (index >= s_port.status.bt_count || !blob) {
        set_bt(APP_GAME_BT_FAILED, blob ? APP_GAME_BT_ERROR_NO_ANSWER : APP_GAME_BT_ERROR_NO_FILE);
        return;
    }
    s_port.target = index;
    s_port.sending = share_blob_ref(blob);
    s_port.status.send_progress = 0.0f;
    if (index == 0) {
        s_port.status.pair_code = FAKE_PAIR_CODE;
        set_bt(APP_GAME_BT_PAIRING, APP_GAME_BT_ERROR_NONE);
    } else {
        set_bt(APP_GAME_BT_CONNECTING, APP_GAME_BT_ERROR_NONE);
    }
}

void share_port_bt_cancel(void)
{
    drop_sending();
    set_bt(APP_GAME_BT_LISTED, APP_GAME_BT_ERROR_NONE);
}

void share_port_close(void)
{
    drop_sending();
    s_port.status.bt_count = 0;
    set_bt(APP_GAME_BT_IDLE, APP_GAME_BT_ERROR_NONE);
}

static void advance_bt(void)
{
    share_port_status_t *s = &s_port.status;
    const uint32_t t = ++s_port.stage_ticks;
    switch (s->bt) {
    case APP_GAME_BT_SCANNING:
        if (t % SCAN_FOUND_TICKS == 0 && s->bt_count < FAKE_DEVICES) {
            strcpy(s->bt_names[s->bt_count], s_fake_names[s->bt_count]);
            ++s->bt_count;
        }
        if (t >= SCAN_TICKS) {
            set_bt(APP_GAME_BT_LISTED, APP_GAME_BT_ERROR_NONE);
        }
        break;
    case APP_GAME_BT_PAIRING:
        if (t >= PAIR_TICKS) {
            set_bt(APP_GAME_BT_CONNECTING, APP_GAME_BT_ERROR_NONE);
        }
        break;
    case APP_GAME_BT_CONNECTING:
        if (t >= CONNECT_TICKS) {
            if (s_port.target == 2) {
                drop_sending();
                set_bt(APP_GAME_BT_FAILED, APP_GAME_BT_ERROR_NOT_SUPPORTED);
            } else {
                set_bt(APP_GAME_BT_SENDING, APP_GAME_BT_ERROR_NONE);
            }
        }
        break;
    case APP_GAME_BT_SENDING:
        s->send_progress = (float)t / SEND_TICKS;
        if (s_port.target == 1 && t >= SEND_TICKS / 3) {
            drop_sending();
            set_bt(APP_GAME_BT_FAILED, APP_GAME_BT_ERROR_DECLINED);
        } else if (t >= SEND_TICKS) {
            drop_sending();
            s->send_progress = 1.0f;
            set_bt(APP_GAME_BT_SENT, APP_GAME_BT_ERROR_NONE);
        }
        break;
    default:
        break;
    }
}

void share_port_status(share_port_status_t *status)
{
    if (s_port.status.wifi == APP_GAME_WIFI_CONNECTING && ++s_port.wifi_ticks >= WIFI_JOIN_TICKS) {
        s_port.status.wifi = APP_GAME_WIFI_READY;
    }
    advance_bt();
    *status = s_port.status;
}

/* ---- Media runner: one job step per poll on the game loop. */

static struct {
    app_share_media_job_t job;
    app_share_format_t format;
} s_media;

bool share_media_start(app_share_format_t format, const char *name)
{
    share_media_stop();
    s_media.format = format;
    return app_share_media_job_create(format, name, &s_media.job) == APP_SHARE_MEDIA_OK;
}

void share_media_poll(share_media_status_t *status, share_blob_t **result, bool *failed)
{
    *result = NULL;
    *failed = false;
    *status = (share_media_status_t) {
        .busy = s_media.job != NULL, .format = s_media.format
    };
    if (!s_media.job) {
        return;
    }
    if (!app_share_media_job_step(s_media.job, &status->progress)) {
        return;
    }
    uint8_t *data = NULL;
    size_t size = 0;
    if (app_share_media_job_take(s_media.job, &data, &size) == APP_SHARE_MEDIA_OK) {
        *result = share_blob_wrap(data, size, s_media.format);
    }
    *failed = *result == NULL;
    status->busy = false;
    app_share_media_job_destroy(&s_media.job);
}

void share_media_stop(void)
{
    app_share_media_job_destroy(&s_media.job);
}
