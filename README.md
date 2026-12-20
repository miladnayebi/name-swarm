# Name Swarm

Write a name and watch about 3000 drifting particles fly together to spell it.
White and orange dots on a black screen, in the dot-matrix style of the other
Mosaico apps. The confirmed design is the interactive prototype
[`docs/design/name-swarm-prototype.html`](docs/design/name-swarm-prototype.html);
simulator frames are in [`docs/design/name-swarm-sim.png`](docs/design/name-swarm-sim.png).

**Platform:** a toy for **ESP-Mosaico**, a round-screen device built on Espressif's
**ESP32-S31** chip, played on its touch screen; it also uses the BMI270
accelerometer.

| Screen | Input | Effect |
| --- | --- | --- |
| Idle | Tap | Particles drift in a slow swirl; a tap opens the keyboard. |
| Keyboard | Keys | A-Z, space and backspace, up to 20 characters; OK shows the name. |
| Name | Drag | Particles part around the finger and flow back. |
| Name | Tap or shake | The name bursts and re-forms. |
| Name | Hold 1 s | An orange ring of dots fills; the keyboard opens with the name. |
| Name | Share icon (bottom) | Opens sharing (below) as soon as it is touched. |
| Any | Tilt | Loose particles sway and the name leans while the board moves. |

### Sharing

The share icon under the name opens sharing, as confirmed in
[`docs/design/share-mockup.html`](docs/design/share-mockup.html):

- **GIF / PHOTO** picks the file: a 3 s looping GIF of the name forming
  (45 frames, about 350 KB, made in about 2 s on the board) or a PNG of the
  finished name (about 20 KB). Both are made off-screen from a fixed seed.
- **Wi-Fi:** the board joins the Wi-Fi saved in Vibe Mode and shows a QR code
  for `http://<board address>/`, a page with the picture and Save buttons.
  Any phone on the same network can open it. Without saved Wi-Fi it says so.
