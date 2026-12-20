// SPDX-License-Identifier: Apache-2.0
/* Black screen, white and orange particles, dot-matrix text: the style of
 * the confirmed prototype (.agents/analysis/name_particles/prototype.html). */
#include <math.h>
#include <string.h>
#include "private/dot_draw.h"
#include "private/game_config.h"
#include "private/game_view.h"
#include "private/game_view_style.h"

enum {
    LEVELS = 64,               /* brightness steps per colour ramp */
    TWINKLE_STEP_X4 = 11,      /* ~2 rad/s twinkle: 2/30 rad per tick in 1/256 turns, x4 */
    HINT_TOP = 382,
    HINT_LINE = 26,
    HINT_PITCH = 3,
    FIELD_CENTRE_Y = 120,
    RULE_Y = 158,
    RULE_HALF_WIDTH = 170,
    KEY_RADIUS = 10,
    RING_DOTS = 40,
    RING_RADIUS = 214,
    RING_DOT_RADIUS = 3,
    CURSOR_BLINK_TICKS = 15,
    BUTTON_LABEL_MARGIN = 10,
};

#define HOMED_LEVEL       0.95f
#define LOOSE_LEVEL       0.38f
#define KEYBOARD_DIM      0.35f
#define SHARE_DIM         0.5f
#define FIELD_MAX_PITCH   5.0f
#define KEY_LABEL_PITCH   3.4f
#define OK_LABEL_PITCH    3.2f

static Color s_ramp[2][LEVELS];
static float s_sine[256];

Color game_view_scale(Color c, float k)
{
    return (Color) {
        (unsigned char)(c.r * k), (unsigned char)(c.g * k), (unsigned char)(c.b * k), 255
    };
}

void game_view_button(int x, int y, int w, int h, const char *label, Color fill, Color ink, float pitch)
{
    const float shorter = w < h ? (float)w : (float)h;
    DrawRectangleRounded((Rectangle) {
        (float)x, (float)y, (float)w, (float)h
    }, 2.0f * KEY_RADIUS / shorter, 6, fill);
    /* Shrink long labels to keep a margin inside the button. */
    const float fit = (w - 2.0f * BUTTON_LABEL_MARGIN) / dot_draw_text_width(label, 1.0f);
    if (pitch > fit) {
        pitch = fit;
    }
    dot_draw_text_centred(label, x + w * 0.5f, y + h * 0.5f - 3.0f * pitch, pitch, ink);
}

void game_view_text(const char *text, float centre_y, float pitch, Color colour)
{
    dot_draw_text_centred(text, GAME_WIDTH / 2.0f, centre_y - 3.0f * pitch, pitch, colour);
}

void game_view_init(void)
{
    for (int i = 0; i < LEVELS; ++i) {
        const float k = (float)i / (LEVELS - 1);
        s_ramp[0][i] = game_view_scale(COLOUR_WHITE, k);
        s_ramp[1][i] = game_view_scale(COLOUR_ORANGE, k);
    }
    for (int i = 0; i < 256; ++i) {
        s_sine[i] = sinf(6.28318531f * i / 256.0f);
    }
}

static void draw_particles(app_game_handle_t game, const app_game_snapshot_t *s)
{
    const app_game_particles_t p = app_game_particles(game);
    float dim = 1.0f;
    if (s->phase == APP_GAME_PHASE_KEYBOARD) {
        dim = KEYBOARD_DIM;
    } else if (s->phase == APP_GAME_PHASE_SHARE || s->phase == APP_GAME_PHASE_BLUETOOTH) {
        dim = SHARE_DIM;
    }
    const uint32_t twinkle = s->tick * TWINKLE_STEP_X4 / 4U;
    for (uint16_t i = 0; i < p.count; ++i) {
        const int x = (int)p.x[i], y = (int)p.y[i];
        if (x < 0 || y < 0 || x >= GAME_WIDTH || y >= GAME_HEIGHT) {
            continue;
        }
        const uint8_t flags = p.flags[i];
        const bool homed = flags & APP_GAME_PARTICLE_HOMED;
        const float tw = 0.75f + 0.25f * s_sine[(uint8_t)(p.phase[i] + twinkle)];
        const float level = (homed ? HOMED_LEVEL : LOOSE_LEVEL) * dim * tw;
        const Color c = s_ramp[(flags & APP_GAME_PARTICLE_ORANGE) ? 1 : 0][(int)(level * (LEVELS - 1))];
        const int size = homed ? 2 : ((flags & APP_GAME_PARTICLE_BIG) ? 2 : 1);
        if (size == 1) {
            DrawPixel(x, y, c);
        } else {
            DrawRectangle(x, y, size, size, c);
        }
    }
}

static void draw_hint(uint32_t tick)
{
    const float pulse = 0.55f + 0.35f * s_sine[(uint8_t)(tick * TWINKLE_STEP_X4 / 4U)];
    const Color c = game_view_scale(COLOUR_WHITE, pulse);
    dot_draw_text_centred("TAP TO WRITE", GAME_WIDTH / 2.0f, HINT_TOP, HINT_PITCH, c);
    dot_draw_text_centred("A NAME", GAME_WIDTH / 2.0f, HINT_TOP + HINT_LINE, HINT_PITCH, c);
}

