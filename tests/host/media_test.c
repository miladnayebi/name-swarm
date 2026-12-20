// SPDX-License-Identifier: Apache-2.0
/* Host check: make both share files for a name and write them out.
 * Build: see tests/host/run_media_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../../components/app_share_media/include/app_share_media.h"

static int make(app_share_format_t format, const char *name, const char *path)
{
    app_share_media_job_t job = NULL;
    if (app_share_media_job_create(format, name, &job) != APP_SHARE_MEDIA_OK) {
        fprintf(stderr, "create failed\n");
        return 1;
    }
    const clock_t start = clock();
    float progress = 0.0f;
    int steps = 0;
    while (!app_share_media_job_step(job, &progress)) {
        ++steps;
    }
    uint8_t *data = NULL;
    size_t size = 0;
    if (app_share_media_job_take(job, &data, &size) != APP_SHARE_MEDIA_OK) {
        fprintf(stderr, "take failed\n");
        return 1;
    }
    FILE *f = fopen(path, "wb");
    fwrite(data, 1, size, f);
    fclose(f);
    printf("%s: %zu bytes, %d steps, %.0f ms host\n", path, size, steps + 1,
           1000.0 * (double)(clock() - start) / CLOCKS_PER_SEC);
    free(data);
    app_share_media_job_destroy(&job);
    return 0;
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    const char *name = argc > 2 ? argv[2] : "MOSAICO";
    char path[512];
    snprintf(path, sizeof(path), "%s/name.gif", out);
    int rc = make(APP_SHARE_FORMAT_GIF, name, path);
    snprintf(path, sizeof(path), "%s/name.png", out);
    return rc | make(APP_SHARE_FORMAT_PNG, name, path);
}
