// SPDX-License-Identifier: Apache-2.0
/* Board port: forwards to the Wi-Fi/web and Bluetooth parts. Wi-Fi is disconnected
 * while the Bluetooth screen is open and comes back once Bluetooth has gone
 * quiet (the Bluetooth stack itself stays initialized, see share_bt_idf.c).
 * Game loop only. */
#include <string.h>
#include "include/share_port.h"
#include "private/share_bt.h"
#include "private/share_wifi.h"

static bool s_resume_wifi;      /* reconnect Wi-Fi once Bluetooth is quiet */

bool share_port_init(void)
{
    return true;
}

void share_port_deinit(void)
{
    share_media_stop();
    share_bt_stop();
    share_wifi_stop();
}

void share_port_wifi_start(void)
{
    if (share_bt_radio_on()) {
        s_resume_wifi = true;
    } else {
        share_wifi_resume();    /* starts it the first time */
    }
}

void share_port_publish(share_blob_t *blob, const char *file_name)
{
    share_wifi_publish(blob, file_name);
}

void share_port_unpublish(void)
{
    share_wifi_unpublish();
}

void share_port_show(app_share_format_t format)
{
    share_wifi_show(format);
}

uint8_t share_port_qr(uint8_t *modules, size_t capacity)
{
    return share_wifi_qr(modules, capacity);
}

void share_port_bt_scan(void)
{
    s_resume_wifi = false;
    share_wifi_suspend();
    share_bt_scan();
}

void share_port_bt_send(uint8_t index, share_blob_t *blob, const char *file_name)
{
    share_bt_send(index, blob, file_name);
}

void share_port_bt_cancel(void)
{
    share_bt_cancel();
    s_resume_wifi = true;       /* back on the share screen */
}

void share_port_close(void)
{
    share_bt_close();
    /* Off the share screen nothing is served: Wi-Fi disconnects (the files stay
     * cached) and the next share screen brings it back. */
    s_resume_wifi = false;
    share_wifi_suspend();
}

void share_port_status(share_port_status_t *status)
{
    memset(status, 0, sizeof(*status));
    if (s_resume_wifi && !share_bt_radio_on()) {
        s_resume_wifi = false;
        share_wifi_resume();
    }
    status->wifi = share_wifi_poll();
    share_bt_status(status);
}
