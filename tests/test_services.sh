#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=gnu11 -O1 -I sdk -I main -Wall -Wextra -Werror "$@" -UNDEBUG \
    tests/test_services.c -o "$tmp/check"
(cd "$tmp" && ./check)
