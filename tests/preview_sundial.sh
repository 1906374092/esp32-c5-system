#!/bin/sh
# Host fixtures never drive macOS or touch a real serial port.
set -eu
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/preview-build}"
make -j4 -f tests/preview.mk all
export QG_CONTROL_MOCK=1 QG_DEMO=1 QG_WIDGET_PREVIEW=1 QG_LINK_PREVIEW=1 QG_EXTERNAL_POWER=1
p="$PREVIEW_BUILD/preview"
"$p" wait:400 425,257 page:standby 445,294 page:idle-settings 24,25 page:standby \
  228,288 228,288 228,288 228,288 228,288 228,288 228,288 228,288 page:standby \
  234,310 page:home 55,252 page:native value:CONTROL 448,22 page:keys 60,100 414,147 349,256 \
  27,25 page:native value:CONTROL 240,300 page:home 330,256 page:clipboard 31,23 page:home \
  401,21 page:notices 32,21 page:home >/dev/null
"$p" --portrait wait:500 42,415 page:native value:CONTROL 100,22 160,458 page:home 280,413 page:standby \
  237,438 160,469 page:home >/dev/null
"$p" wait:121000 page:standby 240,310 page:home >/dev/null
cc -std=c11 -Wall -Wextra -Werror -Imain -Isdk tests/test_control_wire.c -o "$PREVIEW_BUILD/controls"
"$PREVIEW_BUILD/controls"
echo 'PASS M16/M18/M19: idle, eight scenes, settings, notifications, console, keys, clipboard, portrait'
