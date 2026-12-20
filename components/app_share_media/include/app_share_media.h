// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Makes the shareable image of a name: an animated GIF of the particles
 * forming it, or a PNG of the finished name. Pure C; see ../README.md. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_SHARE_FORMAT_GIF = 0,
    APP_SHARE_FORMAT_PNG,
    APP_SHARE_FORMAT_COUNT,
} app_share_format_t;

typedef enum {
    APP_SHARE_MEDIA_OK = 0,
    APP_SHARE_MEDIA_INVALID_ARGUMENT,
    APP_SHARE_MEDIA_NO_MEMORY,
} app_share_media_err_t;

/** Opaque job; owned and stepped by one loop. */
typedef struct app_share_media_job *app_share_media_job_t;

/** Start making `format` for `name` (A-Z and spaces) on a 480x480 canvas.
 * Clears *out_job on failure. */
app_share_media_err_t app_share_media_job_create(app_share_format_t format, const char *name,
                                                 app_share_media_job_t *out_job);
/** Do a bounded slice of work (a few ms on the device). Returns true once the
 * file is complete or the job failed; `progress` gets 0..1. */
bool app_share_media_job_step(app_share_media_job_t job, float *progress);
/** After completion: hand over the file (malloc'd; caller frees with free()).
 * Returns APP_SHARE_MEDIA_NO_MEMORY if the job ran out of memory. */
app_share_media_err_t app_share_media_job_take(app_share_media_job_t job, uint8_t **data,
                                               size_t *size);
/** Free the job (and any file not taken). NULL pointer/handle is a no-op. */
void app_share_media_job_destroy(app_share_media_job_t *job);

/** MIME type and file extension ("image/gif", "gif") for a format. */
const char *app_share_media_mime(app_share_format_t format);
const char *app_share_media_extension(app_share_format_t format);

#ifdef __cplusplus
}
#endif
