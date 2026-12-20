// SPDX-License-Identifier: Apache-2.0
/* Wi-Fi station from the Vibe Mode shared settings, a small web page that
 * shows and saves the share files, and the QR code that opens it.
 *
 * Threads: the game loop calls every public function; Wi-Fi/IP events arrive
 * on the default event task and the web handlers on the httpd task. They
 * share `s_wifi` under `lock`; file buffers are reference counted so a
 * download in progress keeps its file even if it is replaced.
 *
 * The driver starts once, on a small radio task, and stays up until the app
 * exits. "Off" (share screen closed, Bluetooth screen open) only disconnects,
 * which also makes the page unreachable. Stopping the driver each time was
 * measured on the board: esp_wifi_stop/deinit blocked for over a second and
 * stalled the display, more so while still connecting. The game loop only
 * sets `want_on`; the radio task makes it so. */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "mosaico_shared.h"
#include "nvs_flash.h"
#include "qrcode.h"
#include "private/share_wifi.h"

#define TAG "share_wifi"

enum {
    SSID_MAX = 32,
    PASSWORD_MAX = 64,
    FAILS_BEFORE_REPORT = 4,    /* disconnects without an address before "not found" */
    RETRY_DELAY_MS = 5000,
    QR_MAX_VERSION = 6,         /* 41x41 = SHARE_PORT_QR_MAX */
    PAGE_MAX = 1536,
    FILE_NAME_MAX = 48,
    SERVER_STACK = 4608,
    SERVER_SOCKETS = 4,
    RADIO_STACK = 4096,         /* internal: driver start reads NVS calibration */
    RADIO_PRIORITY = 3,
    RADIO_CORE = 0,             /* with the Wi-Fi task, away from the game loop */
    RADIO_STOP_WAIT_MS = 10000,
};

static struct {
    SemaphoreHandle_t lock;
    bool started;               /* game loop: sharing has asked for Wi-Fi */
    bool suspended;             /* game loop: wanted disconnected (Bluetooth, share closed) */
    atomic_bool not_set;        /* radio task: no Wi-Fi saved in Vibe Mode */
    atomic_bool want_on;        /* game loop -> radio task */
    atomic_bool quit;           /* game loop -> radio task: exit */
    bool radio_live;            /* radio task only: connected or connecting */
    bool driver_on;             /* radio task only: esp_wifi started */
    TaskHandle_t radio_task;
    SemaphoreHandle_t radio_done; /* given by the radio task as it exits */
    bool setup_done;            /* netif, event handlers and timer exist */
    bool have_ip;
    uint8_t fails;              /* consecutive disconnects without an address */
    char ip[16];
    esp_netif_t *netif;
    esp_event_handler_instance_t wifi_handler, ip_handler;
    esp_timer_handle_t retry;
    httpd_handle_t server;
    share_blob_t *files[APP_SHARE_FORMAT_COUNT];
    char file_names[APP_SHARE_FORMAT_COUNT][FILE_NAME_MAX];
    app_share_format_t shown;
    uint32_t version;           /* bumped per published file: defeats browser caches */
    uint8_t qr_size;
    uint8_t qr[SHARE_PORT_QR_MAX];
} s_wifi;

/* ---- Station */

