#!/bin/sh
# Compare the actual RGB565 output with and without cached navigation.
set -eu
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/m9-preview}"
make -j 4 -f tests/preview.mk all
p="$PREVIEW_BUILD/preview"
export QG_DEMO=1
d=$(mktemp -d)
trap 'rm -f "$d"/*.png; rmdir "$d"' EXIT
"$p" save:"$d"/home.png 34,298 page:library save:"$d"/all.png \
    240,305 page:home save:"$d"/home2.png 34,298 page:library save:"$d"/all2.png \
    240,305 page:home wait:65000 save:"$d"/minute.png >/dev/null
cmp "$d"/home.png "$d"/home2.png
cmp "$d"/all.png "$d"/all2.png
if cmp -s "$d"/home.png "$d"/minute.png; then echo "stale clock"; exit 1; fi
"$p" 202,226 240,305 427,224 240,305 440,298 page:tasks save:"$d"/start.png \
    down:230,161 down:122,161 save:"$d"/moving.png down:194,161 up:194,161 page:tasks \
    drag:230,161,48,161 224,143 page:focus 240,305 440,298 page:tasks \
    drag:225,161,225,55 page:tasks 224,143 page:settings >/dev/null
if cmp -s "$d"/start.png "$d"/moving.png; then echo "no motion"; exit 1; fi
"$p" --portrait 268,280 page:focus 160,465 page:home 268,367 page:settings \
    160,465 281,455 page:tasks drag:230,210,48,210 160,222 page:focus >/dev/null
echo "PASS: cached home and grid pixels, clock tick, moving cards, restore and swipe to close"

"$p" 75,45 page:clock 35,23 page:home 83,82 page:agenda 240,299 page:home \
    34,298 page:library 426,23 page:arrange 48,97 121,97 419,22 page:home wait:2700 \
    45,224 page:agenda 240,305 page:home >/dev/null
"$p" --portrait 164,70 page:clock 160,460 page:home 160,146 page:weather 160,465 page:home \
    33,456 page:library 275,22 page:arrange 58,84 26,19 page:library 160,462 page:home 58,284 page:xiaozhi >/dev/null
"$p" 203,223 240,305 428,221 240,305 125,222 240,305 437,304 page:tasks \
    drag:135,158,264,158 240,145 page:focus >/dev/null
echo "PASS: clock, day, weather, desktop editing, cancellation and wrap-around tasks"
