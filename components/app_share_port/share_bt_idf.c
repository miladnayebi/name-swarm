// SPDX-License-Identifier: Apache-2.0
/* Bluetooth Classic sharing: find phones and computers, pair when the phone
 * asks (numeric comparison shown on screen), and push the file with OBEX
 * Object Push over an RFCOMM link opened through SPP.
 *
 * Threads: one worker task ("share_bt") owns the Bluetooth stack and runs
 * every operation start to finish. Stack callbacks (BTC task) only copy
 * events into `events`, and received bytes into `rx`. The game loop posts
 * commands into the same queue and reads `status` under `lock`. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sdp_api.h"
#include "esp_spp_api.h"
#include "nvs_flash.h"
#include "private/obex.h"
#include "private/share_bt.h"

#define TAG "share_bt"
#define DEVICE_NAME "Name Swarm"

enum {
    WORKER_STACK = 4608,
    WORKER_PRIORITY = 4,
    WORKER_CORE = 0,            /* with the controller, away from the game loop */
    QUEUE_LENGTH = 24,
    RX_BUFFER = 512,
    INQUIRY_UNITS = 8,          /* x 1.28 s = 10.2 s of searching */
    SCAN_TIMEOUT_MS = 16000,
    STACK_EVENT_TIMEOUT_MS = 3000,
    SDP_TIMEOUT_MS = 15000,
    LINK_TIMEOUT_MS = 45000,    /* includes time to accept pairing on the phone */
    FIRST_REPLY_TIMEOUT_MS = 60000, /* the phone asks the user to accept the file */
    REPLY_TIMEOUT_MS = 15000,
    WRITE_TIMEOUT_MS = 10000,
    CLOSE_TIMEOUT_MS = 2000,
    OBEX_PACKET = 4096,         /* our largest packet; the phone may ask for less */
    WRITE_CHUNK = ESP_SPP_MAX_MTU,
    OPP_UUID = 0x1105,
    NAME_BYTES = SHARE_PORT_NAME_MAX + 1,
    FILE_NAME_BYTES = 48,
};

typedef enum {
    /* commands from the game loop */
    CMD_SCAN, CMD_SEND, CMD_CANCEL, CMD_OFF,
    /* stack events */
    EV_DEVICE, EV_SCAN_DONE, EV_CONFIRM, EV_AUTH, EV_SDP, EV_SPP_INIT, EV_SPP_OPEN,
    EV_SPP_CLOSE, EV_SPP_WRITE, EV_SPP_CONG, EV_SPP_DATA, EV_SDP_INIT,
} message_type_t;

typedef struct {
    message_type_t type;
    esp_bd_addr_t address;
    int32_t value;              /* status, channel, handle, code... */
    bool flag;                  /* congestion, success... */
    uint32_t cod;
    share_blob_t *blob;         /* CMD_SEND: one reference moves with the message */
    char text[FILE_NAME_BYTES]; /* device name or file name */
} message_t;

typedef struct {
    esp_bd_addr_t address;
    uint32_t cod;
    bool named;
} device_t;

static struct {
    SemaphoreHandle_t lock;
    QueueHandle_t events;
    StreamBufferHandle_t rx;
    TaskHandle_t task;
    share_port_status_t status;     /* Bluetooth fields only; under lock */
    bool radio_on;                  /* under lock */
    /* worker-owned */
    bool stack_on;
    bool broken;                    /* start failed; stays unavailable this boot */
    device_t devices[APP_GAME_BT_MAX_DEVICES];
    uint8_t device_count;
    bool has_next;
    message_t next;                 /* a command that interrupted an operation */
    uint32_t spp_handle;
    bool spp_open;
    bool congested;
    uint8_t *packet;                /* OBEX packet buffer (PSRAM) */
} s_bt;

/* ---- status (worker writes, game loop reads) */

