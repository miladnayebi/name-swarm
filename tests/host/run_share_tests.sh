#!/bin/sh
# Host tests for sharing: the sharing screens, the OBEX framing, then the
# share-media encoders, which write name.gif/name.png to $1 (default:
# build-host/share) for a Pillow decode check. $2 picks the name (default MOSAICO).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root="$here/../.."
out=${1:-"$root/build-host/share"}
mkdir -p "$out"
sanitize="-std=c11 -O1 -g -Wall -Wextra -fsanitize=address,undefined"

cc $sanitize -o "$out/share_flow_test" "$here/share_flow_test.c" "$root"/components/app_game/app_game*.c -lm
"$out/share_flow_test"

cc $sanitize -o "$out/obex_test" "$here/obex_test.c" "$root/components/app_share_port/obex.c"
"$out/obex_test"

cc -std=c11 -O2 -Wall -Wextra -o "$out/media_test" "$here/media_test.c" \
    "$root"/components/app_share_media/*.c "$root"/components/app_game/app_game*.c -lm
"$out/media_test" "$out" "${2:-MOSAICO}"
python3 - "$out" <<'PY'
import sys
from PIL import Image
out = sys.argv[1]
gif = Image.open(f"{out}/name.gif")
print("gif", gif.size, "frames", gif.n_frames, "loop", gif.info.get("loop"))
for i in range(gif.n_frames):
    gif.seek(i); gif.convert("RGB")   # decodes every frame
png = Image.open(f"{out}/name.png"); png.load()
print("png", png.size, png.mode)
PY