static void connect_now(void *arg)
{
    (void)arg;
    if (s_wifi.suspended || atomic_load(&s_wifi.not_set)) {
        return;
    }
    const esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        connect_now(NULL);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
        s_wifi.have_ip = false;
        if (s_wifi.fails < UINT8_MAX) {
            ++s_wifi.fails;
        }
        xSemaphoreGive(s_wifi.lock);
        if (s_wifi.retry && !s_wifi.suspended && !esp_timer_is_active(s_wifi.retry)) {
            esp_timer_start_once(s_wifi.retry, (uint64_t)RETRY_DELAY_MS * 1000U);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *got = data;
        xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
        snprintf(s_wifi.ip, sizeof(s_wifi.ip), IPSTR, IP2STR(&got->ip_info.ip));
        s_wifi.have_ip = true;
        s_wifi.fails = 0;
        s_wifi.qr_size = 0;     /* address may have changed */
        xSemaphoreGive(s_wifi.lock);
        ESP_LOGI(TAG, "address %s; internal free %u", s_wifi.ip,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
}

static esp_err_t ignore_invalid_state(esp_err_t err)
{
    /* Another component may already own the default netif stack or event loop. */
    return err == ESP_ERR_INVALID_STATE ? ESP_OK : err;
}

static bool load_credentials(wifi_config_t *config)
{
    char ssid[SSID_MAX + 1] = {0}, password[PASSWORD_MAX + 1] = {0};
    bool ok = mosaico_shared_get("wifi_ssid", ssid, sizeof(ssid)) == ESP_OK && ssid[0];
    if (ok && mosaico_shared_get("wifi_password", password, sizeof(password)) != ESP_OK) {
        password[0] = '\0';     /* open network */
    }
    if (ok) {
        memcpy(config->sta.ssid, ssid, strnlen(ssid, sizeof(config->sta.ssid)));
        memcpy(config->sta.password, password, strnlen(password, sizeof(config->sta.password)));
        config->sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        config->sta.pmf_cfg.capable = true;
    }
    memset(password, 0, sizeof(password));
    return ok;
}

/* Once per boot: NVS, the network stack, the station interface, handlers. */
static esp_err_t setup_once(void)
{
    if (s_wifi.setup_done) {
        return ESP_OK;
    }
    /* Wi-Fi keeps PHY calibration in the default NVS partition; without it
     * it calibrates from scratch, so a failure here is not fatal. */
    const esp_err_t nvs = nvs_flash_init();
    if (nvs != ESP_OK) {
        ESP_LOGW(TAG, "nvs: %s (full calibration each start)", esp_err_to_name(nvs));
    }
    esp_err_t err = ignore_invalid_state(esp_netif_init());
    if (err == ESP_OK) {
        err = ignore_invalid_state(esp_event_loop_create_default());
    }
    if (err == ESP_OK && !s_wifi.netif) {
        s_wifi.netif = esp_netif_create_default_wifi_sta();
        err = s_wifi.netif ? ESP_OK : ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t retry = {.callback = connect_now, .name = "share_wifi"};
    if (err == ESP_OK && !s_wifi.retry) {
        err = esp_timer_create(&retry, &s_wifi.retry);
    }
    if (err == ESP_OK && !s_wifi.wifi_handler) {
        err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL,
                                                  &s_wifi.wifi_handler);
    }
    if (err == ESP_OK && !s_wifi.ip_handler) {
        err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL,
                                                  &s_wifi.ip_handler);
    }
    s_wifi.setup_done = err == ESP_OK;
    return err;
}

/* Radio on: allocates the driver; undone by radio_off(). */
static esp_err_t radio_on(void)
{
    wifi_config_t config = {0};
    if (!load_credentials(&config)) {
        ESP_LOGI(TAG, "no Wi-Fi saved in Vibe Mode");
        atomic_store(&s_wifi.not_set, true);
        return ESP_OK;
    }
    esp_err_t err = setup_once();
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (err == ESP_OK) {
        err = esp_wifi_init(&init);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_config(WIFI_IF_STA, &config);
    }
    if (err == ESP_OK) {
        err = esp_wifi_start();
    }
    memset(&config, 0, sizeof(config));
    return err;
}

static void forget_address(void)
{
    xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
    s_wifi.have_ip = false;
    s_wifi.fails = 0;
    s_wifi.qr_size = 0;
    xSemaphoreGive(s_wifi.lock);
}

static void radio_off(void)
{
    if (s_wifi.retry) {
        esp_timer_stop(s_wifi.retry);
    }
    esp_wifi_stop();
    esp_wifi_deinit();
    forget_address();
}

static void report_start_error(esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start: %s", esp_err_to_name(err));
        xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
        s_wifi.fails = UINT8_MAX;   /* reported as "not found" */
        xSemaphoreGive(s_wifi.lock);
    }
}