static void set_stage(app_game_bt_stage_t stage, app_game_bt_error_t error)
{
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    s_bt.status.bt = stage;
    s_bt.status.bt_error = error;
    xSemaphoreGive(s_bt.lock);
}

static void set_progress(float progress)
{
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    s_bt.status.send_progress = progress;
    xSemaphoreGive(s_bt.lock);
}

static void set_radio(bool on)
{
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    s_bt.radio_on = on;
    xSemaphoreGive(s_bt.lock);
}

/* ---- stack callbacks: copy and queue, never block */

static void post(const message_t *m)
{
    if (s_bt.events && xQueueSend(s_bt.events, m, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event %d dropped", (int)m->type);
    }
}

static void copy_name(char *out, const uint8_t *name, size_t length)
{
    if (length >= NAME_BYTES) {
        length = NAME_BYTES - 1;
    }
    memcpy(out, name, length);
    out[length] = '\0';
}

static void on_device(const esp_bt_gap_cb_param_t *p)
{
    message_t m = {.type = EV_DEVICE};
    memcpy(m.address, p->disc_res.bda, sizeof(m.address));
    for (int i = 0; i < p->disc_res.num_prop; ++i) {
        const esp_bt_gap_dev_prop_t *prop = &p->disc_res.prop[i];
        if (prop->type == ESP_BT_GAP_DEV_PROP_COD) {
            m.cod = *(uint32_t *)prop->val;
        } else if (prop->type == ESP_BT_GAP_DEV_PROP_BDNAME && !m.text[0]) {
            copy_name(m.text, prop->val, (size_t)prop->len);
        } else if (prop->type == ESP_BT_GAP_DEV_PROP_EIR && !m.text[0]) {
            uint8_t length = 0;
            uint8_t *name = esp_bt_gap_resolve_eir_data(prop->val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &length);
            if (!name) {
                name = esp_bt_gap_resolve_eir_data(prop->val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &length);
            }
            if (name) {
                copy_name(m.text, name, length);
            }
        }
    }
    post(&m);
}

static void gap_callback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *p)
{
    message_t m = {0};
    switch (event) {
    case ESP_BT_GAP_DISC_RES_EVT:
        on_device(p);
        return;
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
        if (p->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
            m.type = EV_SCAN_DONE;
            post(&m);
        }
        return;
    case ESP_BT_GAP_CFM_REQ_EVT:
        m.type = EV_CONFIRM;
        m.value = (int32_t)p->cfm_req.num_val;
        m.flag = true;              /* needs our yes */
        memcpy(m.address, p->cfm_req.bda, sizeof(m.address));
        post(&m);
        return;
    case ESP_BT_GAP_KEY_NOTIF_EVT:
        m.type = EV_CONFIRM;        /* passkey shown here, typed on the phone */
        m.value = (int32_t)p->key_notif.passkey;
        memcpy(m.address, p->key_notif.bda, sizeof(m.address));
        post(&m);
        return;
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        m.type = EV_AUTH;
        m.flag = p->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS;
        post(&m);
        return;
    default:
        return;
    }
}

static void sdp_callback(esp_sdp_cb_event_t event, esp_sdp_cb_param_t *p)
{
    message_t m = {0};
    if (event == ESP_SDP_INIT_EVT) {
        m.type = EV_SDP_INIT;
        m.flag = p->init.status == ESP_SDP_SUCCESS;
        post(&m);
    } else if (event == ESP_SDP_SEARCH_COMP_EVT) {
        m.type = EV_SDP;
        m.value = -1;
        if (p->search.status == ESP_SDP_SUCCESS) {
            for (int i = 0; i < p->search.record_count; ++i) {
                const esp_bluetooth_sdp_hdr_overlay_t *h = &p->search.records[i].hdr;
                if (h->type == ESP_SDP_TYPE_OPP_SERVER && h->rfcomm_channel_number > 0) {
                    m.value = h->rfcomm_channel_number;
                    break;
                }
            }
        }
        post(&m);
    }
}

