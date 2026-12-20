// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Minimal GIF89a writer: global 8-colour palette, endless loop, full frames. */
#include <stdbool.h>
#include "media_canvas.h"
#include "media_sink.h"

typedef struct media_gif media_gif_t;

/** Write the header; returns NULL when out of memory. */
media_gif_t *media_gif_begin(media_sink_t *sink);
/** Append one MEDIA_SIZE^2 indexed frame shown for `delay_cs` hundredths of a second. */
void media_gif_frame(media_gif_t *gif, const uint8_t *pixels, uint16_t delay_cs);
/** Write the trailer and free the writer. */
void media_gif_end(media_gif_t *gif);
