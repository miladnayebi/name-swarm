// SPDX-License-Identifier: Apache-2.0
#include <stdatomic.h>
#include <stdlib.h>
#include "include/share_blob.h"

struct share_blob {
    atomic_int references;
    uint8_t *data;
    size_t size;
    app_share_format_t format;
};

share_blob_t *share_blob_wrap(uint8_t *data, size_t size, app_share_format_t format)
{
    share_blob_t *blob = data ? malloc(sizeof(*blob)) : NULL;
    if (!blob) {
        free(data);
        return NULL;
    }
    atomic_init(&blob->references, 1);
    blob->data = data;
    blob->size = size;
    blob->format = format;
    return blob;
}

share_blob_t *share_blob_ref(share_blob_t *blob)
{
    if (blob) {
        atomic_fetch_add(&blob->references, 1);
    }
    return blob;
}

void share_blob_unref(share_blob_t *blob)
{
    if (blob && atomic_fetch_sub(&blob->references, 1) == 1) {
        free(blob->data);
        free(blob);
    }
}

const uint8_t *share_blob_data(const share_blob_t *blob)
{
    return blob->data;
}

size_t share_blob_size(const share_blob_t *blob)
{
    return blob->size;
}

app_share_format_t share_blob_format(const share_blob_t *blob)
{
    return blob->format;
}
