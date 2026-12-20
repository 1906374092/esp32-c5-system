#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
testdir=$(mktemp -d "${TMPDIR:-/tmp}/qiguang-media.XXXXXX")
trap 'rm -f "$testdir/pixels"; rmdir "$testdir"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Wpedantic -Werror -I main "$@" \
    tests/test_media_pixels.c -o "$testdir/pixels"
"$testdir/pixels"
