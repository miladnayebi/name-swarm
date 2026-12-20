// SPDX-License-Identifier: Apache-2.0
/* Records the name forming in a private model instance (fixed seed, so the
 * file is the same every time) and encodes it a frame at a time. */
#include <stdlib.h>
#include <string.h>
#include "include/app_share_media.h"
#include "private/media_canvas.h"
#include "private/media_gif.h"
#include "private/media_png.h"

enum {
    GIF_FRAMES = 45,            /* 3 s at 15 fps */
    GIF_TICKS_PER_FRAME = 2,    /* model runs at 30 Hz */
    GIF_FRAME_DELAY_CS = 7,
    GIF_LAST_DELAY_CS = 200,    /* hold the finished name 2 s before looping */
    PNG_SETTLE_TICKS = 75,      /* 2.5 s: every particle is in place */
    PNG_TICKS_PER_STEP = 15,
    RECORD_SEED = 0x5EED5EEDU,
};

struct app_share_media_job {
    app_share_format_t format;
    app_game_handle_t game;
    uint8_t *pixels;
    media_sink_t sink;
    media_gif_t *gif;
    uint32_t done_units;        /* GIF frames or PNG ticks */
    bool finished;
    bool taken;
};

app_share_media_err_t app_share_media_job_create(app_share_format_t format, const char *name,
                                                 app_share_media_job_t *out_job)
{
    if (!out_job) {
        return APP_SHARE_MEDIA_INVALID_ARGUMENT;
    }
    *out_job = NULL;
    if (!name || format >= APP_SHARE_FORMAT_COUNT) {
        return APP_SHARE_MEDIA_INVALID_ARGUMENT;
    }
    app_share_media_job_t job = calloc(1, sizeof(*job));
    if (!job) {
        return APP_SHARE_MEDIA_NO_MEMORY;
    }
    job->format = format;
    const app_game_config_t config = {.width = MEDIA_SIZE, .height = MEDIA_SIZE, .seed = RECORD_SEED};
    app_share_media_err_t err = APP_SHARE_MEDIA_NO_MEMORY;
    job->pixels = malloc((size_t)MEDIA_SIZE * MEDIA_SIZE);
    if (job->pixels && app_game_create(&config, &job->game) == APP_GAME_OK) {
        err = app_game_present_name(job->game, name, APP_GAME_ANIM_SWARM)
              ? APP_SHARE_MEDIA_OK : APP_SHARE_MEDIA_INVALID_ARGUMENT;
    }
    if (err == APP_SHARE_MEDIA_OK && format == APP_SHARE_FORMAT_GIF) {
        job->gif = media_gif_begin(&job->sink);
        err = job->gif ? APP_SHARE_MEDIA_OK : APP_SHARE_MEDIA_NO_MEMORY;
    }
    if (err != APP_SHARE_MEDIA_OK) {
        app_share_media_job_destroy(&job);
        return err;
    }
    *out_job = job;
    return APP_SHARE_MEDIA_OK;
}

static void draw(app_share_media_job_t job)
{
    const app_game_particles_t particles = app_game_particles(job->game);
    media_canvas_draw(job->pixels, &particles, app_game_read(job->game).tick);
}

static void step_gif(app_share_media_job_t job)
{
    for (int t = 0; t < GIF_TICKS_PER_FRAME; ++t) {
        app_game_update(job->game);
    }
    draw(job);
    ++job->done_units;
    const bool last = job->done_units == GIF_FRAMES;
    media_gif_frame(job->gif, job->pixels, last ? GIF_LAST_DELAY_CS : GIF_FRAME_DELAY_CS);
    if (last) {
        media_gif_end(job->gif);
        job->gif = NULL;
        job->finished = true;
    }
}

static void step_png(app_share_media_job_t job)
{
    for (int t = 0; t < PNG_TICKS_PER_STEP && job->done_units < PNG_SETTLE_TICKS; ++t, ++job->done_units) {
        app_game_update(job->game);
    }
    if (job->done_units >= PNG_SETTLE_TICKS) {
        draw(job);
        media_png_write(&job->sink, job->pixels);
        job->finished = true;
    }
}

bool app_share_media_job_step(app_share_media_job_t job, float *progress)
{
    if (!job) {
        return true;
    }
    if (!job->finished && !job->sink.failed) {
        if (job->format == APP_SHARE_FORMAT_GIF) {
            step_gif(job);
        } else {
            step_png(job);
        }
    }
    const bool done = job->finished || job->sink.failed;
    if (progress) {
        const float total = job->format == APP_SHARE_FORMAT_GIF ? GIF_FRAMES : PNG_SETTLE_TICKS;
        *progress = done ? 1.0f : (float)job->done_units / total;
    }
    return done;
}

app_share_media_err_t app_share_media_job_take(app_share_media_job_t job, uint8_t **data, size_t *size)
{
    if (!job || !data || !size || !job->finished || job->taken) {
        return APP_SHARE_MEDIA_INVALID_ARGUMENT;
    }
    if (job->sink.failed) {
        return APP_SHARE_MEDIA_NO_MEMORY;
    }
    *data = job->sink.data;
    *size = job->sink.size;
    job->sink = (media_sink_t) {
        0
    };
    job->taken = true;
    return APP_SHARE_MEDIA_OK;
}

void app_share_media_job_destroy(app_share_media_job_t *job)
{
    if (!job || !*job) {
        return;
    }
    app_share_media_job_t j = *job;
    if (j->gif) {
        media_gif_end(j->gif);
    }
    media_sink_free(&j->sink);
    app_game_destroy(&j->game);
    free(j->pixels);
    free(j);
    *job = NULL;
}

const char *app_share_media_mime(app_share_format_t format)
{
    return format == APP_SHARE_FORMAT_PNG ? "image/png" : "image/gif";
}

const char *app_share_media_extension(app_share_format_t format)
{
    return format == APP_SHARE_FORMAT_PNG ? "png" : "gif";
}