static void spp_callback(esp_spp_cb_event_t event, esp_spp_cb_param_t *p)
{
    message_t m = {0};
    switch (event) {
    case ESP_SPP_INIT_EVT:
        m.type = EV_SPP_INIT;
        m.flag = p->init.status == ESP_SPP_SUCCESS;
        break;
    case ESP_SPP_OPEN_EVT:
        m.type = EV_SPP_OPEN;
        m.flag = p->open.status == ESP_SPP_SUCCESS;
        m.value = (int32_t)p->open.handle;
        break;
    case ESP_SPP_CL_INIT_EVT:
        if (p->cl_init.status == ESP_SPP_SUCCESS) {
            return;                 /* connecting; OPEN follows */
        }
        m.type = EV_SPP_OPEN;
        m.flag = false;
        break;
    case ESP_SPP_CLOSE_EVT:
        m.type = EV_SPP_CLOSE;
        m.value = (int32_t)p->close.handle;
        break;
    case ESP_SPP_WRITE_EVT:
        m.type = EV_SPP_WRITE;
        m.flag = p->write.status == ESP_SPP_SUCCESS;
        m.value = p->write.cong;
        break;
    case ESP_SPP_CONG_EVT:
        m.type = EV_SPP_CONG;
        m.flag = p->cong.cong;
        break;
    case ESP_SPP_DATA_IND_EVT:
        if (xStreamBufferSend(s_bt.rx, p->data_ind.data, p->data_ind.len, 0) != p->data_ind.len) {
            ESP_LOGW(TAG, "reply bytes dropped");
        }
        m.type = EV_SPP_DATA;
        break;
    default:
        return;
    }
    post(&m);
}

/* ---- waiting inside an operation */

typedef enum {
    WAIT_OK,
    WAIT_TIMEOUT,
    WAIT_INTERRUPTED,           /* a new command arrived; it is in s_bt.next */
    WAIT_CLOSED,                /* the link dropped */
    WAIT_REFUSED,               /* pairing failed or was refused */
} wait_result_t;

static bool is_command(message_type_t type)
{
    return type <= CMD_OFF;
}

/* Handle events that may arrive at any point of a send. */
static void handle_background(const message_t *m)
{
    if (m->type == EV_CONFIRM) {
        xSemaphoreTake(s_bt.lock, portMAX_DELAY);
        s_bt.status.bt = APP_GAME_BT_PAIRING;
        s_bt.status.pair_code = (uint32_t)m->value;
        xSemaphoreGive(s_bt.lock);
        if (m->flag) {
            /* The screen shows the code; the person accepts on the phone. */
            esp_bt_gap_ssp_confirm_reply((uint8_t *)m->address, true);
        }
    } else if (m->type == EV_SPP_CONG) {
        s_bt.congested = m->flag;
    }
}

#define EVENT_BIT(type) (1UL << (type))

/* Wait for any event in `wanted` (EVENT_BIT mask). */
static wait_result_t wait_for_any(uint32_t wanted, uint32_t timeout_ms, message_t *out)
{
    const TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        const TickType_t now = xTaskGetTickCount();
        if ((int32_t)(end - now) <= 0) {
            return WAIT_TIMEOUT;
        }
        message_t m;
        if (xQueueReceive(s_bt.events, &m, end - now) != pdTRUE) {
            return WAIT_TIMEOUT;
        }
        if (is_command(m.type)) {
            share_blob_unref(s_bt.has_next ? s_bt.next.blob : NULL);
            s_bt.next = m;
            s_bt.has_next = true;
            return WAIT_INTERRUPTED;
        }
        if (wanted & EVENT_BIT(m.type)) {
            if (out) {
                *out = m;
            }
            return WAIT_OK;
        }
        if (m.type == EV_SPP_CLOSE && s_bt.spp_open) {
            s_bt.spp_open = false;
            return WAIT_CLOSED;
        }
        if (m.type == EV_AUTH && !m.flag) {
            return WAIT_REFUSED;
        }
        handle_background(&m);
    }
}

