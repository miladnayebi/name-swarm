// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Palette PNG writer with a small deflate (fixed Huffman, run matches):
 * mostly-black frames compress to a few tens of KB. */
#include "media_canvas.h"
#include "media_sink.h"

/** Append a complete PNG of a MEDIA_SIZE^2 indexed frame. */
void media_png_write(media_sink_t *sink, const uint8_t *pixels);
