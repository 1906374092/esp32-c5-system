#!/bin/sh
# Exercise the same renderer, timer and pointer paths used on the board.
set -eu
cd "$(dirname "$0")/.."
export QG_CONTROL_MOCK=1 QG_DEMO=1 QG_WIDGET_PREVIEW=1
if [ -z "${QG_WIDGET_EXE:-}" ]; then
    export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/m19-preview}"
    make -j 4 -f tests/preview.mk all
    p="$PREVIEW_BUILD/preview"
else
    p="$QG_WIDGET_EXE"
fi
d=$(mktemp -d)
trap 'rm -f "$d"/*.png "$d"/model; rmdir "$d"' EXIT
cc -std=c11 -Wall -Wextra -Werror tests/test_widget_layout.c -o "$d/model"
"$d/model"
different(){
    if cmp -s "$1" "$2"; then echo "Expected different images: $1 $2" >&2; exit 1; fi
}

# A fast horizontal swipe must not be interpreted as a long press or launch.
"$p" wait:400 save:"$d/day.png" drag:355,119,90,119 save:"$d/dev.png" \
    drag:350,120,65,115 save:"$d/life.png" drag:90,109,320,107 \
    drag:90,104,381,105 save:"$d/back.png" 34,298 page:library \
    240,305 page:home save:"$d/hot.png" >/dev/null
different "$d/day.png" "$d/dev.png"
different "$d/dev.png" "$d/life.png"
cmp "$d/day.png" "$d/back.png"
cmp "$d/day.png" "$d/hot.png"

# Long press, full page, shrink, add Codex, save, and restore from RGB565 cache.
"$p" wait:400 long:115,110 240,20 321,207 58,217 460,22 \
    save:"$d/added.png" 30,299 page:library 240,301 page:home save:"$d/restored.png" \
    450,22 420,274 30,18 save:"$d/cancel.png" >/dev/null
different "$d/day.png" "$d/added.png"
cmp "$d/added.png" "$d/restored.png"
cmp "$d/added.png" "$d/cancel.png"

# Verify that both the image and hit map follow a drag across slots.
"$p" wait:400 long:115,110 drag:319,185,419,185 449,19 \
    save:"$d/drag.png" 300,171 page:focus 240,299 page:home \
    save:"$d/again.png" >/dev/null
different "$d/day.png" "$d/drag.png"
cmp "$d/drag.png" "$d/again.png"

# Portrait uses 2x4 instead of 4x2. The two-step exchange works without dragging.
"$p" --portrait wait:400 long:235,366 174,434 80,360 284,21 73,360 page:focus \
    160,458 page:home 146,113 page:weather >/dev/null
# The top bar returns to the current desktop, and a swap prompt leaves every target exposed.
"$p" 50,20 page:clock 23,18 page:home long:417,182 263,271 295,147 451,20 303,176 page:focus >/dev/null
echo "PASS M17: swipe, shrink, add, apply, cancel, cached pixels, drag, exchange and portrait"