- **BLUETOOTH** lists nearby phones and computers that are visible (open the
  phone's Bluetooth settings), then pushes the file with Object Push. Pairing,
  when the phone asks for it, shows the same 6-digit code on both screens;
  accept it and then the file on the phone. Android, Windows and Linux can
  receive files this way; iPhones cannot.

Opening the Bluetooth screen turns Wi-Fi off and going back turns it on again.
Leaving the share screen turns Wi-Fi off, so the page is only reachable while
sharing is open.
Bluetooth starts on first use and stays initialized until the board restarts:
the ESP32-S31 controller in this ESP-IDF crashes if started a second time after
a shutdown. The particles live in PSRAM (about 5 ms of physics per frame) so
internal RAM holds both radios.

Each new name and each burst use the next arrival: **swarm** (fly in from where
they are), **rain** (fall in, left to right) and **vortex** (spin in). Names
longer than 7 characters with a space use two lines.

Letters come from DejaVu Sans Bold, baked into 1-bit masks by
`tools/gen_glyphs.py` (system Python with Pillow) into
`components/app_game/app_game_glyphs.c`; the engine has no TrueType renderer.

From the workspace root:

```sh
python mosaico.py game sim --project projects/name_swarm
python mosaico.py game sim --project projects/name_swarm --headless --frames 120
python mosaico.py game build --project projects/name_swarm
python mosaico.py iris system-update --project projects/name_swarm
```

Run `python mosaico.py recover` before first installation on a blank or unverified
device. New applications, changed layouts or external resources use
`iris system-update`. The immutable Vibe Mode partitions and OTA routing are
already configured; the engine starts Iris and accepts the image after its first
frame. USB High-Speed remains owned by Iris. Physical input/display behavior
still requires device validation after Host checks.

To add an Iris UART link, run from the generated project directory with ESP-IDF
activated:

```sh
idf.py -B build-uart -D SDKCONFIG_DEFAULTS=sdkconfig.uart.defaults build
```

For USB Serial/JTAG, replace `uart` with `usj` in the build directory and overlay
filename. The game CMake helper loads its base defaults before the selected
overlay. These optional overlays retain the default transports. UART uses the
UART0 console pins at 115200 baud. Separate build directories keep each generated
`sdkconfig` independent; changing defaults does not override an existing config.

- `components/app_game`: pure C model: screens and touch (`app_game.c`), particle
  physics (`app_game_swarm.c`), name layout (`app_game_text.c`) and letter masks.
- `components/app_game_runtime`: Engine input/lifecycle adapter, IMU axis mapping,
  drawing (`game_view.c`, `game_view_share.c`, `dot_draw.c`), the share service
  (`share_service.c`) and JSON.
- `components/app_share_media`: pure C GIF and PNG encoders that record the name
  forming with a private model instance.
- `components/app_share_port`: platform side of sharing. Board: Wi-Fi, web page
  and QR (`share_wifi_idf.c`), Bluetooth (`share_bt_idf.c` with `obex.c`) and
  the media worker task. Simulator: `share_port_host.c` fakes the network and
  three devices (one receives, one declines, one cannot receive files).
- `tests/*.json`: Host replays (typing a name; two words with burst, shake and
  hold; dragging and tilting; sharing over Wi-Fi, Bluetooth sent and declined).
- `tests/host/run_share_tests.sh`: host C tests of the sharing screens, the OBEX
  framing and the encoders (the GIF/PNG are decoded with Pillow).
- `components/app_game_runtime/private/game_config.h`: identity, pixel dimensions
  and tick frequency; never included by another component.
- `main/game_entry.c`: selects the adapter for the unchanged Engine module ABI.
- `game.sim.json`: explicit list of the same sources used by the Host module.

Dependencies flow `main -> app_game_runtime -> app_share_port -> app_share_media -> app_game`, with the Engine as a
platform dependency of the runtime. The model never depends on its caller or on
rendering. Public headers live under each component's `include/`; internal state
and configuration stay private. Component READMEs document contracts and usage.

Keep new application components cohesive and prefixed `app_`; keep dependencies
acyclic and entry points limited to composition/startup. Exchange handles and
value snapshots, never extern business globals or private structures. Keep public
API comments within three lines; put detailed contracts in the component README
and document units/ranges beside fields. Add an
abstraction only when a concrete independent responsibility requires it.
Third-party code retains upstream names. Pins and workspace overrides live in
`main/idf_component.yml` and the root CMake configuration. Apply local patches in
a dedicated dependency checkout selected by `override_path`; never edit
`managed_components/` in place. The prefix hook checks naming;
code review and behavior tests establish architectural and API correctness.

Git, editor and hook entry files stay at the root; format rules, project policy
and hook setup instructions live in `tools/quality/`.

Host state exposes `phase` (`idle`, `keyboard`, `name`, `share`, `bluetooth`),
`typed`, `name`, `anim`, `particles`, `homed` (particles in the name), `settled`
(within 2 px of their place), `hold` (0..1), `bursts`, `shakes`, `imu`, `share`
(format, media progress, Wi-Fi and Bluetooth stage, device count) and
`state_hash`. In the browser
simulator, **F** stands in for a shake; replay `imu` events carry raw sensor axes
like the Board does:

```sh
python mosaico.py game sim --project projects/name_swarm --headless --frames 352 \
    --scenario projects/name_swarm/tests/two_words_burst_hold.json
```

Host needs a C compiler and Pillow, and uses the same C renderer as firmware.
Firmware needs the pinned workspace ESP-IDF and initialized BSP and utils.
The CLI downloads the pinned Engine tools and Registry runtime on demand, and
prepares missing Board Manager code before compiling; no manual `idf.py bmgr`
step is needed. Existing product Board configurations are checked and preserved.
Before using any other Raylib API, check the engine's supported public headers.