static void radio_worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bool want;
        while ((want = atomic_load(&s_wifi.want_on)) != s_wifi.radio_live) {
            if (want && !s_wifi.driver_on) {
                report_start_error(radio_on());
                s_wifi.driver_on = true;    /* radio_off() undoes a partial start */
            } else if (want) {
                forget_address();           /* fresh failure count */
                connect_now(NULL);
            } else {
                if (s_wifi.retry) {
                    esp_timer_stop(s_wifi.retry);
                }
                esp_wifi_disconnect();
                forget_address();
                ESP_LOGI(TAG, "disconnected");
            }
            s_wifi.radio_live = want;
        }
        if (atomic_load(&s_wifi.quit)) {
            if (s_wifi.driver_on) {
                radio_off();
                s_wifi.driver_on = false;
            }
            s_wifi.radio_live = false;
            xSemaphoreGive(s_wifi.radio_done);
            vTaskDelete(NULL);
        }
    }
}

static void want_radio(bool on)
{
    atomic_store(&s_wifi.want_on, on);
    xTaskNotifyGive(s_wifi.radio_task);
}

void share_wifi_start(void)
{
    if (s_wifi.started) {
        return;
    }
    if (!s_wifi.lock && !(s_wifi.lock = xSemaphoreCreateMutex())) {
        return;
    }
    if (!s_wifi.radio_done && !(s_wifi.radio_done = xSemaphoreCreateBinary())) {
        return;
    }
    atomic_store(&s_wifi.quit, false);
    if (!s_wifi.radio_task
            && xTaskCreatePinnedToCore(radio_worker, "share_wifi", RADIO_STACK, NULL, RADIO_PRIORITY,
                                       &s_wifi.radio_task, RADIO_CORE) != pdPASS) {
        s_wifi.radio_task = NULL;
        report_start_error(ESP_ERR_NO_MEM);
        s_wifi.started = true;      /* shows "not found" rather than spinning */
        return;
    }
    s_wifi.started = true;
    s_wifi.suspended = false;
    want_radio(true);
}

void share_wifi_suspend(void)
{
    if (!s_wifi.started || !s_wifi.radio_task || s_wifi.suspended) {
        return;
    }
    s_wifi.suspended = true;
    want_radio(false);
}

void share_wifi_resume(void)
{
    if (!s_wifi.started) {
        share_wifi_start();
        return;
    }
    if (!s_wifi.radio_task || !s_wifi.suspended) {
        return;
    }
    s_wifi.suspended = false;
    want_radio(true);
}

/* ---- Web page */

static share_blob_t *take_file(app_share_format_t format, char *file_name)
{
    xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
    share_blob_t *blob = share_blob_ref(s_wifi.files[format]);
    if (file_name) {
        memcpy(file_name, s_wifi.file_names[format], FILE_NAME_MAX);
    }
    xSemaphoreGive(s_wifi.lock);
    return blob;
}

static esp_err_t send_file(httpd_req_t *req, app_share_format_t format)
{
    char file_name[FILE_NAME_MAX];
    share_blob_t *blob = take_file(format, file_name);
    if (!blob) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not made yet");
    }
    char disposition[FILE_NAME_MAX + 32];
    char query[16] = {0};
    const bool download = httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK
                          && strstr(query, "dl=1");
    snprintf(disposition, sizeof(disposition), "%s; filename=\"%s\"", download ? "attachment" : "inline",
             file_name);
    httpd_resp_set_type(req, app_share_media_mime(format));
    httpd_resp_set_hdr(req, "Content-Disposition", disposition);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_send(req, (const char *)share_blob_data(blob),
                                          (ssize_t)share_blob_size(blob));
    share_blob_unref(blob);
    return err;
}

static esp_err_t gif_handler(httpd_req_t *req)
{
    return send_file(req, APP_SHARE_FORMAT_GIF);
}

static esp_err_t png_handler(httpd_req_t *req)
{
    return send_file(req, APP_SHARE_FORMAT_PNG);
}

