# app_share_media

Makes the shareable file for a name: a looping GIF of the particles forming it
(45 frames at 15 fps, the last held 2 s) or a PNG of the finished name. Pure C,
no platform calls; the same code runs in host tests and on the board.

```c
app_share_media_job_t job = NULL;
if (app_share_media_job_create(APP_SHARE_FORMAT_GIF, "MOSAICO", &job) == APP_SHARE_MEDIA_OK) {
    float progress;
    while (!app_share_media_job_step(job, &progress)) {
    }
    uint8_t *data;
    size_t size;
    if (app_share_media_job_take(job, &data, &size) == APP_SHARE_MEDIA_OK) {
        /* ... use the file, then free(data) */
    }
    app_share_media_job_destroy(&job);
}
```

A job owns a private `app_game` instance with a fixed seed, so the same name
always gives the same file, and a 480x480 8-colour canvas (`media_canvas.c`,
the screen's palette). `media_gif.c` is a GIF89a LZW writer, `media_png.c` a
palette PNG with a small run-length deflate. Each step does one GIF frame or
15 PNG ticks; the caller decides where it runs (the board uses a worker task).
Large buffers use `malloc`, which the board places in PSRAM. A failed allocation
is reported by `take` as `APP_SHARE_MEDIA_NO_MEMORY`.
