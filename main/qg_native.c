// QAP1 for ESP32-C5. Code is trusted only after verification with the
// embedded developer key. Native code shares the host address space.
#include "qg_native.h"
#include "qg_packages.h"
#include "esp_elf.h"
#include "private/elf_validate.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include <stdio.h>
#include <string.h>

enum { MAX_ELF = 128 * 1024, MAX_SPAN = 256 * 1024, MAX_SIGNATURE = 72 };
typedef struct {
    char magic[4];
    uint8_t abi, id, target, flags;
    uint32_t version, length;
    char name[20], description[52];
    uint8_t reserved[8];
} header_t;
_Static_assert(sizeof(header_t) == 96, "QAP1 must match SDK layout");

extern const unsigned char dev_key[] asm("_binary_qg_dev_pub_der_start");
extern const unsigned char dev_key_end[] asm("_binary_qg_dev_pub_der_end");

static esp_elf_t module;
static bool uses_pulse,uses_control;
bool qg_native_control(void) { return uses_control; }
bool qg_native_pulse(void) { return uses_pulse; }
static qg_native_timing_t timing;

static bool field_ok(const char *src, size_t size, size_t limit)
{
    size_t n = strnlen(src, size);
    if (!qg_package_field(NULL, limit + 1, src, n)) return false;
    for (; n < size; ++n) if (src[n]) return false;
    return true;
}

static bool header_ok(const header_t *h, uint8_t id)
{
    static const uint8_t zero[8];
    return !memcmp(h->magic, "QAP1", 4) && h->abi == QG_ABI &&
        id >= 10 && id <= SHELL_MAX_APPS && h->id == id && h->target == 5 &&
        (h->flags <= 1
#ifdef QG_HOST_PULSE
         || h->flags == 3 || (h->flags == 5 && id == QG_CONTROL_APP_ID)
#endif
        ) && h->version && !memcmp(h->reserved, zero, sizeof zero) &&
        h->length >= sizeof(elf32_hdr_t) && h->length <= MAX_ELF &&
        field_ok(h->name, sizeof h->name, 18) && strcmp(h->name, "设置") &&
        field_ok(h->description, sizeof h->description, 51);
}

// RISC-V uses one allocation for the entire PT_LOAD span, including gaps
// and BSS. Bound this separately from the on-disk file size.
static bool fits_memory(const uint8_t *elf, size_t length)
{
    elf32_hdr_t h;
    memcpy(&h, elf, sizeof h);
    if (!h.phnum || h.phentsize != sizeof(elf32_phdr_t) || h.phoff > length ||
        h.phnum > (length - h.phoff) / sizeof(elf32_phdr_t)) return false;
    uint32_t low = UINT32_MAX, high = 0;
    for (unsigned i = 0; i < h.phnum; ++i) {
        elf32_phdr_t p;
        memcpy(&p, elf + h.phoff + i * sizeof p, sizeof p);
        if (p.type != PT_LOAD) continue;
        if (p.memsz > UINT32_MAX - p.vaddr) return false;
        if (p.vaddr < low) low = p.vaddr;
        if (p.vaddr + p.memsz > high) high = p.vaddr + p.memsz;
    }
    return high > low && high - low <= MAX_SPAN;
}

static bool verify(const uint8_t *bytes, size_t len, const uint8_t *sig,
                   size_t sig_len, uint8_t digest[32])
{
    mbedtls_pk_context key;
    mbedtls_pk_init(&key);
    bool valid = !mbedtls_sha256(bytes, len, digest, 0) &&
        !mbedtls_pk_parse_public_key(&key, dev_key, dev_key_end - dev_key) &&
        mbedtls_pk_can_do(&key, MBEDTLS_PK_ECDSA) &&
        !mbedtls_pk_verify(&key, MBEDTLS_MD_SHA256, digest, 32, sig, sig_len);
    mbedtls_pk_free(&key);
    return valid;
}