static const char PAGE_HEAD[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content=\"width=device-width,initial-scale=1\"><title>Name Swarm</title>%s"
    "<style>body{margin:0;background:#000;color:#fff;font:16px system-ui,sans-serif;text-align:center}"
    "img{width:min(92vw,480px);margin:5vh 0 2vh;border-radius:12px}"
    "a{display:inline-block;margin:6px;padding:12px 22px;border-radius:10px;background:#ff4c00;"
    "color:#000;text-decoration:none;font-weight:600}a.alt{background:#222;color:#fff}"
    "p{opacity:.65;margin:18px}</style></head><body>";

static esp_err_t page_handler(httpd_req_t *req)
{
    char *page = malloc(PAGE_MAX);
    if (!page) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Busy");
    }
    xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
    const bool has[APP_SHARE_FORMAT_COUNT] = {s_wifi.files[APP_SHARE_FORMAT_GIF] != NULL,
                                              s_wifi.files[APP_SHARE_FORMAT_PNG] != NULL
                                             };
    app_share_format_t shown = s_wifi.shown;
    const uint32_t version = s_wifi.version;
    xSemaphoreGive(s_wifi.lock);
    if (!has[shown]) {
        shown = has[APP_SHARE_FORMAT_GIF] ? APP_SHARE_FORMAT_GIF : APP_SHARE_FORMAT_PNG;
    }
    const bool any = has[0] || has[1];
    int n = snprintf(page, PAGE_MAX, PAGE_HEAD, any ? "" : "<meta http-equiv=refresh content=2>");
    if (!any) {
        n += snprintf(page + n, PAGE_MAX - n, "<p>Still making it&hellip;</p>");
    } else {
        n += snprintf(page + n, PAGE_MAX - n, "<img src=\"/name.%s?v=%lu\" alt=\"Name\"><div>",
                      app_share_media_extension(shown), (unsigned long)version);
        if (has[APP_SHARE_FORMAT_GIF]) {
            n += snprintf(page + n, PAGE_MAX - n, "<a%s href=\"/name.gif?dl=1&v=%lu\">Save GIF</a>",
                          shown == APP_SHARE_FORMAT_GIF ? "" : " class=alt", (unsigned long)version);
        }
        if (has[APP_SHARE_FORMAT_PNG]) {
            n += snprintf(page + n, PAGE_MAX - n, "<a%s href=\"/name.png?dl=1&v=%lu\">Save photo</a>",
                          shown == APP_SHARE_FORMAT_PNG ? "" : " class=alt", (unsigned long)version);
        }
        n += snprintf(page + n, PAGE_MAX - n, "</div><p>Or long-press the picture to save it.</p>");
    }
    snprintf(page + n, PAGE_MAX - n, "</body></html>");
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_sendstr(req, page);
    free(page);
    return err;
}

static void start_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = SERVER_STACK;
    config.max_open_sockets = SERVER_SOCKETS;
    config.lru_purge_enable = true;
    /* Handlers only copy PSRAM files to sockets: keep the stack out of internal RAM. */
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    if (httpd_start(&s_wifi.server, &config) != ESP_OK) {
        s_wifi.server = NULL;
        ESP_LOGE(TAG, "web server did not start");
        return;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_handler},
        {.uri = "/name.gif", .method = HTTP_GET, .handler = gif_handler},
        {.uri = "/name.png", .method = HTTP_GET, .handler = png_handler},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        httpd_register_uri_handler(s_wifi.server, &routes[i]);
    }
}

/* ---- QR code: the library reports the code through a callback without a
 * context pointer, so it writes into s_wifi (game loop only). */

static void copy_qr(esp_qrcode_handle_t code)
{
    const int n = esp_qrcode_get_size(code);
    if (n <= 0 || (size_t)(n * n) > sizeof(s_wifi.qr)) {
        return;
    }
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            s_wifi.qr[y * n + x] = esp_qrcode_get_module(code, x, y) ? 1 : 0;
        }
    }
    s_wifi.qr_size = (uint8_t)n;
}

static void make_qr(const char *ip)
{
    char url[32];
    snprintf(url, sizeof(url), "http://%s/", ip);
    esp_qrcode_config_t config = ESP_QRCODE_CONFIG_DEFAULT();
    config.display_func = copy_qr;
    config.max_qrcode_version = QR_MAX_VERSION;
    config.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
    if (esp_qrcode_generate(&config, url) != ESP_OK) {
        ESP_LOGE(TAG, "QR code for %s failed", url);
    }
}

