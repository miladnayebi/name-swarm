// SPDX-License-Identifier: Apache-2.0
#include <string.h>
#include "private/app_game_glyphs.h"
#include "private/app_game_text.h"

#define TEXT_MAX_WIDTH      400.0f  /* px; clear of the rounded corners */
#define TEXT_MAX_HEIGHT     300.0f  /* px for all lines together */
#define TEXT_MAX_SCALE      1.7f    /* cap height ~109 px, as in the confirmed design */
#define TEXT_LINE_PITCH     1.45f   /* line pitch in cap heights */
#define TEXT_SPLIT_LENGTH   7       /* longer names with a space use two lines */

static int glyph_index(char c)
{
    return (c >= 'A' && c <= 'Z') ? c - 'A' : -1;
}

static float line_advance(const char *chars, uint8_t length)
{
    float width = 0.0f;
    for (uint8_t i = 0; i < length; ++i) {
        const int g = glyph_index(chars[i]);
        width += g >= 0 ? app_game_glyphs[g].advance : app_game_glyph_space_advance;
    }
    return width;
}

/* Split at the space nearest the middle; -1 keeps a single line. */
static int split_point(const char *chars, size_t length)
{
    if (length <= TEXT_SPLIT_LENGTH) {
        return -1;
    }
    int best = -1;
    const float middle = (float)length * 0.5f;
    for (size_t i = 1; i + 1 < length; ++i) {
        if (chars[i] == ' ') {
            const float d = (float)i - middle, bd = (float)best - middle;
            if (best < 0 || (d < 0 ? -d : d) < (bd < 0 ? -bd : bd)) {
                best = (int)i;
            }
        }
    }
    return best;
}

bool app_game_text_layout(const char *name, uint16_t width, uint16_t height,
                          app_game_text_layout_t *layout)
{
    if (!name || !layout) {
        return false;
    }
    memset(layout, 0, sizeof(*layout));
    app_game_text_line_t *first = &layout->lines[0];
    /* Keep A-Z and single inner spaces only. */
    size_t n = 0;
    for (const char *p = name; *p && n < APP_GAME_NAME_MAX; ++p) {
        const char c = *p;
        if (glyph_index(c) >= 0 || (c == ' ' && n > 0 && first->chars[n - 1] != ' ')) {
            first->chars[n++] = c;
        }
    }
    while (n > 0 && first->chars[n - 1] == ' ') {
        --n;
    }
    first->chars[n] = '\0';
    if (n == 0) {
        return false;
    }
    const int split = split_point(first->chars, n);
    if (split < 0) {
        layout->line_count = 1;
        first->length = (uint8_t)n;
    } else {
        layout->line_count = 2;
        memcpy(layout->lines[1].chars, first->chars, sizeof(first->chars));
        first->length = (uint8_t)split;
        layout->lines[1].start = (uint8_t)(split + 1);
        layout->lines[1].length = (uint8_t)(n - (size_t)split - 1);
    }

    float widest = 0.0f;
    for (uint8_t i = 0; i < layout->line_count; ++i) {
        const app_game_text_line_t *line = &layout->lines[i];
        const float w = line_advance(line->chars + line->start, line->length);
        widest = w > widest ? w : widest;
    }
    const float block_rows = APP_GAME_GLYPH_CAP * (1.0f + TEXT_LINE_PITCH * (layout->line_count - 1));
    float scale = TEXT_MAX_SCALE;
    if (widest * scale > TEXT_MAX_WIDTH) {
        scale = TEXT_MAX_WIDTH / widest;
    }
    if (block_rows * scale > TEXT_MAX_HEIGHT) {
        scale = TEXT_MAX_HEIGHT / block_rows;
    }
    layout->scale = scale;

    const float top = (height - block_rows * scale) * 0.5f;
    layout->min_x = (float)width;
    layout->min_y = (float)height;
    for (uint8_t i = 0; i < layout->line_count; ++i) {
        app_game_text_line_t *line = &layout->lines[i];
        const float w = line_advance(line->chars + line->start, line->length) * scale;
        line->left = (width - w) * 0.5f;
        line->top = top + i * TEXT_LINE_PITCH * APP_GAME_GLYPH_CAP * scale;
        layout->min_x = line->left < layout->min_x ? line->left : layout->min_x;
        layout->max_x = line->left + w > layout->max_x ? line->left + w : layout->max_x;
        layout->min_y = line->top < layout->min_y ? line->top : layout->min_y;
        const float bottom = line->top + APP_GAME_GLYPH_ROWS * scale;
        layout->max_y = bottom > layout->max_y ? bottom : layout->max_y;
    }
    return true;
}

bool app_game_text_ink(const app_game_text_layout_t *layout, float x, float y)
{
    for (uint8_t i = 0; i < layout->line_count; ++i) {
        const app_game_text_line_t *line = &layout->lines[i];
        const float row_f = (y - line->top) / layout->scale;
        if (row_f < 0.0f || row_f >= APP_GAME_GLYPH_ROWS) {
            continue;
        }
        float pen = (x - line->left) / layout->scale;
        if (pen < 0.0f) {
            return false;
        }
        for (uint8_t c = 0; c < line->length; ++c) {
            const int g = glyph_index(line->chars[line->start + c]);
            const float advance = g >= 0 ? app_game_glyphs[g].advance : app_game_glyph_space_advance;
            if (pen < advance) {
                if (g < 0) {
                    return false;
                }
                const app_game_glyph_t *glyph = &app_game_glyphs[g];
                const int col = (int)pen - glyph->left, row = (int)row_f;
                if (col < 0 || col >= glyph->width) {
                    return false;
                }
                return (glyph->bits[row * glyph->stride + col / 8] & (0x80U >> (col % 8))) != 0;
            }
            pen -= advance;
        }
    }
    return false;
}
