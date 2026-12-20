// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Board Wi-Fi station and the web page that serves the share files. */
#include <stddef.h>
#include <stdint.h>
#include "../include/share_port.h"

void share_wifi_start(void);
void share_wifi_stop(void);
/** Ask to disconnect / reconnect (the driver stays up); returns at once, a
 * radio task does the work. The web page and files stay. */
void share_wifi_suspend(void);
void share_wifi_resume(void);
/** Also starts the web server once an address is known (game loop only). */
app_game_wifi_t share_wifi_poll(void);
void share_wifi_publish(share_blob_t *blob, const char *file_name);
void share_wifi_unpublish(void);
void share_wifi_show(app_share_format_t format);
uint8_t share_wifi_qr(uint8_t *modules, size_t capacity);