app_game_wifi_t share_wifi_poll(void)
{
    if (!s_wifi.started) {
        return APP_GAME_WIFI_OFF;
    }
    if (atomic_load(&s_wifi.not_set)) {
        return APP_GAME_WIFI_NOT_SET;
    }
    if (s_wifi.suspended) {
        return APP_GAME_WIFI_CONNECTING;
    }
    xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
    const bool have_ip = s_wifi.have_ip;
    const uint8_t fails = s_wifi.fails;
    char ip[sizeof(s_wifi.ip)];
    memcpy(ip, s_wifi.ip, sizeof(ip));
    const bool need_qr = have_ip && s_wifi.qr_size == 0;
    xSemaphoreGive(s_wifi.lock);
    if (!have_ip) {
        return fails >= FAILS_BEFORE_REPORT ? APP_GAME_WIFI_FAILED : APP_GAME_WIFI_CONNECTING;
    }
    if (!s_wifi.server) {
        start_server();
    }
    if (need_qr) {
        make_qr(ip);
    }
    return s_wifi.server ? APP_GAME_WIFI_READY : APP_GAME_WIFI_FAILED;
}

uint8_t share_wifi_qr(uint8_t *modules, size_t capacity)
{
    const size_t count = (size_t)s_wifi.qr_size * s_wifi.qr_size;
    if (!s_wifi.qr_size || capacity < count) {
        return 0;
    }
    memcpy(modules, s_wifi.qr, count);
    return s_wifi.qr_size;
}

void share_wifi_publish(share_blob_t *blob, const char *file_name)
{
    if (!blob || (!s_wifi.lock && !(s_wifi.lock = xSemaphoreCreateMutex()))) {
        return;
    }
    const app_share_format_t format = share_blob_format(blob);
    xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
    share_blob_t *old = s_wifi.files[format];
    s_wifi.files[format] = share_blob_ref(blob);
    snprintf(s_wifi.file_names[format], FILE_NAME_MAX, "%s", file_name);
    ++s_wifi.version;
    xSemaphoreGive(s_wifi.lock);
    share_blob_unref(old);
}

void share_wifi_unpublish(void)
{
    if (!s_wifi.lock) {
        return;
    }
    share_blob_t *old[APP_SHARE_FORMAT_COUNT];
    xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
    for (int i = 0; i < APP_SHARE_FORMAT_COUNT; ++i) {
        old[i] = s_wifi.files[i];
        s_wifi.files[i] = NULL;
    }
    ++s_wifi.version;
    xSemaphoreGive(s_wifi.lock);
    for (int i = 0; i < APP_SHARE_FORMAT_COUNT; ++i) {
        share_blob_unref(old[i]);
    }
}

void share_wifi_show(app_share_format_t format)
{
    if (s_wifi.lock) {
        xSemaphoreTake(s_wifi.lock, portMAX_DELAY);
        s_wifi.shown = format;
        xSemaphoreGive(s_wifi.lock);
    }
}

void share_wifi_stop(void)
{
    if (s_wifi.server) {
        httpd_stop(s_wifi.server);
        s_wifi.server = NULL;
    }
    share_wifi_unpublish();
    if (s_wifi.radio_task) {
        /* Shutdown may wait: the radio task turns the driver off, then exits. */
        atomic_store(&s_wifi.quit, true);
        want_radio(false);
        if (xSemaphoreTake(s_wifi.radio_done, pdMS_TO_TICKS(RADIO_STOP_WAIT_MS)) != pdTRUE) {
            ESP_LOGE(TAG, "radio task did not stop");
        }
        s_wifi.radio_task = NULL;
    }
    if (s_wifi.setup_done) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi.wifi_handler);
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_wifi.ip_handler);
        s_wifi.wifi_handler = s_wifi.ip_handler = NULL;
        esp_timer_delete(s_wifi.retry);
        s_wifi.retry = NULL;
        s_wifi.setup_done = false;      /* the station netif is kept for reuse */
    }
    s_wifi.started = false;
    atomic_store(&s_wifi.not_set, false);
    s_wifi.suspended = false;
}
