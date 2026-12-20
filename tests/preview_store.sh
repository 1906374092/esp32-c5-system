#!/bin/sh
# Exercise the real LVGL routes with local fixtures. No microphone or network.
set -eu
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="$(printenv PREVIEW_BUILD || echo ../../work/m6-preview)"
make -j 4 -f tests/preview.mk all
run() { QG_DEMO=1 "$PREVIEW_BUILD/preview" "$@" >/dev/null; }
run 34,298 page:library 331,27 page:manage 444,24 wait:2750 \
    drag:390,177,118,176 page:manage drag:85,160,277,160 page:manage \
    343,26 206,89 wait:240 installed:9 page:detail 152,191 page:replace \
    51,101 page:manage wait:2800 240,305 page:home 50,220 page:card 411,255 page:card \
    drag:375,155,83,156 page:card 240,305 page:home 429,220 231,245 page:storage \
    350,255 wait:360 240,305 page:home 50,220 page:card 240,305 long:50,220 \
    315,242 page:uninstall 350,253 wait:240 installed:9 page:uninstall
run 202,220 page:focus 340,166 240,307 page:home long:202,220 page:detail \
    315,242 page:uninstall 100,252 page:detail installed:3 315,242 350,253 wait:240 \
    page:manage absent:3 210,85 wait:240 installed:3 page:detail \
    152,191 page:manage wait:2800 240,305 202,226 page:focus
run long:425,226 page:detail 315,242 page:detail installed:6
run --portrait 34,458 page:library 182,27 page:manage 241,73 265,135 installed:9 page:detail \
    170,300 page:uninstall 248,418 page:manage absent:9 265,135 installed:9 page:detail
QG_FULL_LIBRARY=1 run 34,298 page:library 315,254 315,254 315,254 60,98 page:card 240,306 \
    34,298 page:library 331,27 page:manage 437,259 437,259 437,259 437,259 437,259 209,83 page:card
QG_FULL_LIBRARY=1 run --portrait 34,458 page:library 231,418 231,418 58,252 page:card
echo 'PASS: market, install, replacement, offline card, protected settings, cancel, remove and reinstall'
# qg_voice_state_t listening=3, speaking=5, paused=6, idle=0.
run 50,220 page:xiaozhi 330,224 wait:4300 phase:5 turn:1 wait:3400 phase:3 \
    wait:3300 phase:5 turn:2 337,238 wait:850 phase:3 270,238 wait:240 phase:6 \
    270,238 wait:850 phase:3 384,26 wait:260 phase:6 240,253 wait:850 phase:3 \
    419,238 wait:240 phase:0 240,305 page:home
run --portrait 58,280 page:xiaozhi 160,371 wait:1100 phase:3 95,371 wait:240 phase:6 \
    95,371 wait:900 phase:3 222,371 wait:240 phase:0 160,458 page:home
run 124,220 page:weather 103,167 242,242 420,167 437,237 90,26 page:portal 24,25 page:weather
run --portrait 160,280 page:weather 103,241 160,351 251,241 270,406 page:weather
echo 'PASS: two turns from one tap, interruption, pause, history, end, weather tabs and city settings'
