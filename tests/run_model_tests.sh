#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
testdir=$(mktemp -d "${TMPDIR:-/tmp}/qiguang-model.XXXXXX")
trap 'rm -f "$testdir/model" "$testdir/duplicate.log"; rmdir "$testdir"' EXIT
build_model() {
    "${CC:-cc}" -std=c11 -Wall -Wextra -Wpedantic -Werror -I main "$@" \
        main/shell_model.c tests/test_shell_model.c -o "$testdir/model"
}
build_model
"$testdir/model"
build_model '-DSHELL_EXTRA_APPS(X)=X(9,"环境",true)'
"$testdir/model"
if build_model '-DSHELL_EXTRA_APPS(X)=X(APP_AI,"重复",false)' 2>"$testdir/duplicate.log"; then
    echo "Duplicate app ID was accepted" >&2
    exit 1
fi
grep -iq 'duplicate case' "$testdir/duplicate.log"
echo "Duplicate ID rejected at compile time"
