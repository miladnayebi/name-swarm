// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque model owned by one loop; no concurrent or ISR access.
 * Lifecycle and timing contracts: ../README.md. */
typedef struct app_game *app_game_handle_t;

enum {
    APP_GAME_TICK_HZ = 30,          /**< Fixed update rate the model's timings assume. */
    APP_GAME_NAME_MAX = 20,         /**< Letters and spaces in a name. */
    APP_GAME_DEFAULT_PARTICLES = 3000,
    APP_GAME_MAX_PARTICLES = 8000,
};

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

typedef enum {
    APP_GAME_PHASE_IDLE = 0,    /**< Drifting swarm, "tap to write a name". */
    APP_GAME_PHASE_KEYBOARD,    /**< On-screen keyboard over a dimmed swarm. */
    APP_GAME_PHASE_NAME,        /**< Particles form the name. */
    APP_GAME_PHASE_SHARE,       /**< GIF/PHOTO choice, Wi-Fi QR code. */
    APP_GAME_PHASE_BLUETOOTH,   /**< Find, pair and send over Bluetooth. */
} app_game_phase_t;

/* ---- Sharing. The model decides what taps mean; the runtime does the work
 * (media, Wi-Fi, Bluetooth), reports progress with app_game_set_share_status()
 * and collects requests with app_game_take_command(). */

enum {
    APP_GAME_BT_MAX_DEVICES = 4,    /**< Device rows on the Bluetooth list. */
    APP_GAME_BT_NAME_MAX = 20,      /**< Shown characters of a device name. */
    /** snapshot.pressed_key for a flashed sharing button: base + app_game_button_t. */
    APP_GAME_FLASH_BUTTON_BASE = 64,
    /** snapshot.pressed_key for a flashed device row: base + row. */
    APP_GAME_FLASH_DEVICE_BASE = 96,
};

typedef enum {
    APP_GAME_SHARE_GIF = 0,
    APP_GAME_SHARE_PHOTO,
} app_game_share_format_t;

typedef enum {
    APP_GAME_WIFI_OFF = 0,
    APP_GAME_WIFI_CONNECTING,
    APP_GAME_WIFI_READY,            /**< Web page up; the runtime shows the QR code. */
    APP_GAME_WIFI_NOT_SET,          /**< No Wi-Fi saved in Vibe Mode. */
    APP_GAME_WIFI_FAILED,           /**< Saved but cannot connect. */
} app_game_wifi_t;

typedef enum {
    APP_GAME_BT_IDLE = 0,
    APP_GAME_BT_SCANNING,           /**< Searching; rows fill in as found. */
    APP_GAME_BT_LISTED,             /**< Search finished. */
    APP_GAME_BT_PAIRING,            /**< Showing `pair_code`. */
    APP_GAME_BT_CONNECTING,
    APP_GAME_BT_SENDING,            /**< `send_progress` 0..1; phone may ask to accept. */
    APP_GAME_BT_SENT,
    APP_GAME_BT_FAILED,             /**< See `bt_error`. */
    APP_GAME_BT_UNAVAILABLE,        /**< Bluetooth could not start. */
} app_game_bt_stage_t;

typedef enum {
    APP_GAME_BT_ERROR_NONE = 0,
    APP_GAME_BT_ERROR_DECLINED,     /**< The phone refused the file or the pairing. */
    APP_GAME_BT_ERROR_NO_ANSWER,    /**< Timed out, out of range or link lost. */
    APP_GAME_BT_ERROR_NOT_SUPPORTED,/**< Device cannot receive files (no Object Push). */
    APP_GAME_BT_ERROR_NO_FILE,      /**< The image could not be made. */
} app_game_bt_error_t;

