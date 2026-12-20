#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
json_dir="${IDF_PATH:-../../work/esp-idf-v5.5.5}/components/json/cJSON"
if [ ! -f "$json_dir/cJSON.c" ]; then
    echo "Set IDF_PATH to ESP-IDF v5.5.5, including the cJSON submodule." >&2
    exit 1
fi
testdir=$(mktemp -d "${TMPDIR:-/tmp}/qiguang-net.XXXXXX")
trap 'rm -f "$testdir/cJSON.o" "$testdir/net" "$testdir/dns"; rmdir "$testdir"' EXIT
"${CC:-cc}" -std=gnu11 -Wno-deprecated-declarations "$@" -c "$json_dir/cJSON.c" -o "$testdir/cJSON.o"
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -I main -I "$json_dir" "$@" \
    tests/test_net.c "$testdir/cJSON.o" -lm -o "$testdir/net"
"$testdir/net"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I main "$@" tests/test_portal_dns.c -o "$testdir/dns"
"$testdir/dns"
