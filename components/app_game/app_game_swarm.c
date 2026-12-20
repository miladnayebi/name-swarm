// SPDX-License-Identifier: Apache-2.0
/* Particle physics. Constants are per substep; two substeps per 30 Hz tick
 * reproduce the confirmed 60 fps browser prototype. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "private/app_game_swarm.h"

enum {
    SUBSTEPS = 2,
    SUBSTEP_HZ = APP_GAME_TICK_HZ * SUBSTEPS,
    SINE_SIZE = 256,             /* power of two: indices wrap with a mask */
    FLOW_CELL = 16,              /* px per flow-field cell */
    VORTEX_SUBSTEPS = SUBSTEP_HZ * 6 / 5,   /* 1.2 s of spin before settling */
    SAMPLE_STEP_MIN_X10 = 20,    /* finest target spacing, 2.0 px */
};

#define HOMED_FRACTION     0.8f   /* share of particles that make up the name */
#define SPRING             0.045f
#define HOMED_DAMPING      0.84f
#define LOOSE_DAMPING      0.96f
#define RAIN_DAMPING       0.98f
#define RAIN_GRAVITY       0.02f
#define SHIMMER            0.05f
#define FLOW_PUSH          0.035f /* accel at full current; ~0.9 px/substep drift */
#define FLOW_JITTER        0.08f
#define FLOW_NORMAL        0.0203f /* largest stream-function gradient, for scaling */
#define ANCHOR_PULL        0.0003f /* loose particles keep within ~120 px of home */
#define R2_ALPHA_X         0.7548776662f  /* R2 low-discrepancy sequence: even homes */
#define R2_ALPHA_Y         0.5698402910f
#define VORTEX_PUSH        1.4f
#define TILT_LOOSE         0.15f  /* accel per g of tilt change, loose particles */
#define TILT_LEAN          0.18f  /* homed particles lean ~4 px per g */
#define PUSH_RADIUS        55.0f
#define PUSH_FORCE         3.2f
#define BURST_MIN_SPEED    6.0f
#define BURST_SPEED_RANGE  10.0f
#define SETTLED_DISTANCE   2.0f
#define ORANGE_SHARE       0.12f
#define BIG_SHARE          0.25f
#define WRAP_MARGIN        5.0f
#define RAIN_SPAWN_HEIGHT  200.0f
#define TWO_PI             6.28318531f

struct app_game_swarm {
    uint16_t count;
    uint16_t width, height;
    uint16_t flow_cols, flow_rows;
    uint16_t homed;
    uint16_t settled;
    app_game_anim_t anim;
    uint32_t elapsed;            /* substeps since the name started forming */
    uint32_t substep;            /* total substeps, drives the current and shimmer */
    app_game_rng_t rng;
    float *x, *y, *vx, *vy, *tx, *ty;
    float *home_x, *home_y;      /* evenly spread rest spots for loose particles */
    uint8_t *flags, *phase, *delay;
    uint16_t *order;
    float *flow;                 /* flow_cols * flow_rows (x, y) current, |v| <= ~1 */
    float *wave_x;               /* per column: d/dx of the x wave */
    float *wave_y;               /* per row: d/dy of the y wave */
    float *wave_xy;              /* per column + row: the diagonal wave's slope */
    float sine[SINE_SIZE];
};

static size_t block_size(uint16_t count, uint16_t flow_cols, uint16_t flow_rows)
{
    return sizeof(app_game_swarm_t) + (size_t)count * (8 * sizeof(float) + 3 + sizeof(uint16_t))
           + (2 * (size_t)flow_cols * flow_rows + 2 * (size_t)flow_cols + 2 * (size_t)flow_rows) * sizeof(float);
}