// Read exactly one snapshot. Relocation never goes back to the filesystem
// after signature verification, even if the card is removed or replaced.
static uint8_t *read_verified(const char *path, uint8_t id, qg_native_info_t *info,
                              size_t *length, qg_native_timing_t *times)
{
    int64_t start = esp_timer_get_time();
    FILE *file = path ? fopen(path, "rb") : NULL;
    if (!file) return NULL;
    header_t h;
    uint8_t *buf = NULL, sig[MAX_SIGNATURE + 1];
    size_t sig_len = 0;
    bool ok = fread(&h, 1, sizeof h, file) == sizeof h && header_ok(&h, id);
    if (ok) {
        buf = heap_caps_malloc(sizeof h + h.length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        ok = buf && fread(buf + sizeof h, 1, h.length, file) == h.length;
    }
    if (ok) {
        sig_len = fread(sig, 1, sizeof sig, file);
        ok = sig_len >= 8 && sig_len <= MAX_SIGNATURE && feof(file) && !ferror(file);
    }
    if (fclose(file)) ok = false;
    int64_t read_end = esp_timer_get_time();
    if (ok) {
        memcpy(buf, &h, sizeof h);
        ok = verify(buf, sizeof h + h.length, sig, sig_len, info->digest) &&
             fits_memory(buf + sizeof h, h.length);
    }
    if (!ok) {
        heap_caps_free(buf);
        return NULL;
    }
    times->read_us = (uint32_t)(read_end - start);
    times->verify_us = (uint32_t)(esp_timer_get_time() - read_end);
    info->version = h.version;
    memcpy(info->name, h.name, sizeof h.name);
    memcpy(info->description, h.description, sizeof h.description);
    *length = h.length;
    return buf;
}

bool qg_native_probe(const char *path, uint8_t id, qg_native_info_t *out)
{
    if (!out) return false;
    qg_native_info_t info;
    qg_native_timing_t times;
    size_t len;
    uint8_t *buf = read_verified(path, id, &info, &len, &times);
    if (!buf) return false;
    bool ok = esp_elf_validate(buf + sizeof(header_t), len) == 0;
    heap_caps_free(buf);
    if (ok) *out = info;
    return ok;
}

bool qg_native_load(const char *path, uint8_t id, const uint8_t digest[32])
{
    if (module.psegment || !digest) return false;
    qg_native_info_t info;
    qg_native_timing_t times;
    size_t len;
    uint8_t *buf = read_verified(path, id, &info, &len, &times);
    if (!buf) return false;
    int64_t start = esp_timer_get_time();
    bool ok = !memcmp(info.digest, digest, 32) && !esp_elf_init(&module) &&
        !esp_elf_relocate(&module, buf + sizeof(header_t), len) && module.entry;
    uses_pulse=ok && buf[7]==3;
    uses_control=ok && buf[7]==5;
    heap_caps_free(buf);
    if (!ok) {
        esp_elf_deinit(&module);
        return false;
    }
    // elf_loader 2.1.0 writes back the C5 cache. Synchronize instruction
    // fetch as well when an unloaded module's address gets reused.
#ifdef __riscv
    __asm__ volatile("fence.i" ::: "memory");
#endif
    times.relocate_us = (uint32_t)(esp_timer_get_time() - start);
    timing = times;
    static bool reported;
    if (!reported) {
        reported = true;
        ESP_LOGI("qg_native", "id=%u elf=%u span=%u read_us=%u verify_us=%u relocate_us=%u PSRAM=%u internal=%u",
                 id, (unsigned)len, (unsigned)module.segment_size, (unsigned)times.read_us,
                 (unsigned)times.verify_us, (unsigned)times.relocate_us,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
    return true;
}

bool qg_native_call(const qg_sdk_t *api)
{
    if (!module.entry || !api || api->abi != QG_ABI || !api->state) return false;
    char *argv[] = { (char *)api, NULL };
    return esp_elf_request(&module, 0, 1, argv) == 0;
}

void qg_native_unload(void)
{
    uses_pulse=uses_control=false;
    esp_elf_deinit(&module);
}

uint32_t qg_native_span(void) { return module.segment_size; }
qg_native_timing_t qg_native_timing(void) { return timing; }
