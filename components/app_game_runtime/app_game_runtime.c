// SPDX-License-Identifier: Apache-2.0
/* Engine adapter: lifecycle, input routing and state output. Drawing is in
 * game_view.c, rules and physics in app_game. */
#include <stdio.h>
#include "include/app_game_runtime.h"
/* Engine Host accepts source lists, not component include paths. Reference only
 * the model's public header so these translation units work on both targets. */
#include "../app_game/include/app_game.h"
#include "private/game_config.h"
#include "private/game_view.h"
#include "private/share_service.h"
#include "raylib_lite_raylib.h"
#if defined(RAYLIB_LITE_GAME_NATIVE)
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#endif

enum { NO_TRACK = -1 };

typedef struct {
    app_game_handle_t game;
    int32_t active_track;   /* finger (or mouse, whose id varies) owning the touch */
    bool imu_seen;
    share_service_t share;  /* sharing; runs without it if the port fails */
} runtime_state_t;

#if defined(RAYLIB_LITE_GAME_NATIVE)
/* The particle block (~120 KB) lives in PSRAM: internal RAM is needed by
 * Wi-Fi and Bluetooth for sharing. Falls back to internal RAM if PSRAM is short. */
static void *alloc_fast(size_t bytes, void *context)
{
    (void)context;
    void *block = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!block) {
        block = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
    }
    ESP_LOGI(GAME_NAME, "particles: %u bytes in %s RAM", (unsigned)bytes,
             !block ? "no" : (esp_ptr_internal(block) ? "internal" : "external"));
    return block;
}

static void release_fast(void *block, void *context)
{
    (void)context;
    heap_caps_free(block);
}
#endif

static int initialize(void *value, const char *asset_root)
{
    (void)asset_root;
    runtime_state_t *state = value;
    if ((int)APP_GAME_TICK_HZ != (int)GAME_TICK_HZ) {
        return -1;
    }
    const app_game_config_t config = {
        .width = GAME_WIDTH,
        .height = GAME_HEIGHT,
#if defined(RAYLIB_LITE_GAME_NATIVE)
        .alloc = alloc_fast,
        .release = release_fast,
#endif
    };
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }
    state->active_track = NO_TRACK;
    share_service_init(&state->share);
    game_view_init();
    InitWindow(GAME_WIDTH, GAME_HEIGHT, GAME_TITLE);
    SetTargetFPS(GAME_TICK_HZ);
    return 0;
}

static void shutdown(void *value)
{
    runtime_state_t *state = value;
    share_service_deinit(&state->share);
    app_game_destroy(&state->game);
}

static float sensor_axis(const raylib_lite_game_input_v1_t *event, int axis)
{
    return axis == 0 ? event->value_x : (axis == 1 ? event->value_y : event->value_z);
}

static void input(void *value, const raylib_lite_game_input_v1_t *event)
{
    runtime_state_t *state = value;
    if (!event) {
        return;
    }
    switch (event->type) {
    case RAYLIB_LITE_GAME_INPUT_POINTER: {
        /* Single touch: the first finger to press owns it until it lifts. */
        const int32_t track = (int32_t)event->track_id;
        if (state->active_track == NO_TRACK && event->pressed) {
            state->active_track = track;
        }
        if (track != state->active_track) {
            break;
        }
        app_game_set_pointer(state->game, event->x, event->y, event->pressed);
        if (!event->pressed) {
            state->active_track = NO_TRACK;
        }
        break;
    }
    case RAYLIB_LITE_GAME_INPUT_IMU:
        state->imu_seen = true;
        app_game_push_accel(state->game,
                            GAME_IMU_SCREEN_X_SIGN * sensor_axis(event, GAME_IMU_SCREEN_X_AXIS),
                            GAME_IMU_SCREEN_Y_SIGN * sensor_axis(event, GAME_IMU_SCREEN_Y_AXIS),
                            GAME_IMU_SCREEN_Z_SIGN * sensor_axis(event, GAME_IMU_SCREEN_Z_AXIS));
        break;
    case RAYLIB_LITE_GAME_INPUT_ACTION:
        if (!event->pressed) {
            break;
        }
        if (event->code == GAME_ACTION_RESET) {
            app_game_reset(state->game);
            state->active_track = NO_TRACK;
        } else if (event->code == GAME_ACTION_PAUSE) {
            app_game_set_paused(state->game, !app_game_read(state->game).paused);
        } else if (event->code == GAME_ACTION_SHAKE) {
            app_game_shake(state->game);
        }
        break;
    case RAYLIB_LITE_GAME_INPUT_CONTROL:
        if (event->code == RAYLIB_LITE_GAME_CONTROL_PAUSE) {
            app_game_set_paused(state->game, true);
        } else if (event->code == RAYLIB_LITE_GAME_CONTROL_RESUME) {
            app_game_set_paused(state->game, false);
        } else if (event->code == RAYLIB_LITE_GAME_CONTROL_RESET) {
            app_game_reset(state->game);
            state->active_track = NO_TRACK;
        }
        break;
    default:
        break;
    }
}

static void update(void *value)
{
    runtime_state_t *state = value;
    app_game_update(state->game);
    share_service_update(&state->share, state->game);
}

