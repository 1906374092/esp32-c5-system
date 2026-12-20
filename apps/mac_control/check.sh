#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f "$tmp/control"; rmdir "$tmp"' EXIT
cc -Wall -Wextra -Werror -std=c11 -DQG_REQUIRE_CONTROL=1 -I../../sdk -I../../main \
   -fsanitize=address,undefined -fno-sanitize-recover=all control.c test.c -o "$tmp/control"
"$tmp/control"