static wait_result_t wait_for(message_type_t want, uint32_t timeout_ms, message_t *out)
{
    return wait_for_any(EVENT_BIT(want), timeout_ms, out);
}

/* ---- stack on/off */

/* Bluetooth starts once per boot and is never shut down: in this ESP-IDF the
 * S31 controller crashes on a second esp_bt_controller_init() after deinit
 * (its task pools stay in a global list). "Off" only goes quiet: no
 * discovery, no link, not discoverable, and Wi-Fi may run beside it. */
static void go_quiet(void)
{
    if (s_bt.stack_on) {
        esp_bt_gap_cancel_discovery();
    }
    xQueueReset(s_bt.events);
    xStreamBufferReset(s_bt.rx);
    set_radio(false);
}

static esp_err_t stack_on(void)
{
    set_radio(true);
    if (s_bt.stack_on) {
        return ESP_OK;
    }
    if (s_bt.broken) {
        return ESP_FAIL;            /* a failed start is not retried this boot */
    }
    ESP_LOGI(TAG, "on; internal free %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    /* Bonds are kept in the default NVS partition (Wi-Fi may have opened it). */
    const esp_err_t nvs = nvs_flash_init();
    if (nvs != ESP_OK) {
        ESP_LOGW(TAG, "nvs: %s (pairings will not be remembered)", esp_err_to_name(nvs));
    }
    esp_err_t err = ESP_OK;
    esp_bt_controller_config_t controller = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    if (err == ESP_OK) {
        err = esp_bt_controller_init(&controller);
    }
    if (err == ESP_OK) {
        err = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
    }
    esp_bluedroid_config_t host = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    if (err == ESP_OK) {
        err = esp_bluedroid_init_with_cfg(&host);
    }
    if (err == ESP_OK) {
        err = esp_bluedroid_enable();
    }
    s_bt.stack_on = err == ESP_OK;
    if (err == ESP_OK) {
        err = esp_bt_gap_register_callback(gap_callback);
    }
    if (err == ESP_OK) {
        esp_bt_gap_set_device_name(DEVICE_NAME);
        esp_bt_io_cap_t io = ESP_BT_IO_CAP_IO;      /* display + yes/no: numeric comparison */
        esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &io, sizeof(io));
        esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        err = esp_spp_register_callback(spp_callback);
    }
    const esp_spp_cfg_t spp = {.mode = ESP_SPP_MODE_CB, .enable_l2cap_ertm = true};
    if (err == ESP_OK) {
        err = esp_spp_enhanced_init(&spp);
    }
    message_t m;
    if (err == ESP_OK && (wait_for(EV_SPP_INIT, STACK_EVENT_TIMEOUT_MS, &m) != WAIT_OK || !m.flag)) {
        err = ESP_FAIL;
    }
    if (err == ESP_OK) {
        err = esp_sdp_register_callback(sdp_callback);
    }
    if (err == ESP_OK) {
        err = esp_sdp_init();
    }
    if (err == ESP_OK && (wait_for(EV_SDP_INIT, STACK_EVENT_TIMEOUT_MS, &m) != WAIT_OK || !m.flag)) {
        err = ESP_FAIL;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start: %s; internal free %u", esp_err_to_name(err),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        /* Leave a half-started stack as it is (no deinit, see go_quiet). */
        s_bt.broken = true;
        set_radio(false);
        return err;
    }
    ESP_LOGI(TAG, "ready; internal free %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

/* ---- scan */

static bool wanted_device(uint32_t cod)
{
    const uint32_t major = esp_bt_gap_get_cod_major_dev(cod);
    return major == ESP_BT_COD_MAJOR_DEV_PHONE || major == ESP_BT_COD_MAJOR_DEV_COMPUTER;
}

static void add_device(const message_t *m)
{
    uint8_t i = 0;
    while (i < s_bt.device_count && memcmp(s_bt.devices[i].address, m->address, sizeof(m->address))) {
        ++i;
    }
    const bool known = i < s_bt.device_count;
    if (!known && (!wanted_device(m->cod) || s_bt.device_count == APP_GAME_BT_MAX_DEVICES)) {
        return;
    }
    if (known && (s_bt.devices[i].named || !m->text[0])) {
        return;                         /* nothing new */
    }
    device_t *d = &s_bt.devices[i];
    memcpy(d->address, m->address, sizeof(d->address));
    if (!known) {
        d->cod = m->cod;
        ++s_bt.device_count;
    }
    d->named = m->text[0] != '\0';
    const char *fallback = esp_bt_gap_get_cod_major_dev(d->cod) == ESP_BT_COD_MAJOR_DEV_PHONE ? "PHONE" : "COMPUTER";
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    snprintf(s_bt.status.bt_names[i], NAME_BYTES, "%.*s", NAME_BYTES - 1, d->named ? m->text : fallback);
    s_bt.status.bt_count = s_bt.device_count;
    xSemaphoreGive(s_bt.lock);
}

static void do_scan(void)
{
    s_bt.device_count = 0;
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    s_bt.status.bt_count = 0;
    xSemaphoreGive(s_bt.lock);
    if (stack_on() != ESP_OK) {
        set_stage(APP_GAME_BT_UNAVAILABLE, APP_GAME_BT_ERROR_NONE);
        return;
    }
    set_stage(APP_GAME_BT_SCANNING, APP_GAME_BT_ERROR_NONE);
    if (esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, INQUIRY_UNITS, 0) != ESP_OK) {
        set_stage(APP_GAME_BT_LISTED, APP_GAME_BT_ERROR_NONE);
        return;
    }
    const TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(SCAN_TIMEOUT_MS);
    for (;;) {
        message_t m;
        const int32_t left = (int32_t)(end - xTaskGetTickCount());
        const wait_result_t r = left > 0
                                ? wait_for_any(EVENT_BIT(EV_DEVICE) | EVENT_BIT(EV_SCAN_DONE),
                                               (uint32_t)pdTICKS_TO_MS(left), &m)
                                : WAIT_TIMEOUT;
        if (r == WAIT_OK && m.type == EV_DEVICE) {
            add_device(&m);
            continue;
        }
        if (r == WAIT_INTERRUPTED || r == WAIT_TIMEOUT) {
            esp_bt_gap_cancel_discovery();
        }
        break;
    }
    set_stage(APP_GAME_BT_LISTED, APP_GAME_BT_ERROR_NONE);
}

/* ---- send */

static app_game_bt_error_t error_for(wait_result_t r)
{
    return r == WAIT_REFUSED ? APP_GAME_BT_ERROR_DECLINED : APP_GAME_BT_ERROR_NO_ANSWER;
}

static app_game_bt_error_t error_for_code(uint8_t code)
{
    switch (code) {
    case OBEX_RESPONSE_UNAUTHORIZED:
    case OBEX_RESPONSE_FORBIDDEN:
    case OBEX_RESPONSE_NOT_ACCEPTABLE:
        return APP_GAME_BT_ERROR_DECLINED;
    case OBEX_RESPONSE_UNSUPPORTED_TYPE:
        return APP_GAME_BT_ERROR_NOT_SUPPORTED;
    default:
        return APP_GAME_BT_ERROR_NO_ANSWER;
    }
}

/* Write `size` bytes in link-sized pieces, waiting out congestion. */
static wait_result_t write_all(const uint8_t *data, size_t size)
{
    size_t at = 0;
    while (at < size) {
        while (s_bt.congested) {
            message_t m;
            const wait_result_t r = wait_for(EV_SPP_CONG, WRITE_TIMEOUT_MS, &m);
            if (r != WAIT_OK) {
                return r;
            }
            s_bt.congested = m.flag;
        }
        const size_t chunk = size - at < WRITE_CHUNK ? size - at : WRITE_CHUNK;
        if (esp_spp_write(s_bt.spp_handle, (int)chunk, (uint8_t *)data + at) != ESP_OK) {
            return WAIT_CLOSED;
        }
        message_t m;
        const wait_result_t r = wait_for(EV_SPP_WRITE, WRITE_TIMEOUT_MS, &m);
        if (r != WAIT_OK) {
            return r;
        }
        if (!m.flag) {
            return WAIT_CLOSED;
        }
        s_bt.congested = m.value != 0;
        at += chunk;
    }
    return WAIT_OK;
}

static wait_result_t read_reply(uint32_t timeout_ms, bool connect_reply, obex_response_t *reply)
{
    obex_reader_t reader = {0};
    const TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        uint8_t bytes[64];
        size_t n;
        while ((n = xStreamBufferReceive(s_bt.rx, bytes, sizeof(bytes), 0)) > 0) {
            bool done = false;
            obex_reader_feed(&reader, bytes, n, &done);
            if (done) {
                obex_reader_parse(&reader, connect_reply, reply);
                return WAIT_OK;
            }
        }
        const int32_t left = (int32_t)(end - xTaskGetTickCount());
        if (left <= 0) {
            return WAIT_TIMEOUT;
        }
        const wait_result_t r = wait_for(EV_SPP_DATA, (uint32_t)pdTICKS_TO_MS(left), NULL);
        if (r != WAIT_OK) {
            return r;
        }
    }
}

