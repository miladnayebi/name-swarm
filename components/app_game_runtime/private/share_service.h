// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Carries out the model's sharing requests: makes and caches the files for
 * the current name, drives the share port, and reports status back to the
 * model each tick. Owned by the runtime state; game loop only. */
#include <stdbool.h>
#include "../../app_game/include/app_game.h"
#include "../../app_share_port/include/share_port.h"
#include "game_view.h"

typedef struct {
    bool port_ready;
    app_game_share_status_t status;
    char media_name[APP_GAME_NAME_MAX + 1];         /* name the cache belongs to */
    share_blob_t *files[APP_SHARE_FORMAT_COUNT];
    app_game_share_format_t wanted;                 /* format on screen */
    bool making;                                    /* a job for `wanted` runs */
    bool failed[APP_SHARE_FORMAT_COUNT];
    int8_t pending_send;                            /* row waiting for its file, or -1 */
    uint8_t qr_size;
    uint8_t qr[SHARE_PORT_QR_MAX];
} share_service_t;

/** Start idle; returns false when the port cannot be prepared. */
bool share_service_init(share_service_t *service);
void share_service_deinit(share_service_t *service);
/** Handle the model's requests, poll the port and update the model's status. */
void share_service_update(share_service_t *service, app_game_handle_t game);
/** What the view needs from outside the model. */
game_view_share_t share_service_view(const share_service_t *service);