static int render(void *value)
{
    runtime_state_t *state = value;
    if (!state->game) {
        return -1;
    }
    BeginDrawing();
    if (!raylib_lite_raylib_frame_available()) {
        EndDrawing();
        return -1;
    }
    const game_view_share_t share = share_service_view(&state->share);
    game_view_draw(state->game, &share);
    EndDrawing();
    return 0;
}

static const char *phase_name(app_game_phase_t phase)
{
    switch (phase) {
    case APP_GAME_PHASE_KEYBOARD: return "keyboard";
    case APP_GAME_PHASE_NAME: return "name";
    case APP_GAME_PHASE_SHARE: return "share";
    case APP_GAME_PHASE_BLUETOOTH: return "bluetooth";
    default: return "idle";
    }
}

static const char *anim_name(app_game_anim_t anim)
{
    switch (anim) {
    case APP_GAME_ANIM_RAIN: return "rain";
    case APP_GAME_ANIM_VORTEX: return "vortex";
    default: return "swarm";
    }
}

static const char *wifi_name(app_game_wifi_t wifi)
{
    static const char *const names[] = {"off", "connecting", "ready", "not_set", "failed"};
    return (size_t)wifi < sizeof(names) / sizeof(names[0]) ? names[wifi] : "?";
}

static const char *bt_name(app_game_bt_stage_t stage)
{
    static const char *const names[] = {"idle", "scanning", "listed", "pairing", "connecting",
                                        "sending", "sent", "failed", "unavailable"
                                       };
    return (size_t)stage < sizeof(names) / sizeof(names[0]) ? names[stage] : "?";
}

static uint32_t mix_text(uint32_t hash, const char *text)
{
    for (; *text; ++text) {
        hash = hash * 31U + (uint8_t)*text;
    }
    return hash;
}

static uint32_t state_hash(const void *value)
{
    const runtime_state_t *state = value;
    const app_game_snapshot_t s = app_game_read(state->game);
    uint32_t hash = s.tick;
    hash = hash * 31U + (uint32_t)s.phase;
    hash = hash * 31U + (uint32_t)s.anim;
    hash = hash * 31U + s.paused;
    hash = hash * 31U + s.homed;
    hash = hash * 31U + s.settled;
    hash = hash * 31U + s.bursts;
    hash = hash * 31U + (uint32_t)s.share_format;
    hash = hash * 31U + (uint32_t)s.share.bt;
    hash = hash * 31U + (uint32_t)(uint8_t)s.bt_device;
    hash = mix_text(hash, s.typed);
    hash = mix_text(hash, s.name);
    /* Sample particle positions so physics changes show up in replays. */
    const app_game_particles_t p = app_game_particles(state->game);
    for (uint16_t i = 0; i < p.count; i += 97) {
        hash = hash * 31U + (uint32_t)(int32_t)(p.x[i] * 4.0f);
        hash = hash * 31U + (uint32_t)(int32_t)(p.y[i] * 4.0f);
    }
    return hash;
}

static int state_json(const void *value, char *output, size_t capacity)
{
    if (!output || !capacity) {
        return -1;
    }
    const runtime_state_t *state = value;
    const app_game_snapshot_t s = app_game_read(state->game);
    int size = snprintf(output, capacity,
                        "{\"phase\":\"%s\",\"paused\":%s,\"tick\":%lu,\"typed\":\"%s\",\"name\":\"%s\","
                        "\"anim\":\"%s\",\"particles\":%u,\"homed\":%u,\"settled\":%u,\"hold\":%.2f,"
                        "\"bursts\":%lu,\"shakes\":%lu,\"imu\":%s,"
                        "\"share\":{\"format\":\"%s\",\"media_ready\":%s,\"media_failed\":%s,"
                        "\"progress\":%.2f,\"wifi\":\"%s\",\"qr\":%u,\"bt\":\"%s\",\"bt_error\":%d,"
                        "\"devices\":%u,\"device\":%d,\"send\":%.2f},\"state_hash\":\"%08lx\"}",
                        phase_name(s.phase), s.paused ? "true" : "false", (unsigned long)s.tick,
                        s.typed, s.name, anim_name(s.anim), (unsigned)s.particles, (unsigned)s.homed,
                        (unsigned)s.settled, s.hold, (unsigned long)s.bursts, (unsigned long)s.shakes,
                        state->imu_seen ? "true" : "false",
                        s.share_format == APP_GAME_SHARE_PHOTO ? "photo" : "gif",
                        s.share.media_ready ? "true" : "false", s.share.media_failed ? "true" : "false",
                        s.share.media_progress, wifi_name(s.share.wifi), (unsigned)state->share.qr_size,
                        bt_name(s.share.bt), (int)s.share.bt_error, (unsigned)s.share.bt_count,
                        (int)s.bt_device, s.share.send_progress, (unsigned long)state_hash(value));
    return size < 0 || (size_t)size >= capacity ? -1 : size;
}

static const raylib_lite_game_module_v1_t s_module = {
    .descriptor = {
        RAYLIB_LITE_GAME_MODULE_ABI_V1, GAME_NAME, GAME_TITLE,
        GAME_WIDTH, GAME_HEIGHT, GAME_TICK_HZ, 1
    },
    .state_size = sizeof(runtime_state_t),
    .initialize = initialize, .shutdown = shutdown, .input = input,
    .update = update, .render = render,
    .state_hash = state_hash, .state_json = state_json,
};

const raylib_lite_game_module_v1_t *app_game_runtime_module(void)
{
    return &s_module;
}