app_game_swarm_t *app_game_swarm_create(const app_game_config_t *config, uint16_t count,
                                        uint32_t seed)
{
    const uint16_t cols = (uint16_t)(config->width / FLOW_CELL + 2);
    const uint16_t rows = (uint16_t)(config->height / FLOW_CELL + 2);
    const size_t bytes = block_size(count, cols, rows);
    uint8_t *block = config->alloc ? config->alloc(bytes, config->alloc_context) : malloc(bytes);
    if (!block) {
        return NULL;
    }
    memset(block, 0, bytes);
    app_game_swarm_t *swarm = (app_game_swarm_t *)block;
    /* Floats first after the aligned header, then 16-bit, then bytes. */
    float *f = (float *)(block + sizeof(*swarm));
    swarm->flow = f;
    f += 2 * (size_t)cols * rows;
    swarm->wave_x = f;
    f += cols;
    swarm->wave_y = f;
    f += rows;
    swarm->wave_xy = f;
    f += (size_t)cols + rows;
    swarm->home_x = f;
    swarm->home_y = f + count;
    f += 2 * (size_t)count;
    swarm->x = f;
    swarm->y = f + count;
    swarm->vx = f + 2 * count;
    swarm->vy = f + 3 * count;
    swarm->tx = f + 4 * count;
    swarm->ty = f + 5 * count;
    swarm->order = (uint16_t *)(f + 6 * count);
    swarm->flags = (uint8_t *)(swarm->order + count);
    swarm->phase = swarm->flags + count;
    swarm->delay = swarm->phase + count;
    swarm->count = count;
    swarm->width = config->width;
    swarm->height = config->height;
    swarm->flow_cols = cols;
    swarm->flow_rows = rows;
    swarm->rng.state = seed ? seed : 1U;
    for (int i = 0; i < SINE_SIZE; ++i) {
        swarm->sine[i] = sinf(TWO_PI * i / SINE_SIZE);
    }
    for (uint16_t i = 0; i < count; ++i) {
        /* R2 low-discrepancy sequence: evenly spread, no clumps. */
        const float u = i * R2_ALPHA_X, v = i * R2_ALPHA_Y;
        swarm->home_x[i] = (u - floorf(u)) * config->width;
        swarm->home_y[i] = (v - floorf(v)) * config->height;
    }
    app_game_swarm_scatter(swarm);
    return swarm;
}

void app_game_swarm_destroy(app_game_swarm_t *swarm, const app_game_config_t *config)
{
    if (!swarm) {
        return;
    }
    if (config->release) {
        config->release(swarm, config->alloc_context);
    } else {
        free(swarm);
    }
}

void app_game_swarm_scatter(app_game_swarm_t *swarm)
{
    for (uint16_t i = 0; i < swarm->count; ++i) {
        swarm->x[i] = app_game_rng_unit(&swarm->rng) * swarm->width;
        swarm->y[i] = app_game_rng_unit(&swarm->rng) * swarm->height;
        swarm->vx[i] = swarm->vy[i] = 0.0f;
        uint8_t flags = 0;
        if (app_game_rng_unit(&swarm->rng) < ORANGE_SHARE) {
            flags |= APP_GAME_PARTICLE_ORANGE;
        }
        if (app_game_rng_unit(&swarm->rng) < BIG_SHARE) {
            flags |= APP_GAME_PARTICLE_BIG;
        }
        swarm->flags[i] = flags;
        swarm->phase[i] = (uint8_t)app_game_rng_next(&swarm->rng);
        swarm->delay[i] = 0;
    }
    swarm->homed = swarm->settled = 0;
}

void app_game_swarm_release(app_game_swarm_t *swarm)
{
    for (uint16_t i = 0; i < swarm->count; ++i) {
        swarm->flags[i] &= (uint8_t)~APP_GAME_PARTICLE_HOMED;
    }
    swarm->homed = swarm->settled = 0;
}

static float seconds_to_substeps(float seconds)
{
    return seconds * SUBSTEP_HZ;
}

/* Per-particle arrival delays; rain also lifts waiting particles above the
 * screen when the name forms from scratch (not after a burst). */
