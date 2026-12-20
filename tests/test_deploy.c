// Use real SDK key, Mbed TLS and ELF validation. No app code should execute during deployment.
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

int esp_elf_init(esp_elf_t *e) { (void)e; abort(); }
int esp_elf_relocate(esp_elf_t *e, const uint8_t *p, size_t n) { (void)e; (void)p; (void)n; abort(); }
int esp_elf_request(esp_elf_t *e, int opt, int argc, char **argv)
{ (void)e; (void)opt; (void)argc; (void)argv; abort(); }
void esp_elf_deinit(esp_elf_t *e) { (void)e; abort(); }
static uint8_t bytes[132 * 1024];

#include "qg_deploy.h"
#include <errno.h>
#include <unistd.h>

static qg_catalog_t installed, available;
static qg_package_t item;
static char src[160], live[160], backup[160], card[160], next_pkg[160], previous[160];
static const char *base;
static unsigned commits;
static bool fail_write, pending;

static bool commit(app_id_t id, const qg_package_t *pkg, bool installing)
{
    ++commits;
    assert(pkg && pkg->id == id && qg_package_check(base, id, pkg));
    if (fail_write) return false;
    if (installing) {
        installed.item[id] = *pkg;
        installed.mask |= QG_APP_BIT(id);
    } else {
        memset(&installed.item[id], 0, sizeof *pkg);
        installed.mask &= ~QG_APP_BIT(id);
    }
    return true;
}

static void put(const char *from, const char *to, bool corrupt)
{
    FILE *f = fopen(from, "rb");
    assert(f);
    size_t len = fread(bytes, 1, sizeof bytes, f);
    assert(len > 100 && feof(f) && !ferror(f) && !fclose(f));
    if (corrupt) bytes[len-1] ^= 1;
    f = fopen(to, "wx");
    assert(f && fwrite(bytes, 1, len, f) == len && !fclose(f));
}

static bool upload(const char *from, bool corrupt)
{
    put(from, src, corrupt);
    const char *error = qg_deploy_upload(base, src, &installed, &item, &pending);
    assert(!unlink(src) || errno == ENOENT);
    return !error;
}

static bool action(const char *op, uint32_t version)
{
    return !qg_deploy_action(base, op, 12, version, &installed, commit, &item);
}

static void consistent(uint32_t expected, uint32_t waiting)
{
    qg_deploy_recover(base, &installed);
    qg_deploy_recover(base, &installed);
    assert(!access(live, F_OK) && access(backup, F_OK) && access(previous, F_OK));
    assert(qg_catalog_scan(base, &available) && !available.rejected);
    assert(available.mask & QG_APP_BIT(12));
    assert(installed.mask & QG_APP_BIT(12));
    assert(!memcmp(&available.item[12], &installed.item[12], sizeof item));
    assert(!memcmp(&installed.item[12].native.version, &expected, sizeof expected));
    assert(qg_deploy_pending(base, 12, &installed.item[12]) == waiting);
}

int main(int argc, char **argv)
{
    assert(argc == 3 || argc == 5);
    base = argv[1];
    const char *v1 = "apps/service_demo/12.qapp", *v2 = argv[2];
    snprintf(src, sizeof src, "%s/upload.tmp", base);
    snprintf(live, sizeof live, "%s/QGApps/V1/12.qapp", base);
    snprintf(backup, sizeof backup, "%s/QGApps/V1/12.qbak", base);
    snprintf(card, sizeof card, "%s/QGApps/V1/12.qga", base);
    snprintf(next_pkg, sizeof next_pkg, "%s/QGApps/V1/12.qnext", base);
    snprintf(previous, sizeof previous, "%s/QGApps/V1/12.qprev", base);
    qg_catalog_defaults(&installed, false);
    assert(qg_catalog_scan(base, &available));

    assert(!upload(v1, true) && access(live, F_OK));
    put(v1, card, false);
    assert(!upload(v1, false) && !access(card, F_OK) && !unlink(card));
    put(v1, live, true);
    assert(!upload(v1, false) && !access(live, F_OK) && !unlink(live));
    assert(upload(v1, false) && !pending);
    assert(upload(v1, false) && !pending);
    assert(qg_deploy_action(base, "install", 6, 1, &installed, commit, &item));
    assert(qg_deploy_action(base, "uninstall", 9, 1, &installed, commit, &item));
    assert(!action("remove", 1) && !action("install", 2) && !commits);
    fail_write = true;
    assert(!action("install", 1) && !(installed.mask & QG_APP_BIT(12)));
    fail_write = false;
    assert(action("install", 1));
    assert(!action("install", 1) && !action("update", 1) && !action("update", 2));
    consistent(1, 0);

    // An upload never replaces the installed program or a higher staged version.
    assert(!upload(v2, true));
    assert(upload(v2, false) && pending && upload(v2, false) && pending);
    consistent(1, 2);
    assert(!action("update", 3));
    if (argc == 5) {
        assert(!upload(argv[4], false));
        qg_native_info_t newer;
        assert(qg_native_probe(argv[3], 12, &newer) && newer.version > 2);
        assert(upload(argv[3], false) && pending);
        assert(!upload(v2, false));
        consistent(1, newer.version);
        assert(!unlink(next_pkg) && upload(v2, false) && pending);
    }
    assert(!rename(next_pkg, previous));
    consistent(1, 2);
    assert(!unlink(next_pkg));
    put(v2, next_pkg, true);
    assert(!action("update", 2));
    assert(!unlink(next_pkg) && upload(v2, false));
    fail_write = true;
    assert(!action("update", 2));
    consistent(1, 2);
    fail_write = false;

    // Stop after each rename, and after a successful NVS commit.
    assert(!rename(live, backup));
    consistent(1, 2);
    assert(!rename(live, backup) && !rename(next_pkg, live));
    consistent(1, 2);
    assert(action("update", 2));
    put(v1, backup, false);
    consistent(2, 0);
    assert(!upload(v1, false) && !action("uninstall", 1));
    fail_write = true;
    assert(!action("uninstall", 2));
    consistent(2, 0);
    fail_write = false;
    assert(action("uninstall", 2) && !(installed.mask & QG_APP_BIT(12)));
    assert(!access(live, F_OK) && !upload(v1, false));
    assert(action("install", 2));
    consistent(2, 0);
    assert(!unlink(live) && !upload(v1, false) && upload(v2, false));
    consistent(2, 0);

    assert(upload("apps/calculator/11.qapp", false) && item.id == 11);
    assert(!qg_deploy_action(base, "install", 11, 1, &installed, commit, &item));
    assert(qg_package_check(base, 11, &installed.item[11]));
    consistent(2, 0);
    puts("PASS: signed upload, staged update, power-loss recovery, failed commits, uninstall, reinstall and 0.8 compatibility");
    return 0;
}
