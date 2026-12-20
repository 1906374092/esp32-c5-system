#!/bin/sh
# Run after building one SDK .qapp. Host Mbed TLS uses the ESP-IDF checkout.
set -eu
cd "$(dirname "$0")/.."
test "$#" -ge 1 || { echo "Usage: tests/run_native_tests.sh path/to/11.qapp [...]" >&2; exit 2; }
root="$PWD"
elf="$root/components/elf_loader"
test -d "$elf" || elf="$root/../../work/c5-elf-study/elf_loader"
if test -n "${ELF_DIR:-}"; then elf="$ELF_DIR"; fi
idf="$root/../../work/esp-idf-v5.5.5"
if test -n "${IDF_PATH:-}"; then idf="$IDF_PATH"; fi
mbed="$idf/components/mbedtls/mbedtls"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if test -z "${MBEDCRYPTO_A:-}"; then
    cmake -S "$mbed" -B "$tmp/mbed" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
        -DMBEDTLS_FATAL_WARNINGS=OFF -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build "$tmp/mbed" --target mbedcrypto -j 4 >/dev/null
    MBEDCRYPTO_A="$tmp/mbed/library/libmbedcrypto.a"
fi
printf '#define EXT_RAM_BSS_ATTR\n' > "$tmp/esp_attr.h"
cat >"$tmp/esp_heap_caps.h"  <<'EOF'
#include <stdlib.h>
#define heap_caps_malloc(n, caps) malloc(n)
#define heap_caps_free free
EOF
cat >"$tmp/esp_timer.h" <<'EOF'
#include <stdint.h>
static inline int64_t esp_timer_get_time(void) {return 0;}
EOF
compiler=cc
if test -n "${CC:-}"; then compiler="$CC"; fi
"$compiler" -std=gnu11 -Wall -Werror -Wextra -UNDEBUG -fsanitize=address,undefined \
    -fno-sanitize-recover=all -DESP_PLATFORM=1 -DQG_HOST_SERVICES=1 -DQG_HOST_PULSE=1 \
    -DCONFIG_IDF_TARGET_ARCH_RISCV=1 -I"$tmp" -Isdk -Imain \
    -I"$elf/tests/host/include" -I"$elf/include" -I"$mbed/include" \
    tests/test_native.c main/qg_native.c main/qg_packages.c "$elf/src/esp_elf_validate.c" \
    "$MBEDCRYPTO_A" -o "$tmp/native"
for package do
    "$tmp/native" "$package" "$tmp/altered.qapp" "$tmp"
done
