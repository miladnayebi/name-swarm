// SPDX-License-Identifier: Apache-2.0
/* Board media runner: one long-lived worker task makes the files so the
 * 30 Hz loop never waits on encoding. The game loop and the worker share
 * `s_media` under `lock`; a generation number cancels stale jobs. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "include/share_port.h"

#define TAG "share_media"

enum {
    WORKER_STACK = 6144,
    WORKER_PRIORITY = 2,        /* below the game loop and the radios */
};

static struct {
    SemaphoreHandle_t lock;
    TaskHandle_t task;
    uint32_t generation;        /* bumped by every start/stop */
    bool requested;
    app_share_format_t format;
    char name[APP_GAME_NAME_MAX + 1];
    bool busy;
    float progress;
    share_blob_t *result;
    bool failed;
} s_media;

static bool current(uint32_t generation)
{
    xSemaphoreTake(s_media.lock, portMAX_DELAY);
    const bool same = generation == s_media.generation;
    xSemaphoreGive(s_media.lock);
    return same;
}

static void run_job(uint32_t generation, app_share_format_t format, const char *name)
{
    app_share_media_job_t job = NULL;
    share_blob_t *blob = NULL;
    if (app_share_media_job_create(format, name, &job) == APP_SHARE_MEDIA_OK) {
        const int64_t start = esp_log_timestamp();
        float progress = 0.0f;
        bool done = false;
        while (!done && current(generation)) {
            done = app_share_media_job_step(job, &progress);
            xSemaphoreTake(s_media.lock, portMAX_DELAY);
            if (generation == s_media.generation) {
                s_media.progress = progress;
            }
            xSemaphoreGive(s_media.lock);
        }
        uint8_t *data = NULL;
        size_t size = 0;
        if (done && app_share_media_job_take(job, &data, &size) == APP_SHARE_MEDIA_OK) {
            blob = share_blob_wrap(data, size, format);
            ESP_LOGI(TAG, "%s: %u bytes in %lld ms", app_share_media_extension(format), (unsigned)size,
                     (long long)(esp_log_timestamp() - start));
        }
        app_share_media_job_destroy(&job);
    }
    xSemaphoreTake(s_media.lock, portMAX_DELAY);
    if (generation == s_media.generation) {
        s_media.busy = false;
        s_media.result = blob;
        s_media.failed = blob == NULL;
        blob = NULL;
    }
    xSemaphoreGive(s_media.lock);
    share_blob_unref(blob);     /* cancelled meanwhile */
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(s_media.lock, portMAX_DELAY);
        const bool requested = s_media.requested;
        const uint32_t generation = s_media.generation;
        const app_share_format_t format = s_media.format;
        char name[sizeof(s_media.name)];
        memcpy(name, s_media.name, sizeof(name));
        s_media.requested = false;
        xSemaphoreGive(s_media.lock);
        if (requested) {
            run_job(generation, format, name);
        }
    }
}

static bool ensure_worker(void)
{
    if (!s_media.lock) {
        s_media.lock = xSemaphoreCreateMutex();
        if (!s_media.lock) {
            return false;
        }
    }
    /* The worker never touches flash, so its stack can live in PSRAM and
     * leave internal RAM to the particles and the radios. */
    if (!s_media.task
            && xTaskCreateWithCaps(worker, "share_media", WORKER_STACK, NULL, WORKER_PRIORITY, &s_media.task,
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_media.task = NULL;
        ESP_LOGE(TAG, "no memory for the worker task");
        return false;
    }
    return true;
}

bool share_media_start(app_share_format_t format, const char *name)
{
    if (!ensure_worker()) {
        return false;
    }
    xSemaphoreTake(s_media.lock, portMAX_DELAY);
    ++s_media.generation;
    share_blob_unref(s_media.result);
    s_media.result = NULL;
    s_media.failed = false;
    s_media.requested = true;
    s_media.busy = true;
    s_media.progress = 0.0f;
    s_media.format = format;
    strncpy(s_media.name, name, APP_GAME_NAME_MAX);
    s_media.name[APP_GAME_NAME_MAX] = '\0';
    xSemaphoreGive(s_media.lock);
    xTaskNotifyGive(s_media.task);
    return true;
}

void share_media_poll(share_media_status_t *status, share_blob_t **result, bool *failed)
{
    *result = NULL;
    *failed = false;
    *status = (share_media_status_t) {
        0
    };
    if (!s_media.lock) {
        return;
    }
    xSemaphoreTake(s_media.lock, portMAX_DELAY);
    status->busy = s_media.busy;
    status->progress = s_media.progress;
    status->format = s_media.format;
    *result = s_media.result;
    *failed = s_media.failed;
    s_media.result = NULL;
    s_media.failed = false;
    xSemaphoreGive(s_media.lock);
}

void share_media_stop(void)
{
    if (!s_media.lock) {
        return;
    }
    xSemaphoreTake(s_media.lock, portMAX_DELAY);
    ++s_media.generation;       /* the worker drops its job at the next step */
    s_media.requested = false;
    s_media.busy = false;
    share_blob_unref(s_media.result);
    s_media.result = NULL;
    xSemaphoreGive(s_media.lock);
}
