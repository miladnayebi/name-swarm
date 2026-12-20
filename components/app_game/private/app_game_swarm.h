// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Particle swarm: drift in a slow current, fly into a name, part around the
 * finger and burst. Owned by app_game; single-threaded. */
#include <stdbool.h>
#include "../include/app_game.h"
#include "app_game_rng.h"
#include "app_game_text.h"

typedef struct app_game_swarm app_game_swarm_t;

typedef struct {
    bool active;
    float x, y;
} app_game_swarm_pusher_t;

app_game_swarm_t *app_game_swarm_create(const app_game_config_t *config, uint16_t count,
                                        uint32_t seed);
void app_game_swarm_destroy(app_game_swarm_t *swarm, const app_game_config_t *config);

/** Scatter all particles at random and drop the name. */
void app_game_swarm_scatter(app_game_swarm_t *swarm);
/** Give particles places in the laid-out name and start an arrival animation. */
void app_game_swarm_form(app_game_swarm_t *swarm, const app_game_text_layout_t *layout,
                         app_game_anim_t anim);
/** Let every particle drift loose again (keyboard behind the name). */
void app_game_swarm_release(app_game_swarm_t *swarm);
/** Fling particles out from the centre; homed ones re-form with `anim`. */
void app_game_swarm_burst(app_game_swarm_t *swarm, app_game_anim_t anim);

/** Advance one tick. `gravity_x/y` is the in-plane tilt change in g
 * (0 at rest). */
void app_game_swarm_update(app_game_swarm_t *swarm, const app_game_swarm_pusher_t *pusher,
                           float gravity_x, float gravity_y);

app_game_particles_t app_game_swarm_view(const app_game_swarm_t *swarm);
uint16_t app_game_swarm_homed(const app_game_swarm_t *swarm);
uint16_t app_game_swarm_settled(const app_game_swarm_t *swarm);