/** Progress reported by the runtime; copied, so it may live on the stack. */
typedef struct {
    float media_progress;           /**< 0..1 for the chosen format. */
    bool media_ready;
    bool media_failed;
    app_game_wifi_t wifi;
    app_game_bt_stage_t bt;
    app_game_bt_error_t bt_error;
    uint8_t bt_count;               /**< Valid entries in bt_names. */
    char bt_names[APP_GAME_BT_MAX_DEVICES][APP_GAME_BT_NAME_MAX + 1];
    uint32_t pair_code;             /**< 0..999999 while pairing. */
    float send_progress;            /**< 0..1 while sending. */
} app_game_share_status_t;

typedef enum {
    APP_GAME_CMD_MEDIA = 1,         /**< Make `format` for the snapshot's name. */
    APP_GAME_CMD_WIFI_START,        /**< Join Wi-Fi and serve the files (idempotent). */
    APP_GAME_CMD_SHARE_CLOSE,       /**< Sharing screens left; stop Bluetooth work. */
    APP_GAME_CMD_BT_SCAN,
    APP_GAME_CMD_BT_SEND,           /**< Send `format` to list row `device`. */
    APP_GAME_CMD_BT_CANCEL,
} app_game_command_kind_t;

typedef struct {
    app_game_command_kind_t kind;
    app_game_share_format_t format;
    uint8_t device;
} app_game_command_t;

/** Screen rectangle in pixels. */
typedef struct {
    int16_t x, y, w, h;
} app_game_rect_t;

typedef enum {
    APP_GAME_BUTTON_SHARE = 0,      /**< Share icon on the name screen. */
    APP_GAME_BUTTON_GIF,
    APP_GAME_BUTTON_PHOTO,
    APP_GAME_BUTTON_BACK,           /**< Bottom left. */
    APP_GAME_BUTTON_ACTION,         /**< Bottom right: BLUETOOTH, SCAN AGAIN or TRY AGAIN. */
    APP_GAME_BUTTON_CANCEL,         /**< Bottom centre while pairing or sending. */
    APP_GAME_BUTTON_COUNT,
} app_game_button_t;

typedef enum {
    APP_GAME_ANIM_SWARM = 0,    /**< Particles fly in from where they are. */
    APP_GAME_ANIM_RAIN,         /**< Particles fall in, left to right. */
    APP_GAME_ANIM_VORTEX,       /**< Particles spin in around the centre. */
    APP_GAME_ANIM_COUNT,
} app_game_anim_t;

typedef enum {
    APP_GAME_KEY_LETTER = 0,
    APP_GAME_KEY_SPACE,
    APP_GAME_KEY_BACKSPACE,
    APP_GAME_KEY_OK,
} app_game_key_kind_t;

/** One on-screen key; coordinates in viewport pixels. */
typedef struct {
    int16_t x, y, w, h;
    char letter;                /**< 'A'..'Z' for letters, otherwise 0. */
    app_game_key_kind_t kind;
} app_game_key_t;

/** Optional allocator hooks; both NULL selects malloc/free. */
typedef void *(*app_game_alloc_fn)(size_t bytes, void *context);
typedef void (*app_game_release_fn)(void *block, void *context);

typedef struct {
    uint16_t width;             /**< Viewport width in pixels; 480 for the product. */
    uint16_t height;            /**< Viewport height in pixels. */
    uint16_t particle_count;    /**< 1..APP_GAME_MAX_PARTICLES; 0 selects the default. */
    uint32_t seed;              /**< Random seed; 0 selects a fixed default for replays. */
    app_game_alloc_fn alloc;
    app_game_release_fn release;
    void *alloc_context;
} app_game_config_t;

