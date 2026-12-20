// Host-only test. Use real Mbed TLS plus Espressif's RISC-V validator.
// Don't execute target code on the host. Simulate the lifetime of its mapping.
#include "qg_native.h"
#include "qg_packages.h"
#include "esp_elf.h"
#include "private/elf_validate.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__asm__(".globl _binary_qg_dev_pub_der_start\n"
        "_binary_qg_dev_pub_der_start:\n"
        ".incbin \"sdk/qg_dev_pub.der\"\n"
        ".globl _binary_qg_dev_pub_der_end\n"
        "_binary_qg_dev_pub_der_end:\n");

static int entry(int argc, char **argv)
{
    assert(argc == 1 && argv[0] && !argv[1]);
    const qg_sdk_t *api = (const qg_sdk_t *)argv[0];
    ++*(int *)api->state;
    return 0;
}

static int fail_relocation, mappings;
int esp_elf_init(esp_elf_t *e) { memset(e, 0, sizeof *e); return 0; }
int esp_elf_relocate(esp_elf_t *e, const uint8_t *p, size_t n)
{
    assert(esp_elf_validate(p,n) == 0);
    e->entry = entry;
    e->segment_size = n;
    e->psegment = malloc(n);
    assert(e->psegment);
    ++mappings;
    return fail_relocation;
}
int esp_elf_request(esp_elf_t *e, int opt, int argc, char **argv)
{
    assert(!opt && e->entry);
    return e->entry(argc, argv);
}
void esp_elf_deinit(esp_elf_t *e)
{
    if (e->psegment) --mappings;
    free(e->psegment);
    memset(e, 0, sizeof *e);
}

static uint8_t bytes[132 * 1024];
static void reject(const char *temp, size_t n, uint8_t id)
{
    FILE *f = fopen(temp, "wb");
    assert(f && fwrite(bytes, 1, n, f) == n && !fclose(f));
    qg_native_info_t candidate;
    assert(!qg_native_probe(temp, id, &candidate));
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    size_t n = fread(bytes, 1, sizeof bytes, f);
    assert(n > 96 && n < sizeof bytes && !ferror(f) && !fclose(f));
    uint8_t id = bytes[5];
    qg_native_info_t info;
    assert(qg_native_probe(argv[1], id, &info));
    qg_catalog_t scan;
    char path[128], card[128];
    assert(qg_catalog_scan(argv[3], &scan));
    assert(qg_native_path(path, sizeof path, argv[3], id));
    f = fopen(path, "wx");
    assert(f && fwrite(bytes, 1, n, f) == n && !fclose(f));
    assert(qg_catalog_scan(argv[3], &scan) && !scan.rejected);
    assert(scan.item[id].route == QG_NATIVE_ROUTE);
    assert(!memcmp(scan.item[id].native.digest, info.digest, 32));
    assert(qg_package_check(argv[3], id, &scan.item[id]));
    assert(snprintf(card, sizeof card, "%s/QGApps/V1/%02u.qga", argv[3], id) < (int)sizeof card);
    f = fopen(card, "wx");
    assert(f && fprintf(f, "QGA1|%02u|cards|test|card\nline\n", id) > 0 && !fclose(f));
    assert(qg_catalog_scan(argv[3], &scan));
    assert((scan.rejected & QG_APP_BIT(id)) && !(scan.mask & QG_APP_BIT(id)));
    assert(!remove(card) && !remove(path));
    assert(!qg_native_probe(argv[1], id - 1, &info));
    assert(!qg_native_probe(argv[1], id, NULL));
    assert(!qg_native_probe(NULL, id, &info));
    const size_t fields[] = {0, 4, 5, 6, 7, 8, 14, 16, 35, 36, 88, 96, 166, n-1};
    for (unsigned i = 0; i < sizeof fields / sizeof *fields; ++i) {
        bytes[fields[i]] ^= 1;
        reject(argv[2], n, id);
        bytes[fields[i]] ^= 1;
    }
    reject(argv[2], 95, id);
    reject(argv[2], n - 1, id);
    reject(argv[2], n + 1, id);
    assert(!qg_native_load(argv[2], id, info.digest));
    info.digest[1] ^= 1;
    assert(!qg_native_load(argv[1], id, info.digest));
    info.digest[1] ^= 1;
    fail_relocation = 1;
    assert(!qg_native_load(argv[1], id, info.digest) && !mappings);
    fail_relocation = 0;
    int calls = 0;
    qg_sdk_t api = { .abi=QG_ABI, .state=&calls };
    for (int i=0; i<100; i++) {
        assert(qg_native_load(argv[1], id, info.digest));
        assert(qg_native_span() && mappings == 1);
        assert(!qg_native_load(argv[1], id, info.digest));
        assert(!qg_native_call(NULL));
        assert(qg_native_call(&api));
        qg_native_unload();
        qg_native_unload();
        assert(!qg_native_span() && !qg_native_call(&api) && !mappings);
    }
    assert(calls==100);
    printf("PASS: id=%u v%u, signed header and ELF, tampering, truncation, recovery, 100 mock mappings\n",
           id, (unsigned)info.version);
}
