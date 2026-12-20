#!/bin/sh
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d "${TMPDIR:-/tmp}/qg-dashboard.XXXXXXXX")
trap 'rm -f "$out/mac.o" "$out/codex.o" "$out/check"; rmdir "$out"' EXIT
build() { "${CC:-cc}" -I../../sdk -std=c11 -Wall -Wextra -Werror -DQG_REQUIRE_PULSE -DQG_REQUIRE_SERVICES "$@"; }
build -Dqg_app=test_mac -c mac.c -o "$out/mac.o"
build -Dqg_app=test_codex -c codex.c -o "$out/codex.o"
build test.c "$out/mac.o" "$out/codex.o" -o "$out/check"
"$out/check"