typedef struct {
    uint32_t tick;              /**< Update count, wraps modulo 2^32; not milliseconds. */
    app_game_phase_t phase;
    app_game_anim_t anim;       /**< Arrival animation in use (or next) for the name. */
    bool paused;
    char typed[APP_GAME_NAME_MAX + 1];  /**< Keyboard text. */
    char name[APP_GAME_NAME_MAX + 1];   /**< Name being shown; empty before the first. */
    float hold;                 /**< Hold-for-new-name progress, 0..1. */
    int8_t pressed_key;         /**< Index into the key table while it flashes, else -1. */
    uint16_t particles;         /**< Particle count. */
    uint16_t homed;             /**< Particles with a place in the name. */
    uint16_t settled;           /**< Homed particles within 2 px of their place. */
    uint32_t bursts;            /**< Taps and shakes that scattered the name. */
    uint32_t shakes;            /**< Shakes detected from the accelerometer or key. */
    app_game_share_format_t share_format;   /**< Format chosen on the share screen. */
    app_game_share_status_t share;          /**< Last status from the runtime. */
    int8_t bt_device;           /**< Row chosen for sending, or -1. */
    uint32_t phase_tick;        /**< Tick when the phase (or Bluetooth stage) began. */
    bool pointer_down;
    int32_t pointer_x, pointer_y;
} app_game_snapshot_t;

enum {
    APP_GAME_PARTICLE_HOMED = 1U << 0,   /**< Has a place in the name. */
    APP_GAME_PARTICLE_ORANGE = 1U << 1,  /**< Accent colour. */
    APP_GAME_PARTICLE_BIG = 1U << 2,     /**< Larger dot. */
};

/** Borrowed read-only view of the particles, valid until the next update or destroy. */
typedef struct {
    uint16_t count;
    const float *x;
    const float *y;
    const uint8_t *flags;       /**< APP_GAME_PARTICLE_* bits. */
    const uint8_t *phase;       /**< Per-particle twinkle phase, 0..255. */
} app_game_particles_t;

/** Create a caller-owned model; clears *out_handle on failure.
 * Returns APP_GAME_OK, APP_GAME_INVALID_ARGUMENT or APP_GAME_NO_MEMORY. */
app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);
/** Free the model and clear the handle. NULL pointer/handle is a no-op. */
void app_game_destroy(app_game_handle_t *handle);

/** Reset, then form `name` (A-Z and spaces) with `anim`, as if typed.
 * Used to record shareable media. Returns false when it has no letters. */
bool app_game_present_name(app_game_handle_t handle, const char *name, app_game_anim_t anim);
/** Return to the idle swarm and forget the name. NULL is a no-op. */
void app_game_reset(app_game_handle_t handle);
/** Change pause state; paused models ignore input and do not tick. NULL is a no-op. */
void app_game_set_paused(app_game_handle_t handle, bool paused);
/** Primary touch: position in pixels (clamped) and contact state. NULL is a no-op. */
void app_game_set_pointer(app_game_handle_t handle, int32_t x, int32_t y, bool pressed);
/** Accelerometer sample in g, already mapped to screen axes
 * (+x right, +y down, +z out of the screen). NULL is a no-op. */
void app_game_push_accel(app_game_handle_t handle, float ax, float ay, float az);
/** Act as if the device were shaken (Host key). NULL is a no-op. */
void app_game_shake(app_game_handle_t handle);
/** Advance one tick of 1/APP_GAME_TICK_HZ s unless paused. NULL is a no-op. */
void app_game_update(app_game_handle_t handle);

/** Value snapshot on the owning loop; NULL returns zeros. */
app_game_snapshot_t app_game_read(app_game_handle_t handle);
/** Borrowed particle arrays; NULL returns an empty view. */
app_game_particles_t app_game_particles(app_game_handle_t handle);
/** The constant key table and its length (keyboard phase layout). */
const app_game_key_t *app_game_keys(size_t *count);

/** Replace the sharing progress the model shows and reacts to. NULL is a no-op. */
void app_game_set_share_status(app_game_handle_t handle, const app_game_share_status_t *status);
/** Pop the oldest sharing request; false when none is pending. */
bool app_game_take_command(app_game_handle_t handle, app_game_command_t *command);
/** Rectangle of a sharing button (shared with the view for drawing). */
app_game_rect_t app_game_button_rect(app_game_button_t button);
/** Rectangle of Bluetooth list row `index` (< APP_GAME_BT_MAX_DEVICES). */
app_game_rect_t app_game_device_rect(uint8_t index);

#ifdef __cplusplus
}
#endif
