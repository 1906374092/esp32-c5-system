#!/bin/sh
# Pass a signed v2 service demo. Optionally add a signed newer version and a different v2.
set -eu
cd "$(dirname "$0")/.."
test "$#" = 1 || test "$#" = 3 || { echo "Usage: tests/test_deploy.sh VERSION2 [NEWER OTHER_VERSION2]" >&2; exit 2; }
elf="${ELF_DIR:-$PWD/components/elf_loader}"
idf="${IDF_PATH:-$PWD/../../work/esp-idf-v5.5.5}"
mbed="$idf/components/mbedtls/mbedtls"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
if test -z "${MBEDCRYPTO_A:-}"; then
    cmake -S "$mbed" -B "$temp/mbed" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
        -DMBEDTLS_FATAL_WARNINGS=OFF -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build "$temp/mbed" --target mbedcrypto -j 4 >/dev/null
    MBEDCRYPTO_A="$temp/mbed/library/libmbedcrypto.a"
fi
printf '#define EXT_RAM_BSS_ATTR\n' > "$temp/esp_attr.h"
cat >"$temp/esp_heap_caps.h" <<'EOF'
#include <stdlib.h>
#define heap_caps_malloc(n, caps) malloc(n)
#define heap_caps_free free
EOF
cat >"$temp/esp_timer.h" <<'EOF'
#include <stdint.h>
static inline int64_t esp_timer_get_time(void) {return 0;}
EOF
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined \
    -fno-sanitize-recover=all -DESP_PLATFORM=1 -DCONFIG_IDF_TARGET_ARCH_RISCV=1 -I"$temp" -Isdk -Imain \
    -I"$elf/tests/host/include" -I"$elf/include" -I"$mbed/include" \
    tests/test_deploy.c main/qg_native.c main/qg_packages.c main/qg_deploy.c \
    "$elf/src/esp_elf_validate.c" "$MBEDCRYPTO_A" -o "$temp/deploy"
"$temp/deploy" "$temp" "$@"