static void close_link(void)
{
    if (s_bt.spp_open) {
        esp_spp_disconnect(s_bt.spp_handle);
        wait_for(EV_SPP_CLOSE, CLOSE_TIMEOUT_MS, NULL);
        s_bt.spp_open = false;
    }
    xStreamBufferReset(s_bt.rx);
    s_bt.congested = false;
}

/* Returns NONE on success. */
static app_game_bt_error_t push_file(share_blob_t *blob, const char *file_name)
{
    obex_response_t connection;
    size_t n = obex_connect_request(s_bt.packet, OBEX_PACKET, OBEX_PACKET);
    wait_result_t r = write_all(s_bt.packet, n);
    if (r == WAIT_OK) {
        r = read_reply(REPLY_TIMEOUT_MS, true, &connection);
    }
    if (r != WAIT_OK) {
        return error_for(r);
    }
    if (connection.code != OBEX_RESPONSE_SUCCESS) {
        return error_for_code(connection.code);
    }
    uint16_t packet_max = connection.max_packet < OBEX_PACKET ? connection.max_packet : OBEX_PACKET;
    obex_put_t put;
    obex_put_begin(&put, share_blob_data(blob), share_blob_size(blob), file_name,
                   app_share_media_mime(share_blob_format(blob)), packet_max, &connection);
    set_stage(APP_GAME_BT_SENDING, APP_GAME_BT_ERROR_NONE);
    set_progress(0.0f);
    bool first = true, final = false;
    while (!final) {
        n = obex_put_next(&put, s_bt.packet, OBEX_PACKET, &final);
        if (n == 0) {
            return APP_GAME_BT_ERROR_NO_FILE;
        }
        obex_response_t reply;
        r = write_all(s_bt.packet, n);
        if (r == WAIT_OK) {
            r = read_reply(first ? FIRST_REPLY_TIMEOUT_MS : REPLY_TIMEOUT_MS, false, &reply);
        }
        if (r != WAIT_OK) {
            return error_for(r);
        }
        const uint8_t expected = final ? OBEX_RESPONSE_SUCCESS : OBEX_RESPONSE_CONTINUE;
        if (reply.code != expected) {
            return error_for_code(reply.code);
        }
        first = false;
        set_progress((float)put.sent / (float)(put.size ? put.size : 1));
    }
    n = obex_disconnect_request(s_bt.packet, OBEX_PACKET, &connection);
    if (write_all(s_bt.packet, n) == WAIT_OK) {
        obex_response_t bye;
        read_reply(CLOSE_TIMEOUT_MS, false, &bye);   /* best effort */
    }
    return APP_GAME_BT_ERROR_NONE;
}

