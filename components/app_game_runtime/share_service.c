// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include <string.h>
#include "private/share_service.h"

static app_share_format_t media_format(app_game_share_format_t format)
{
    return format == APP_GAME_SHARE_PHOTO ? APP_SHARE_FORMAT_PNG : APP_SHARE_FORMAT_GIF;
}

bool share_service_init(share_service_t *service)
{
    memset(service, 0, sizeof(*service));
    service->pending_send = -1;
    service->port_ready = share_port_init();
    return service->port_ready;
}

static void forget_files(share_service_t *service)
{
    share_media_stop();
    service->making = false;
    for (int i = 0; i < APP_SHARE_FORMAT_COUNT; ++i) {
        share_blob_unref(service->files[i]);
        service->files[i] = NULL;
        service->failed[i] = false;
    }
    share_port_unpublish();
}

void share_service_deinit(share_service_t *service)
{
    if (!service->port_ready) {
        return;
    }
    forget_files(service);
    share_port_deinit();
    service->port_ready = false;
}

/* "NAME_SWARM_MOSAICO.gif" style, safe for every phone's file system. */
static void file_name(const char *name, app_share_format_t format, char *out, size_t capacity)
{
    char clean[APP_GAME_NAME_MAX + 1];
    size_t n = 0;
    for (const char *c = name; *c && n < APP_GAME_NAME_MAX; ++c) {
        clean[n++] = (*c >= 'A' && *c <= 'Z') ? *c : '_';
    }
    clean[n] = '\0';
    snprintf(out, capacity, "NAME_SWARM_%s.%s", clean, app_share_media_extension(format));
}

static void send_to(share_service_t *service, uint8_t row, const char *name)
{
    const app_share_format_t format = media_format(service->wanted);
    if (!service->files[format]) {
        /* Still being made: send once it is ready. */
        service->pending_send = (int8_t)row;
        service->status.bt = APP_GAME_BT_CONNECTING;
        return;
    }
    char path[48];
    file_name(name, format, path, sizeof(path));
    service->pending_send = -1;
    share_port_bt_send(row, service->files[format], path);
}

static void request_media(share_service_t *service, app_game_share_format_t wanted, const char *name)
{
    if (strcmp(name, service->media_name) != 0) {
        forget_files(service);
        snprintf(service->media_name, sizeof(service->media_name), "%s", name);
    }
    service->wanted = wanted;
    const app_share_format_t format = media_format(wanted);
    share_port_show(format);
    if (service->files[format]) {
        service->making = false;
        return;
    }
    service->failed[format] = false;
    service->making = share_media_start(format, name);
    service->failed[format] = !service->making;
}

static void handle(share_service_t *service, const app_game_command_t *c, const app_game_snapshot_t *s)
{
    switch (c->kind) {
    case APP_GAME_CMD_MEDIA:
        request_media(service, c->format, s->name);
        break;
    case APP_GAME_CMD_WIFI_START:
        share_port_wifi_start();
        break;
    case APP_GAME_CMD_SHARE_CLOSE:
        service->pending_send = -1;
        share_port_close();
        break;
    case APP_GAME_CMD_BT_SCAN:
        service->pending_send = -1;
        share_port_bt_scan();
        break;
    case APP_GAME_CMD_BT_SEND:
        send_to(service, c->device, s->name);
        break;
    case APP_GAME_CMD_BT_CANCEL:
        service->pending_send = -1;
        share_port_bt_cancel();
        break;
    }
}

static void poll_media(share_service_t *service, const char *name)
{
    char path[48];
    share_media_status_t media;
    share_blob_t *result = NULL;
    bool failed = false;
    share_media_poll(&media, &result, &failed);
    const app_share_format_t format = media_format(service->wanted);
    if (result) {
        const app_share_format_t made = share_blob_format(result);
        share_blob_unref(service->files[made]);
        service->files[made] = result;
        file_name(name, made, path, sizeof(path));
        share_port_publish(result, path);
    } else if (failed) {
        service->failed[media.format] = true;
    }
    service->making = media.busy;
    service->status.media_ready = service->files[format] != NULL;
    service->status.media_failed = service->failed[format];
    service->status.media_progress = service->status.media_ready ? 1.0f
                                     : (media.busy && media.format == format ? media.progress : 0.0f);
    if (service->pending_send >= 0) {
        if (service->files[format]) {
            send_to(service, (uint8_t)service->pending_send, name);
        } else if (service->failed[format]) {
            service->pending_send = -1;
            service->status.bt = APP_GAME_BT_FAILED;
            service->status.bt_error = APP_GAME_BT_ERROR_NO_FILE;
        }
    }
}

/* Device names arrive as UTF-8; the dot font has A-Z, digits and a little
 * punctuation. Lower case is raised, anything else becomes a space. */
static void clean_device_name(const char *raw, char *out)
{
    size_t n = 0;
    for (const unsigned char *c = (const unsigned char *)raw; *c && n < APP_GAME_BT_NAME_MAX; ++c) {
        if ((*c & 0xC0U) == 0x80U) {
            continue;   /* continuation byte of a character already replaced */
        }
        char ch = (char)*c;
        if (ch >= 'a' && ch <= 'z') {
            ch = (char)(ch - 'a' + 'A');
        }
        const bool shown = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.';
        out[n++] = shown ? ch : ' ';
    }
    while (n > 0 && out[n - 1] == ' ') {
        --n;
    }
    out[n] = '\0';
    if (n == 0) {
        snprintf(out, APP_GAME_BT_NAME_MAX + 1, "DEVICE");
    }
}

static void copy_port_status(share_service_t *service)
{
    share_port_status_t port;
    share_port_status(&port);
    app_game_share_status_t *s = &service->status;
    s->wifi = port.wifi;
    if (service->pending_send < 0) {
        s->bt = port.bt;
        s->bt_error = port.bt_error;
    }
    s->bt_count = port.bt_count > APP_GAME_BT_MAX_DEVICES ? APP_GAME_BT_MAX_DEVICES : port.bt_count;
    for (uint8_t i = 0; i < s->bt_count; ++i) {
        clean_device_name(port.bt_names[i], s->bt_names[i]);
    }
    s->pair_code = port.pair_code;
    s->send_progress = port.send_progress;
    if (port.wifi == APP_GAME_WIFI_READY && service->qr_size == 0) {
        service->qr_size = share_port_qr(service->qr, sizeof(service->qr));
    } else if (port.wifi != APP_GAME_WIFI_READY) {
        service->qr_size = 0;
    }
}

void share_service_update(share_service_t *service, app_game_handle_t game)
{
    if (!service->port_ready) {
        return;
    }
    const app_game_snapshot_t snapshot = app_game_read(game);
    app_game_command_t command;
    while (app_game_take_command(game, &command)) {
        handle(service, &command, &snapshot);
    }
    copy_port_status(service);
    poll_media(service, snapshot.name);
    app_game_set_share_status(game, &service->status);
}

game_view_share_t share_service_view(const share_service_t *service)
{
    return (game_view_share_t) {
        .qr_size = service->qr_size, .qr_modules = service->qr
    };
}