static void start_arrival(app_game_swarm_t *swarm, app_game_anim_t anim, bool lift)
{
    swarm->anim = anim;
    swarm->elapsed = 0;
    for (uint16_t i = 0; i < swarm->count; ++i) {
        if (!(swarm->flags[i] & APP_GAME_PARTICLE_HOMED)) {
            swarm->delay[i] = 0;
            continue;
        }
        const float r = app_game_rng_unit(&swarm->rng);
        float delay;
        if (anim == APP_GAME_ANIM_RAIN) {
            delay = seconds_to_substeps(swarm->tx[i] / swarm->width * 0.9f + r * 0.3f);
            if (lift) {
                swarm->y[i] = -10.0f - app_game_rng_unit(&swarm->rng) * RAIN_SPAWN_HEIGHT;
                swarm->x[i] = swarm->tx[i] + app_game_rng_centred(&swarm->rng) * 40.0f;
                swarm->vx[i] = swarm->vy[i] = 0.0f;
            }
        } else if (anim == APP_GAME_ANIM_VORTEX) {
            delay = seconds_to_substeps(r * 0.4f);
        } else {
            delay = seconds_to_substeps(r * 0.6f);
        }
        swarm->delay[i] = (uint8_t)(delay > 255.0f ? 255.0f : delay);
    }
}

void app_game_swarm_form(app_game_swarm_t *swarm, const app_game_text_layout_t *layout,
                         app_game_anim_t anim)
{
    app_game_swarm_release(swarm);
    /* Estimate the ink area at 2 px, then choose a spacing that gives about
     * HOMED_FRACTION of the particles a place. */
    const float probe = SAMPLE_STEP_MIN_X10 / 10.0f;
    uint32_t hits = 0;
    for (float y = layout->min_y; y < layout->max_y; y += probe) {
        for (float x = layout->min_x; x < layout->max_x; x += probe) {
            hits += app_game_text_ink(layout, x, y);
        }
    }
    if (!hits) {
        return;
    }
    const float wanted = swarm->count * HOMED_FRACTION;
    float step = sqrtf(hits * probe * probe / wanted);
    step = step < probe ? probe : step;

    for (uint16_t i = 0; i < swarm->count; ++i) {
        swarm->order[i] = i;
    }
    for (uint16_t i = swarm->count - 1; i > 0; --i) {
        const uint16_t j = (uint16_t)(app_game_rng_next(&swarm->rng) % (i + 1U));
        const uint16_t t = swarm->order[i];
        swarm->order[i] = swarm->order[j];
        swarm->order[j] = t;
    }
    uint16_t placed = 0;
    for (float y = layout->min_y + step * 0.5f; y < layout->max_y && placed < swarm->count; y += step) {
        for (float x = layout->min_x + step * 0.5f; x < layout->max_x && placed < swarm->count; x += step) {
            if (!app_game_text_ink(layout, x, y)) {
                continue;
            }
            const uint16_t p = swarm->order[placed++];
            swarm->tx[p] = x + app_game_rng_centred(&swarm->rng) * step * 0.6f;
            swarm->ty[p] = y + app_game_rng_centred(&swarm->rng) * step * 0.6f;
            swarm->flags[p] |= APP_GAME_PARTICLE_HOMED;
        }
    }
    swarm->homed = placed;
    start_arrival(swarm, anim, true);
}

void app_game_swarm_burst(app_game_swarm_t *swarm, app_game_anim_t anim)
{
    const float cx = swarm->width * 0.5f, cy = swarm->height * 0.5f;
    for (uint16_t i = 0; i < swarm->count; ++i) {
        const float dx = swarm->x[i] - cx, dy = swarm->y[i] - cy;
        const float d = sqrtf(dx * dx + dy * dy) + 0.01f;
        const float ux = dx / d, uy = dy / d;
        const float speed = BURST_MIN_SPEED + app_game_rng_unit(&swarm->rng) * BURST_SPEED_RANGE;
        const float side = app_game_rng_centred(&swarm->rng);   /* up to ~±0.5 rad */
        swarm->vx[i] += (ux - uy * side) * speed;
        swarm->vy[i] += (uy + ux * side) * speed;
    }
    if (swarm->homed) {
        start_arrival(swarm, anim, false);
    }
}

