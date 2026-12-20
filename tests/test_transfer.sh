#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
json_dir="${IDF_PATH:-../../work/esp-idf-v5.5.5}/components/json/cJSON"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/qg-transfer.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=gnu11 -Wno-deprecated-declarations "$@" -c "$json_dir/cJSON.c" -o "$tmp/json.o"
"${CC:-cc}" -std=gnu11 -I tests/test_transfer_mock -I "$json_dir" -Wall -Wextra -Werror "$@" \
    tests/test_transfer.c "$tmp/json.o" -lm -o "$tmp/check"
(cd "$tmp" && ./check)
