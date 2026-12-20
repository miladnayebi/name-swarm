// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Board Bluetooth Classic: discovery, pairing and Object Push. */
#include <stdbool.h>
#include "../include/share_port.h"

void share_bt_scan(void);
void share_bt_send(uint8_t index, share_blob_t *blob, const char *file_name);
void share_bt_cancel(void);
void share_bt_close(void);
void share_bt_stop(void);
/** True while Bluetooth is scanning, connecting or sending (Wi-Fi stays off). */
bool share_bt_radio_on(void);
/** Fill the Bluetooth fields of `status`. */
void share_bt_status(share_port_status_t *status);