/* Slow current: the curl of a stream function made of three travelling
 * waves. A curl field has no sinks, so the swarm swirls without bunching. */
static void update_flow(app_game_swarm_t *swarm)
{
    /* Each wave depends on x, y or x + y alone: ~130 trig calls per tick
     * instead of one set per cell. */
    const float t = (float)swarm->substep / SUBSTEP_HZ;
    const float scale = 1.0f / FLOW_NORMAL;
    for (uint16_t c = 0; c < swarm->flow_cols; ++c) {
        swarm->wave_x[c] = 1.3f * 0.011f * scale * cosf(c * FLOW_CELL * 0.011f + t * 0.3f);
    }
    for (uint16_t r = 0; r < swarm->flow_rows; ++r) {
        swarm->wave_y[r] = -1.1f * 0.013f * scale * sinf(r * FLOW_CELL * 0.013f - t * 0.22f);
    }
    for (uint16_t d = 0; d < swarm->flow_cols + swarm->flow_rows; ++d) {
        swarm->wave_xy[d] = 0.006f * scale * cosf(d * FLOW_CELL * 0.006f + t * 0.17f);
    }
    for (uint16_t r = 0; r < swarm->flow_rows; ++r) {
        float *cell = &swarm->flow[2 * r * swarm->flow_cols];
        for (uint16_t c = 0; c < swarm->flow_cols; ++c, cell += 2) {
            const float diagonal = swarm->wave_xy[c + r];
            cell[0] = swarm->wave_y[r] + diagonal;      /* dpsi/dy */
            cell[1] = -(swarm->wave_x[c] + diagonal);   /* -dpsi/dx */
        }
    }
}

static const float *flow_at(const app_game_swarm_t *swarm, float x, float y)
{
    int c = (int)(x * (1.0f / FLOW_CELL)), r = (int)(y * (1.0f / FLOW_CELL));
    c = c < 0 ? 0 : (c >= swarm->flow_cols ? swarm->flow_cols - 1 : c);
    r = r < 0 ? 0 : (r >= swarm->flow_rows ? swarm->flow_rows - 1 : r);
    return &swarm->flow[2 * (r * swarm->flow_cols + c)];
}

/* Shortest offset on a wrapping axis of length `span`. */
static float wrapped_delta(float delta, float span)
{
    if (delta > span * 0.5f) {
        return delta - span;
    }
    return delta < -span * 0.5f ? delta + span : delta;
}

