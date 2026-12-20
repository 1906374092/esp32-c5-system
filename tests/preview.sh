#!/bin/sh
# From the firmware root: tests/preview.sh save:home.png drag:230,300,230,100 save:tasks.png
set -eu
origin=$PWD
cd "$(dirname "$0")/.."
export PREVIEW_BUILD="${PREVIEW_BUILD:-../../work/preview-build}"
make -j "${JOBS:-4}" -f tests/preview.mk all
exe="$(cd "$PREVIEW_BUILD" && pwd)/preview"
cd "$origin"
exec "$exe" "$@"
