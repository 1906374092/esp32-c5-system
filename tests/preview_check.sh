#!/bin/sh
# Exercise the firmware's real hit targets and UI lifecycle on the host.
set -eu
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/preview-build}"
make -j "${JOBS:-4}" -f tests/preview.mk all
preview="$PREVIEW_BUILD/preview"

trace=$("$preview" page:home 202,226 page:focus 340,166 240,307 page:home \
    427,224 page:settings 402,88 page:display 400,145 drag:152,470,152,110 page:tasks \
    drag:230,210,48,210 160,222 page:focus drag:160,470,160,240 page:tasks \
    drag:160,280,160,100 page:tasks 241,121 page:tasks)
echo "$trace" | grep -F 'focus  320x480  light=90  tasks=2  focus=1499'
echo "$trace" | grep -F 'tasks  320x480  light=90  tasks=0  focus=1500'

trace=$("$preview" wait:120100 204,229 page:home 204,229 page:focus)
echo "$trace" | grep -F 'home  480x320  light=0'
# At the same virtual minute, waking after a long sleep must redraw the clock.
scratch=$(mktemp -d "${TMPDIR:-/tmp}/qiguang-wake.XXXXXX")
trap 'rm -f "$scratch/awake.png" "$scratch/woke.png"; rmdir "$scratch"' EXIT
"$preview" wait:185000 224,116 page:home save:"$scratch/woke.png" >/dev/null
"$preview" wait:92000 224,116 wait:93000 page:home save:"$scratch/awake.png" >/dev/null
cmp "$scratch/awake.png" "$scratch/woke.png"
echo "PASS: wake fully refreshes the clock before the next minute"
trace=$("$preview" 202,220 265,105 340,167 240,307 wait:900050)
echo "$trace" | grep -F 'home  480x320  light=90  tasks=1  focus=0 '

"$preview" --portrait 268,280 page:focus >/dev/null
"$preview" 427,224 85,247 page:manage 40,29 406,241 page:device >/dev/null
"$preview" drag:372,104,165,105 page:library long:50,193 page:detail \
    152,191 page:replace 50,101 page:library wait:2700 240,306 page:home >/dev/null
"$preview" long:202,221 page:detail 316,188 page:home 258,156 202,220 page:focus >/dev/null
echo "PASS: rotation, timer, task cards, wake, app library and layout editing"

if [ "${1:-}" = --stress ]; then
    set --
    i=0
    while [ "$i" -lt 100 ]; do
        set -- "$@" 202,226 page:focus 340,166 240,307 427,224 page:settings \
            402,88 page:display 400,145 page:display 191,187 page:display 240,308 page:home \
            446,302 page:tasks drag:247,187,240,76 drag:247,187,240,76 240,307 page:home
        i=$((i + 1))
    done
    trace=$("$preview" "$@")
    echo "$trace" | tail -1 | grep -F 'home  480x320  light=90  tasks=0  focus=1500'
    echo "PASS: 100 consecutive open, rotate twice, close and return cycles"
fi