static void do_send(uint8_t index, share_blob_t *blob, const char *file_name)
{
    if (!blob) {
        set_stage(APP_GAME_BT_FAILED, APP_GAME_BT_ERROR_NO_FILE);
        return;
    }
    if (index >= s_bt.device_count || !s_bt.stack_on) {
        set_stage(APP_GAME_BT_FAILED, APP_GAME_BT_ERROR_NO_ANSWER);
        return;
    }
    if (!s_bt.packet && !(s_bt.packet = heap_caps_malloc(OBEX_PACKET, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) {
        set_stage(APP_GAME_BT_FAILED, APP_GAME_BT_ERROR_NO_FILE);
        return;
    }
    device_t *d = &s_bt.devices[index];
    set_stage(APP_GAME_BT_CONNECTING, APP_GAME_BT_ERROR_NONE);
    esp_bt_gap_cancel_discovery();

    /* Find the phone's Object Push channel. */
    esp_bt_uuid_t uuid = {.len = ESP_UUID_LEN_16, .uuid.uuid16 = OPP_UUID};
    message_t m;
    wait_result_t r = esp_sdp_search_record(d->address, uuid) == ESP_OK
                      ? wait_for(EV_SDP, SDP_TIMEOUT_MS, &m) : WAIT_CLOSED;
    if (r == WAIT_INTERRUPTED) {
        return;
    }
    if (r != WAIT_OK) {
        set_stage(APP_GAME_BT_FAILED, error_for(r));
        return;
    }
    if (m.value <= 0) {
        set_stage(APP_GAME_BT_FAILED, APP_GAME_BT_ERROR_NOT_SUPPORTED);
        return;
    }
    ESP_LOGI(TAG, "object push on channel %ld", (long)m.value);

    /* Open the link; the phone may ask to pair first. */
    r = esp_spp_connect(ESP_SPP_SEC_NONE, ESP_SPP_ROLE_MASTER, (uint8_t)m.value, d->address) == ESP_OK
        ? wait_for(EV_SPP_OPEN, LINK_TIMEOUT_MS, &m) : WAIT_CLOSED;
    if (r == WAIT_OK && !m.flag) {
        r = WAIT_CLOSED;
    }
    if (r == WAIT_INTERRUPTED) {
        return;
    }
    if (r != WAIT_OK) {
        set_stage(APP_GAME_BT_FAILED, error_for(r));
        return;
    }
    s_bt.spp_handle = (uint32_t)m.value;
    s_bt.spp_open = true;
    s_bt.congested = false;
    xStreamBufferReset(s_bt.rx);
    set_stage(APP_GAME_BT_CONNECTING, APP_GAME_BT_ERROR_NONE);

    const app_game_bt_error_t error = push_file(blob, file_name);
    if (s_bt.has_next) {
        close_link();               /* cancelled mid-way */
        return;
    }
    close_link();
    if (error == APP_GAME_BT_ERROR_NONE) {
        set_progress(1.0f);
        set_stage(APP_GAME_BT_SENT, APP_GAME_BT_ERROR_NONE);
        ESP_LOGI(TAG, "sent %s (%u bytes)", file_name, (unsigned)share_blob_size(blob));
    } else {
        set_stage(APP_GAME_BT_FAILED, error);
        ESP_LOGW(TAG, "send failed: %d", (int)error);
    }
}

/* ---- worker */

static void run_command(message_t *m)
{
    switch (m->type) {
    case CMD_SCAN:
        do_scan();
        break;
    case CMD_SEND:
        do_send((uint8_t)m->value, m->blob, m->text);
        break;
    case CMD_CANCEL:
    case CMD_OFF:
        close_link();
        go_quiet();
        set_stage(APP_GAME_BT_IDLE, APP_GAME_BT_ERROR_NONE);
        break;
    default:
        break;
    }
    share_blob_unref(m->blob);
    m->blob = NULL;
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        message_t m;
        if (s_bt.has_next) {
            m = s_bt.next;
            s_bt.has_next = false;
        } else if (xQueueReceive(s_bt.events, &m, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (is_command(m.type)) {
            run_command(&m);
        }
        /* Stray stack events between operations are dropped. */
    }
}

static bool ensure_worker(void)
{
    if (s_bt.task) {
        return true;
    }
    if (!s_bt.lock) {
        s_bt.lock = xSemaphoreCreateMutex();
    }
    if (!s_bt.events) {
        s_bt.events = xQueueCreate(QUEUE_LENGTH, sizeof(message_t));
    }
    if (!s_bt.rx) {
        s_bt.rx = xStreamBufferCreate(RX_BUFFER, 1);
    }
    if (!s_bt.lock || !s_bt.events || !s_bt.rx
            || xTaskCreatePinnedToCore(worker, "share_bt", WORKER_STACK, NULL, WORKER_PRIORITY,
                                       &s_bt.task, WORKER_CORE) != pdPASS) {
        s_bt.task = NULL;
        ESP_LOGE(TAG, "no memory for the Bluetooth worker");
        return false;
    }
    return true;
}

/* ---- game loop API */

static void command(message_type_t type, uint8_t index, share_blob_t *blob, const char *file_name)
{
    if (!ensure_worker()) {
        share_blob_unref(blob);
        return;
    }
    message_t m = {.type = type, .value = index, .blob = blob};
    if (file_name) {
        snprintf(m.text, sizeof(m.text), "%s", file_name);
    }
    if (xQueueSend(s_bt.events, &m, pdMS_TO_TICKS(50)) != pdTRUE) {
        share_blob_unref(blob);
        ESP_LOGW(TAG, "command %d dropped", (int)type);
    }
}

void share_bt_scan(void)
{
    if (s_bt.lock || ensure_worker()) {
        xSemaphoreTake(s_bt.lock, portMAX_DELAY);
        s_bt.status.bt = APP_GAME_BT_SCANNING;
        s_bt.status.bt_count = 0;
        xSemaphoreGive(s_bt.lock);
    }
    command(CMD_SCAN, 0, NULL, NULL);
}

void share_bt_send(uint8_t index, share_blob_t *blob, const char *file_name)
{
    if (s_bt.lock) {
        set_stage(APP_GAME_BT_CONNECTING, APP_GAME_BT_ERROR_NONE);
    }
    command(CMD_SEND, index, share_blob_ref(blob), file_name);
}

void share_bt_cancel(void)
{
    if (s_bt.task) {
        command(CMD_CANCEL, 0, NULL, NULL);
    }
}

void share_bt_close(void)
{
    if (s_bt.task) {
        command(CMD_OFF, 0, NULL, NULL);
    }
}

void share_bt_stop(void)
{
    share_bt_close();
}

bool share_bt_radio_on(void)
{
    if (!s_bt.lock) {
        return false;
    }
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    const bool on = s_bt.radio_on;
    xSemaphoreGive(s_bt.lock);
    return on;
}

void share_bt_status(share_port_status_t *status)
{
    if (!s_bt.lock) {
        status->bt = APP_GAME_BT_IDLE;
        return;
    }
    xSemaphoreTake(s_bt.lock, portMAX_DELAY);
    status->bt = s_bt.status.bt;
    status->bt_error = s_bt.status.bt_error;
    status->bt_count = s_bt.status.bt_count;
    memcpy(status->bt_names, s_bt.status.bt_names, sizeof(status->bt_names));
    status->pair_code = s_bt.status.pair_code;
    status->send_progress = s_bt.status.send_progress;
    xSemaphoreGive(s_bt.lock);
}
