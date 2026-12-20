// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Platform side of sharing. One process-wide instance (Wi-Fi, the web server
 * and Bluetooth are singletons), driven only from the game loop task.
 * Implementations: share_port_idf.c (+ share_wifi_idf.c, share_bt_idf.c) on
 * the board, share_port_host.c in the simulator (fake network and devices). */
#include <stdbool.h>
#include <stdint.h>
#include "../../app_game/include/app_game.h"
#include "share_blob.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SHARE_PORT_QR_MAX = 41 * 41,        /**< Modules of a version-6 code. */
    SHARE_PORT_NAME_MAX = 31,           /**< Raw device name bytes (UTF-8). */
};

typedef struct {
    app_game_wifi_t wifi;
    app_game_bt_stage_t bt;
    app_game_bt_error_t bt_error;
    uint8_t bt_count;
    char bt_names[APP_GAME_BT_MAX_DEVICES][SHARE_PORT_NAME_MAX + 1];
    uint32_t pair_code;
    float send_progress;
} share_port_status_t;

/** Prepare; cheap, starts no radio. Returns false when out of memory. */
bool share_port_init(void);
/** Stop everything and release all references. */
void share_port_deinit(void);
/** Join the Wi-Fi saved in Vibe Mode and start the web page (idempotent). */
void share_port_wifi_start(void);
/** Serve `blob` for its format as `file_name` (the port takes its own reference). */
void share_port_publish(share_blob_t *blob, const char *file_name);
/** Forget both served files (the name changed). */
void share_port_unpublish(void);
/** Which format the page shows first. */
void share_port_show(app_share_format_t format);
/** Copy the page's QR code; returns modules per side, 0 when not ready. */
uint8_t share_port_qr(uint8_t *modules, size_t capacity);
/** Bluetooth: list nearby phones and computers. */
void share_port_bt_scan(void);
/** Bluetooth: pair if needed and push `blob` named `file_name` to list row `index`. */
void share_port_bt_send(uint8_t index, share_blob_t *blob, const char *file_name);
/** Bluetooth: abort a pairing, connection or transfer. */
void share_port_bt_cancel(void);
/** Sharing screens closed: stop Bluetooth work (Wi-Fi stays for next time). */
void share_port_close(void);
/** Latest status; safe to call every tick. */
void share_port_status(share_port_status_t *status);

/* ---- Media runner: makes a share file off the game loop where possible. */

typedef struct {
    bool busy;
    float progress;
    app_share_format_t format;
} share_media_status_t;

/** Start making `format` for `name`, cancelling any job in progress. */
bool share_media_start(app_share_format_t format, const char *name);
/** Progress; on completion moves the file into *result (or sets *failed). */
void share_media_poll(share_media_status_t *status, share_blob_t **result, bool *failed);
/** Cancel and free everything. */
void share_media_stop(void);

#ifdef __cplusplus
}
#endif
