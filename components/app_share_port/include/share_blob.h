// SPDX-License-Identifier: Apache-2.0
#pragma once
/* A finished share file with a thread-safe reference count: the game loop,
 * the web server and the Bluetooth sender each hold their own reference. */
#include <stddef.h>
#include <stdint.h>
#include "../../app_share_media/include/app_share_media.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct share_blob share_blob_t;

/** Wrap `data` (malloc'd; ownership moves in, also on failure) with one reference. */
share_blob_t *share_blob_wrap(uint8_t *data, size_t size, app_share_format_t format);
/** Add a reference; returns `blob`. NULL-safe. */
share_blob_t *share_blob_ref(share_blob_t *blob);
/** Drop a reference; the last one frees the data. NULL-safe. */
void share_blob_unref(share_blob_t *blob);
const uint8_t *share_blob_data(const share_blob_t *blob);
size_t share_blob_size(const share_blob_t *blob);
app_share_format_t share_blob_format(const share_blob_t *blob);

#ifdef __cplusplus
}
#endif