static bool has_letter(const char *text)
{
    for (; *text; ++text) {
        if (*text >= 'A' && *text <= 'Z') {
            return true;
        }
    }
    return false;
}

static void draw_backspace(const app_game_key_t *k, Color c)
{
    /* A dotted left arrow. */
    const float cx = k->x + 16.0f, cy = k->y + k->h * 0.5f;
    for (int i = 0; i < 6; ++i) {
        dot_draw_dot(cx + i * 4.4f, cy, 3.0f, c);
    }
    for (int i = 1; i < 4; ++i) {
        dot_draw_dot(cx + i * 3.6f, cy - i * 3.6f, 3.0f, c);
        dot_draw_dot(cx + i * 3.6f, cy + i * 3.6f, 3.0f, c);
    }
}

static void draw_keyboard(const app_game_snapshot_t *s)
{
    char field[APP_GAME_NAME_MAX + 2];
    const size_t length = strlen(s->typed);
    memcpy(field, s->typed, length);
    field[length] = (s->tick / CURSOR_BLINK_TICKS) % 2 ? '_' : ' ';
    field[length + 1] = '\0';
    /* Largest dot pitch (up to 5 px) that keeps the text within the rule. */
    const float width_at_one = dot_draw_text_width(field, 1.0f);
    float pitch = FIELD_MAX_PITCH;
    if (width_at_one * pitch > 2.0f * RULE_HALF_WIDTH) {
        pitch = 2.0f * RULE_HALF_WIDTH / width_at_one;
    }
    dot_draw_text_centred(field, GAME_WIDTH / 2.0f, FIELD_CENTRE_Y - 3.0f * pitch, pitch, COLOUR_WHITE);
    DrawRectangle(GAME_WIDTH / 2 - RULE_HALF_WIDTH, RULE_Y, 2 * RULE_HALF_WIDTH, 1, COLOUR_RULE);

    const bool can_submit = has_letter(s->typed);
    size_t count = 0;
    const app_game_key_t *keys = app_game_keys(&count);
    for (size_t i = 0; i < count; ++i) {
        const app_game_key_t *k = &keys[i];
        const bool pressed = s->pressed_key == (int8_t)i;
        const bool ok = k->kind == APP_GAME_KEY_OK;
        Color fill = pressed ? COLOUR_ORANGE : COLOUR_KEY;
        if (ok) {
            fill = can_submit ? COLOUR_ORANGE : COLOUR_OK_OFF;
        }
        const float shorter = k->w < k->h ? k->w : k->h;
        DrawRectangleRounded((Rectangle) {
            k->x, k->y, k->w, k->h
        }, 2.0f * KEY_RADIUS / shorter, 6, fill);
        const float cx = k->x + k->w * 0.5f, cy = k->y + k->h * 0.5f;
        const Color ink = pressed ? COLOUR_BLACK : COLOUR_WHITE;
        switch (k->kind) {
        case APP_GAME_KEY_LETTER: {
            const char label[2] = {k->letter, '\0'};
            dot_draw_text_centred(label, cx, cy - 3.0f * KEY_LABEL_PITCH, KEY_LABEL_PITCH, ink);
            break;
        }
        case APP_GAME_KEY_SPACE:
            dot_draw_text_centred("_", cx, cy - 3.0f * KEY_LABEL_PITCH, KEY_LABEL_PITCH, ink);
            break;
        case APP_GAME_KEY_BACKSPACE:
            draw_backspace(k, ink);
            break;
        case APP_GAME_KEY_OK:
            /* Black on orange; on the dim fill it reads as inactive. */
            dot_draw_text_centred("OK", cx, cy - 3.0f * OK_LABEL_PITCH, OK_LABEL_PITCH, COLOUR_BLACK);
            break;
        }
    }
}

static void draw_hold_ring(float hold)
{
    for (int i = 0; i < RING_DOTS; ++i) {
        const float a = -1.57079633f + 6.28318531f * i / RING_DOTS;
        const Color c = (float)i / RING_DOTS < hold ? COLOUR_ORANGE : COLOUR_RING;
        DrawCircleV((Vector2) {
            GAME_WIDTH / 2.0f + cosf(a) * RING_RADIUS, GAME_HEIGHT / 2.0f + sinf(a) * RING_RADIUS
        }, RING_DOT_RADIUS, c);
    }
}

void game_view_draw(app_game_handle_t game, const game_view_share_t *share)
{
    const app_game_snapshot_t s = app_game_read(game);
    ClearBackground(COLOUR_BLACK);
    draw_particles(game, &s);
    switch (s.phase) {
    case APP_GAME_PHASE_IDLE:
        draw_hint(s.tick);
        break;
    case APP_GAME_PHASE_KEYBOARD:
        draw_keyboard(&s);
        break;
    case APP_GAME_PHASE_NAME:
        if (s.hold > 0.0f) {
            draw_hold_ring(s.hold);
        } else {
            game_view_draw_share_icon(s.tick);
        }
        break;
    case APP_GAME_PHASE_SHARE:
        game_view_draw_share(&s, share);
        break;
    case APP_GAME_PHASE_BLUETOOTH:
        game_view_draw_bluetooth(&s);
        break;
    }
    if (s.paused) {
        dot_draw_text_centred("PAUSED", GAME_WIDTH / 2.0f, GAME_HEIGHT / 2.0f - 12.0f, 4.0f, COLOUR_WHITE);
    }
}
