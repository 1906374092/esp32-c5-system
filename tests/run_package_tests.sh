#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
testdir=$(mktemp -d "${TMPDIR:-/tmp}/qiguang-packs.XXXXXX")
trap 'rm -rf "$testdir"' EXIT
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -I main "$@" -UNDEBUG \
    tests/test_packages.c main/qg_packages.c main/shell_model.c -o "$testdir/packages"
(cd "$testdir" && ./packages)
