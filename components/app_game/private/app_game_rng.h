// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Small deterministic generator so Host replays and the device agree. */
#include <stdint.h>

typedef struct {
    uint32_t state;
} app_game_rng_t;

static inline uint32_t app_game_rng_next(app_game_rng_t *rng)
{
    uint32_t x = rng->state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng->state = x;
    return x;
}

/** Uniform float in [0, 1). */
static inline float app_game_rng_unit(app_game_rng_t *rng)
{
    return (float)(app_game_rng_next(rng) >> 8) * (1.0f / 16777216.0f);
}

/** Uniform float in [-0.5, 0.5). */
static inline float app_game_rng_centred(app_game_rng_t *rng)
{
    return app_game_rng_unit(rng) - 0.5f;
}
