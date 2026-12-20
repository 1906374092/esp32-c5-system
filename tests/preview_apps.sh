#!/bin/sh
# LVGL + host-only service fixtures. No USB, credentials, SD files or network.
set -eu
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/m6-preview}"
make -j "${JOBS:-4}" -f tests/preview.mk all
run_preview() { "$PREVIEW_BUILD/preview" "$@" >/dev/null; }
export QG_DEMO=0
unset QG_SETUP_TEST
run_preview 50,220 page:xiaozhi 350,251 page:portal 35,29 page:xiaozhi 240,303 page:home
run_preview 429,220 page:settings 70,88 page:wifi 110,253 wait:1600 242,257 361,253 page:portal 35,29 page:wifi 35,29 page:settings
scratch=$(mktemp -d "$PREVIEW_BUILD/portal.XXXXXX")
trap 'rm -f "$scratch"/*.png; rmdir "$scratch"' EXIT
different() {
    if cmp -s "$scratch/$1.png" "$scratch/$2.png"; then
        echo "Expected different setup screens: $1 and $2" >&2
        exit 1
    fi
}
run_preview 429,220 70,88 361,253 wait:200 save:"$scratch/hotspot.png" \
    112,150 save:"$scratch/url.png" 410,250 save:"$scratch/restored.png" \
    wait:600200 page:portal save:"$scratch/expired.png" 360,252 wait:250 save:"$scratch/reopened.png" \
    280,250 page:wifi 35,29 page:settings
different hotspot url
cmp "$scratch/hotspot.png" "$scratch/restored.png"
different hotspot expired
different expired reopened
different hotspot reopened
export QG_SETUP_TEST=retry
run_preview 50,220 350,251 wait:200 410,250 wait:600 save:"$scratch/preselected.png"
run_preview 50,220 350,251 wait:1000 save:"$scratch/joined.png" \
    wait:1000 save:"$scratch/connecting.png" wait:1000 save:"$scratch/failed.png" \
    wait:1000 save:"$scratch/retrying.png" wait:1000 save:"$scratch/success.png" \
    wait:1000 save:"$scratch/closed.png" 240,250 page:xiaozhi
cmp "$scratch/preselected.png" "$scratch/joined.png"
different joined connecting
different connecting failed
cmp "$scratch/connecting.png" "$scratch/retrying.png"
different failed success
# The result stays on screen as the hotspot label changes to the Wi-Fi glyph.
# preview.c emits one IDAT chunk of unfiltered RGB scanlines.
different success closed
python3 - "$scratch/success.png" "$scratch/closed.png" <<'PY'
import pathlib, sys, zlib
def without_radio(path):
    png = pathlib.Path(path).read_bytes()
    pixels = bytearray(zlib.decompress(png[png.index(b'IDAT') + 4:]))
    stride = 1 + 480 * 3
    assert len(pixels) == 320 * stride
    for y in range(12, 38):
        start = y * stride + 1 + 333 * 3
        pixels[start:start + 64 * 3] = bytes(64 * 3)
    return pixels
assert without_radio(sys.argv[1]) == without_radio(sys.argv[2])
PY
export QG_SETUP_TEST=unsaved
run_preview --portrait 258,403 56,100 225,415 wait:5000 page:portal save:"$scratch/unsaved.png" \
    230,415 save:"$scratch/other-code.png" 75,415 page:wifi 35,29 page:settings
different unsaved other-code
unset QG_SETUP_TEST
echo 'PASS: setup QR toggle, expiry, new credentials, retry, save failure and completion'
run_preview 427,224 234,247 page:storage 350,252 wait:400 350,252 wait:400 30,26 page:settings
run_preview 427,224 71,247 page:manage 225,28 225,28 33,28 page:settings
export QG_DEMO=1
run_preview 425,224 230,97 page:bluetooth 241,255 wait:1400 133,163 page:peer 352,251 wait:300 351,252 30,26 page:bluetooth
run_preview 425,224 73,153 page:walls 344,93 page:crop 235,256 389,251 page:home
run_preview 34,298 page:library 48,192 page:camera 417,256 418,180 wait:260 415,95 page:photo \
    drag:351,146,150,146 239,253 page:crop 236,256 wait:220 389,251 wait:420 page:home
run_preview 34,298 page:library 124,192 page:album 381,255 131,95 page:photo 392,249 page:delete 125,251 page:photo \
    392,249 page:delete 335,248 page:album 233,257 page:camera 240,304 page:home
run_preview 280,224 page:music 340,238 drag:245,144,411,144 240,307 page:home 50,220 page:xiaozhi 330,224 wait:1700 \
    240,303 page:home 87,80 page:agenda 252,86 240,247 page:portal
run_preview --portrait 258,403 page:settings 56,100 page:wifi 225,415 page:portal 158,469 page:home \
    160,280 page:weather 160,417 page:weather 162,462 34,458 page:library 56,284 page:camera 160,395 61,390 page:photo
export QG_DEMO=1
run_preview 429,220 page:settings 70,88 page:wifi 230,130 wait:400 page:remote 35,29 page:wifi 35,29 page:settings
run_preview --portrait 258,403 page:settings 56,100 page:wifi 135,154 wait:360 page:remote 160,470 page:home
echo 'PASS: landscape and portrait app routes, local setup, BLE, audio, photos, storage and wallpapers'
