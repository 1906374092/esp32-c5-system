#!/bin/sh
# Use the production UI with mock storage, voice, media and Mac data.
set -eu
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/preview-build}"
make -j4 -f tests/preview.mk all
for t in buttons button_prefs; do
    cc -std=c11 -Wall -Wextra -Werror -Imain "tests/test_$t.c" -o "$PREVIEW_BUILD/test_$t"
    "$PREVIEW_BUILD/test_$t"
done
export QG_CONTROL_MOCK=1 QG_DEMO=1 QG_LINK_PREVIEW=1
run(){ "$PREVIEW_BUILD/preview" "$@" >/dev/null; }
# PWR short, PWR double, BOOT short, BOOT double, BOOT hold = 1..5.
run key:1 lit:0 key:3 lit:1 page:home key:2 page:standby key:3 page:standby \
    key:2 page:home key:4 page:tasks key:3 page:home
run 202,226 page:focus key:3 timer:1 key:3 timer:2
run 280,224 page:music key:3 music:1 key:3 music:0
run key:5 page:xiaozhi wait:4100 phase:5 key:3 wait:850 phase:3 key:5 wait:450 phase:0
run 34,298 124,192 page:album key:3 page:photo key:3 page:photo
run 34,298 48,192 page:camera key:3 wait:450 page:camera
run 429,220 164,24 381,25 page:button-test key:1 key:2 key:3 key:4 key:5 lit:1 \
    page:button-test 423,19 22,22 page:buttons 450,24 page:button-options \
    220,98 50,203 226,278 page:button-reset 354,273 page:buttons key:3 page:home
run 429,220 164,24 354,144 298,244 page:button-app 444,20 54,134 page:buttons \
    key:3 page:native value:CONTROL key:4 page:tasks unloaded key:3 page:native value:CONTROL
run --portrait 258,403 122,22 page:buttons 222,23 page:button-test key:1 key:2 \
    key:3 key:4 key:5 lit:1 page:button-test 25,23 25,23 page:settings
QG_WIDGET_PREVIEW=1 run wait:400 54,255 page:native value:CONTROL key:4 page:tasks \
    unloaded 239,140 page:native value:CONTROL key:3 page:home unloaded
QG_WIDGET_PREVIEW=1 QG_UNINSTALLED=1 run wait:400 absent:15 64,255 page:standby unloaded
QG_UNINSTALLED=1 run 34,298 329,27 page:manage 343,26 435,80 installed:15 page:detail \
    240,245 page:uninstall 340,250 absent:15 page:manage 434,80 installed:15 page:detail
echo 'PASS: five gestures, contextual actions, settings, capture, shortcut, task resume and reinstall'
