# app_game

Pure C model of Name Swarm: the idle/keyboard/name screens, touch gestures,
shake detection, the key table, name layout and the particle swarm. No Engine,
RTOS, display or other application dependency.

| File | Responsibility |
| --- | --- |
| `app_game.c` | Screens, tap/drag/hold gestures, keyboard text, shake detection |
| `app_game_share.c` | Sharing screens: button and device-row layout, taps, request queue |
| `app_game_swarm.c` | Particle arrays and physics (two substeps per 30 Hz tick) |
| `app_game_text.c` | One- or two-line layout of a name and the ink test |
| `app_game_glyphs.c` | Generated A-Z masks; regenerate with `tools/gen_glyphs.py` |

```c
app_game_handle_t game = NULL;
const app_game_config_t config = {.width = 480, .height = 480}; /* 3000 particles */
if (app_game_create(&config, &game) == APP_GAME_OK) {
    app_game_set_pointer(game, 240, 240, true);
    app_game_set_pointer(game, 240, 240, false);   /* tap: keyboard opens */
    app_game_update(game);                          /* one 1/30 s tick */
    app_game_particles_t particles = app_game_particles(game);
    (void)particles;
    app_game_destroy(&game);
}
```

The creator owns the handle and serializes every call on one loop; no locks.
Create allocates one block for the particles (about 27 bytes each plus a small
flow grid, ~83 KB for 3000) through the optional `alloc`/`release` hooks, which
must be given together; create reports invalid arguments or allocation failure
and leaves nothing allocated. Other calls do bounded in-memory work.
`app_game_particles()` returns arrays borrowed until the next update or destroy.
The key table from `app_game_keys()` is constant and shared with the view.

Timing assumes `APP_GAME_TICK_HZ` (30): a tap is a press and release within
0.3 s that moves under 10 px; a hold is 1 s without moving. Keys act on press.
Accelerometer samples are in g on screen axes. A jolt over 0.85 g from the
smoothed reading is a shake (0.5 s cooldown). Tilt acts on the difference from a
slow (~1 s) baseline, so a board standing upright does not pull particles down.
A fixed default seed keeps Host replays repeatable.

Sharing: the model decides what taps on the sharing screens mean, but does no
work itself. Taps queue requests (`app_game_take_command()`: make media, start
Wi-Fi, scan, send to row N, cancel, close; up to 8, oldest dropped first) and the
caller reports progress with `app_game_set_share_status()`, which the snapshot
carries. `app_game_button_rect()`/`app_game_device_rect()` give the layout the
view draws. `app_game_present_name()` resets an instance and forms a name
directly; the media encoder uses it on a second, private instance.
