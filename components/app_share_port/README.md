# app_share_port

Platform side of sharing, behind `include/share_port.h`. One process-wide
instance, called only from the game loop. `share_blob_t` is a finished file with
an atomic reference count so the game loop, web server and Bluetooth sender can
each hold it.

| Build | Files |
| --- | --- |
| Board (CMake) | `share_port_idf.c` (keeps the radios apart), `share_wifi_idf.c`, `share_bt_idf.c`, `obex.c`, `share_media_idf.c`, `share_blob.c` |
| Simulator (`game.sim.json`) | `share_port_host.c`, `share_blob.c` |

**Wi-Fi** joins the network saved in Vibe Mode (`mosaico_shared_get`), never
stores it in NVS, retries every 5 s and reports "not found" after 4 failed
tries. `esp_http_server` serves `/` (picture and Save buttons), `/name.gif` and
`/name.png` (`?dl=1` downloads). The QR code (`espressif/qrcode`) encodes
`http://<address>/`.

**Bluetooth** (Classic, Bluedroid) runs on its own worker task: discovery keeps
up to 4 phones/computers by Class of Device; sending looks up the Object Push
channel (SDP UUID 0x1105), opens RFCOMM through SPP and pushes the file with
OBEX (`obex.c`, host-tested). The board answers yes to numeric comparison and
shows the code; the person accepts on the phone. Bonds live in the default NVS
partition.

The web page is served only while the share screen is open: closing it turns
Wi-Fi off (the files stay cached) and opening it again reconnects.

Bluetooth starts on first use and then stays up for the rest of the boot,
quiet (no discovery, no link, not discoverable) between uses. In this ESP-IDF
the S31 controller crashes on a second `esp_bt_controller_init()` after a
deinit, so it is never shut down. Wi-Fi is turned off while the Bluetooth screen
is open (for transfer speed) and comes back when it closes. The particle block,
media worker and web server stacks are in PSRAM, which leaves room in internal
RAM for both radios.

The simulator port fakes Wi-Fi (a sample QR pattern) and three devices: row 0
pairs and receives, row 1 declines, row 2 cannot receive files.
