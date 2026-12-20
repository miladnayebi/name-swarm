// SPDX-License-Identifier: Apache-2.0
#pragma once

#define GAME_NAME "name_swarm"
#define GAME_TITLE "Name Swarm"
/* Viewport dimensions in pixels; fixed update frequency in Hz (must match
 * APP_GAME_TICK_HZ). */
enum { GAME_WIDTH = 480, GAME_HEIGHT = 480, GAME_TICK_HZ = 30 };
/* Engine action codes: 3 and 4 are the standard pause/restart keys; the
 * Host browser sends 6 for F, used here as a simulated shake. */
enum { GAME_ACTION_PAUSE = 3, GAME_ACTION_RESET = 4, GAME_ACTION_SHAKE = 6 };

/* BMI270 sensor axes -> screen axes (+x right, +y down, +z out of screen),
 * screen[i] = SIGN_i * sensor[AXIS_i]. Same mapping as tilt_cascade, verified
 * on an ESP-Mosaico board on 2026-12-18. */
enum { GAME_IMU_SCREEN_X_AXIS = 0, GAME_IMU_SCREEN_Y_AXIS = 1, GAME_IMU_SCREEN_Z_AXIS = 2 };
#define GAME_IMU_SCREEN_X_SIGN (1.0f)
#define GAME_IMU_SCREEN_Y_SIGN (-1.0f)
#define GAME_IMU_SCREEN_Z_SIGN (1.0f)