static void substep(app_game_swarm_t *swarm, const app_game_swarm_pusher_t *pusher,
                    float gx, float gy, bool count_settled)
{
    const float cx = swarm->width * 0.5f, cy = swarm->height * 0.5f;
    const float w = swarm->width, h = swarm->height;
    const uint32_t shimmer_tick = swarm->substep * 3U;
    const bool vortex = swarm->anim == APP_GAME_ANIM_VORTEX;
    const bool rain = swarm->anim == APP_GAME_ANIM_RAIN;
    uint16_t settled = 0;
    for (uint16_t i = 0; i < swarm->count; ++i) {
        float x = swarm->x[i], y = swarm->y[i], vx = swarm->vx[i], vy = swarm->vy[i];
        float ax = 0.0f, ay = 0.0f;
        const bool has_place = swarm->flags[i] & APP_GAME_PARTICLE_HOMED;
        const bool arriving = has_place && swarm->elapsed >= swarm->delay[i];
        if (arriving) {
            const uint32_t since = swarm->elapsed - swarm->delay[i];
            if (vortex && since < VORTEX_SUBSTEPS) {
                const float rx = x - cx, ry = y - cy;
                const float r = sqrtf(rx * rx + ry * ry) + 1.0f;
                const float k = VORTEX_PUSH * (1.0f - (float)since / VORTEX_SUBSTEPS) / r;
                ax -= ry * k;
                ay += rx * k;
            }
            const float dx = swarm->tx[i] - x, dy = swarm->ty[i] - y;
            ax += dx * SPRING + gx * TILT_LEAN;
            ay += dy * SPRING + gy * TILT_LEAN;
            const uint8_t s = (uint8_t)(swarm->phase[i] + shimmer_tick);
            ax += swarm->sine[s] * SHIMMER;
            ay += swarm->sine[(uint8_t)(s + SINE_SIZE / 4 + 17)] * SHIMMER;
            vx *= HOMED_DAMPING;
            vy *= HOMED_DAMPING;
            if (count_settled && dx * dx + dy * dy < SETTLED_DISTANCE * SETTLED_DISTANCE) {
                ++settled;
            }
        } else if (has_place && rain) {
            vy += RAIN_GRAVITY;
            vx *= RAIN_DAMPING;
            vy *= RAIN_DAMPING;
        } else {
            const float *current = flow_at(swarm, x, y);
            ax += current[0] * FLOW_PUSH + app_game_rng_centred(&swarm->rng) * FLOW_JITTER + gx * TILT_LOOSE;
            ay += current[1] * FLOW_PUSH + app_game_rng_centred(&swarm->rng) * FLOW_JITTER + gy * TILT_LOOSE;
            /* A faint pull toward an evenly spread home keeps the screen covered. */
            ax += wrapped_delta(swarm->home_x[i] - x, w) * ANCHOR_PULL;
            ay += wrapped_delta(swarm->home_y[i] - y, h) * ANCHOR_PULL;
            vx *= LOOSE_DAMPING;
            vy *= LOOSE_DAMPING;
        }
        if (pusher && pusher->active) {
            const float dx = x - pusher->x, dy = y - pusher->y;
            const float d2 = dx * dx + dy * dy;
            if (d2 < PUSH_RADIUS * PUSH_RADIUS) {
                const float d = sqrtf(d2) + 0.01f;
                const float f = (1.0f - d / PUSH_RADIUS) * PUSH_FORCE / d;
                ax += dx * f;
                ay += dy * f;
            }
        }
        vx += ax;
        vy += ay;
        x += vx;
        y += vy;
        if (!has_place) {
            /* Loose particles wrap so the screen never empties. */
            if (x < -WRAP_MARGIN) {
                x = w + WRAP_MARGIN;
            } else if (x > w + WRAP_MARGIN) {
                x = -WRAP_MARGIN;
            }
            if (y > h + WRAP_MARGIN) {
                y = -WRAP_MARGIN;
            } else if (y < -WRAP_MARGIN) {
                y = h + WRAP_MARGIN;
            }
        }
        swarm->x[i] = x;
        swarm->y[i] = y;
        swarm->vx[i] = vx;
        swarm->vy[i] = vy;
    }
    if (count_settled) {
        swarm->settled = settled;
    }
}

void app_game_swarm_update(app_game_swarm_t *swarm, const app_game_swarm_pusher_t *pusher,
                           float gravity_x, float gravity_y)
{
    update_flow(swarm);
    for (int s = 0; s < SUBSTEPS; ++s) {
        substep(swarm, pusher, gravity_x, gravity_y, s == SUBSTEPS - 1);
        ++swarm->substep;
        if (swarm->elapsed < UINT32_MAX) {
            ++swarm->elapsed;
        }
    }
}

app_game_particles_t app_game_swarm_view(const app_game_swarm_t *swarm)
{
    return (app_game_particles_t) {
        swarm->count, swarm->x, swarm->y, swarm->flags, swarm->phase
    };
}

uint16_t app_game_swarm_homed(const app_game_swarm_t *swarm)
{
    return swarm->homed;
}

uint16_t app_game_swarm_settled(const app_game_swarm_t *swarm)
{
    return swarm->settled;
}
