#!/bin/sh
# Test the host widget ABI, state and package routes using the same calculator.
# Device benchmark separately exercises loading/activation on the actual C5.
set -eu
cd "$(dirname "$0")/.."
: "${PREVIEW_BUILD:=../../work/m6-preview}"
make -j 6 -f tests/preview.mk PREVIEW_BUILD="$PREVIEW_BUILD" all
export QG_NATIVE_PREVIEW=1 QG_DEMO=1
run(){ "$PREVIEW_BUILD/preview" "$@" > /dev/null; }
run 34,298 59,97 page:native value:0 221,190 293,190 437,190 365,190 221,136 437,243 \
    value:46 240,305 page:home unloaded 440,298 page:tasks 223,138 page:native value:46 \
    440,299 page:tasks unloaded drag:225,161,225,55 page:tasks 240,305 page:home \
    34,298 page:library 199,188 page:native value:0 220,83 440,32 250,242 440,242 value:不能除以零
run --portrait 34,458 page:library 58,110 page:native 46,346 268,347 120,347 265,402 value:3 \
    33,24 page:library unloaded
QG_UNINSTALLED=1 run 34,298 329,27 page:manage 343,26 435,80 installed:11 page:detail \
    240,245 page:uninstall 340,250 absent:11 page:manage 434,80 installed:11 page:detail
unset QG_UNINSTALLED
run 34,298 327,27 page:manage 435,252 214,145 page:uninstall 65,251 page:manage \
    214,145 page:uninstall 365,253 wait:240 absent:11 page:manage 432,82 installed:11 page:detail
QG_LAUNCH_FAIL=1 run 34,298 59,97 page:library unloaded 240,305 page:home
echo "PASS: native calculator, resume, release, portrait, install, remove, reinstall and failed launch"
