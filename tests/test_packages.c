#include "qg_packages.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PACKS "card/QGApps/V1/"
#define CARD "QGA1|31|cards|随手记|离线卡片\r\n第一页\r\n第二页\r\n第三页"

static void write_bytes(const char *path, const char *bytes, size_t size)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(bytes, 1, size, f) == size && fclose(f) == 0);
}

static void test_catalog(void)
{
    qg_catalog_t expected, scan;
    qg_catalog_defaults(&expected, true);
    assert(expected.mask == (UINT32_C(0x3fe) & ~QG_APP_BIT(APP_SETTINGS)));
    assert(!qg_catalog_scan("card", &scan) && !scan.mask);
    assert(mkdir("card", 0700) == 0);
    assert(qg_catalog_scan("card", &scan));
    assert(!memcmp(&scan, &expected, sizeof scan));
    for (int i = 1; i <= SHELL_MAX_APPS; ++i) {
        if (!(scan.mask & QG_APP_BIT(i))) continue;
        assert(qg_package_valid(i, &scan.item[i]));
        assert(qg_package_check("card", i, &scan.item[i]));
    }
    assert(access(PACKS "06.qga", F_OK) == -1);
    assert(access(PACKS "01.qga.part", F_OK) == -1);

    // Existing damaged packages and interrupted writes must survive a scan.
    write_bytes(PACKS "01.qga", "broken", 6);
    assert(!qg_package_check("card", APP_AI, &scan.item[APP_AI]));
    assert(unlink(PACKS "02.qga") == 0);
    write_bytes(PACKS "02.qga.part", "unfinished", 10);
    assert(mkdir(PACKS "10.qga", 0700) == 0);
    char large[513];
    memset(large, 'x', sizeof large);
    write_bytes(PACKS "11.qga", large, sizeof large);
    write_bytes(PACKS "06.qga", CARD, sizeof CARD - 1);
    write_bytes(PACKS "32.qga", CARD, sizeof CARD - 1);
    write_bytes(PACKS "31.qga", CARD, sizeof CARD - 1);
    assert(qg_catalog_scan("card", &scan));
    assert(scan.rejected == (QG_APP_BIT(1) | QG_APP_BIT(10) | QG_APP_BIT(11)));
    assert(scan.mask == ((expected.mask & ~scan.rejected) | QG_APP_BIT(31)));
    assert(!scan.item[1].abi && scan.item[2].abi);
    struct stat st;
    assert(!stat(PACKS "01.qga", &st) && st.st_size == 6);
    assert(!stat(PACKS "02.qga.part", &st) && st.st_size == 10);
    assert(qg_package_check("card", 31, &scan.item[31]));
    assert(scan.item[31].count == 3 && !strcmp(scan.item[31].pages[1], "第二页"));

    // A valid package swapped after selection still requires a fresh scan.
    const char replacement[] = "QGA1|31|cards|随手记|离线卡片\n换过的内容\n";
    write_bytes(PACKS "31.qga", replacement, sizeof replacement - 1);
    assert(!qg_package_check("card", 31, &scan.item[31]));
    assert(unlink(PACKS "01.qga") == 0 && unlink(PACKS "02.qga.part") == 0);
    assert(rmdir(PACKS "10.qga") == 0 && unlink(PACKS "11.qga") == 0);
    assert(qg_catalog_scan("card", &scan));
    assert(!scan.rejected && scan.mask == (expected.mask | QG_APP_BIT(31)));
    assert(!strcmp(scan.item[31].pages[0], "换过的内容"));
    assert(qg_package_check("card", 31, &scan.item[31]));
    assert(unlink(PACKS "31.qga") == 0);
    assert(!qg_package_check("card", 31, &scan.item[31]));
    assert(qg_catalog_scan("card", &scan) && !memcmp(&scan, &expected, sizeof scan));
}

static void test_parser(void)
{
    qg_package_t p;
    assert(qg_package_parse(31, CARD, sizeof CARD - 1, &p));
    assert(qg_package_valid(31, &p));
    assert(!qg_package_parse(31, CARD, sizeof CARD, &p)); // includes NUL
    assert(!qg_package_parse(31, CARD, 7, &p));
    assert(!qg_package_parse(31, CARD, 513, &p));
    assert(!qg_package_parse(31, NULL, 16, &p));
    assert(!qg_package_parse(31, CARD, sizeof CARD - 1, NULL));
    const app_id_t wrong_ids[] = { 0, 1, APP_SETTINGS, 9, 30, 32, 255 };
    for (size_t i = 0; i < sizeof wrong_ids; ++i) {
        assert(!qg_package_parse(wrong_ids[i], CARD, sizeof CARD - 1, &p));
        assert(!qg_package_valid(wrong_ids[i], &p));
    }
    const char fake[] = "QGA1|01|voice|小智|替换说明\n";
    assert(!qg_package_parse(1, fake, sizeof fake - 1, &p));
    const char *invalid[] = {
        "QGA2|09|cards|a|b\nx", "QGA1|09|voice|a|b\nx", "QGA1|9|cards|a|b\nx",
        "QGA1|09|cards||b\nx", "QGA1|09|cards|a|\nx", "QGA1|09|cards|a|b\n",
        "QGA1|09|cards|a|b\n\n", "QGA1|09|cards|a|b\n1\n2\n3\n4",
        "QGA1|09|cards|a|b\nx|y", "QGA1|09|cards|a|b\nx\ty",
        "QGA1|09|cards|a|b\n\x7f", "QGA1|09|cards|\x80|b\nx",
        "QGA1|09|cards|a|\xc0\xaf\nx", "QGA1|09|cards|a|b\n\xe0\x80\x80",
        "QGA1|09|cards|a|b\n\xed\xa0\x80", "QGA1|09|cards|a|b\n\xe4\xb8",
        "QGA1|09|cards|a|b\n\xf4\x90\x80\x80", "QGA1|09|cards|a|b\n\xf0\x80\x80\x80"
    };
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        assert(!qg_package_parse(9, invalid[i], strlen(invalid[i]), &p));

    // Exactly 18/51/96 bytes are allowed. An extra byte in any field fails.
    for (int extra = 0; extra <= 3; ++extra) {
        char data[256];
        int n = snprintf(data, sizeof data, "QGA1|09|cards|一二三四五六%s|%0*d\n%0*d",
                         extra == 1 ? "a" : "", 51 + (extra == 2), 1, 96 + (extra == 3), 2);
        assert(qg_package_parse(9, data, n, &p) == (extra == 0));
    }
    assert(qg_package_valid(9, &p));
    qg_package_t bad = p;
    bad.route = APP_MUSIC;
    assert(!qg_package_valid(9, &bad));
    bad = p;
    bad.count = UINT8_MAX;
    assert(!qg_package_valid(9, &bad));
    bad = p;
    memset(bad.pages[0], 'x', sizeof bad.pages[0]);
    assert(!qg_package_valid(9, &bad));
}

static void test_deploy(void)
{
    shell_model_t s;
    qg_catalog_t initial;
    qg_catalog_defaults(&initial, false);
    assert(initial.mask == UINT32_C(0x1fe));
    assert(shell_init_mask(&s, NULL, initial.mask));
    assert(!shell_deploy(&s, APP_SETTINGS, false));
    assert(!shell_deploy(&s, APP_NONE, true) && !shell_deploy(&s, 32, true));
    assert(!shell_deploy(&s, 255, true) && !shell_deploy(&s, 31, false));
    assert(shell_open(&s, APP_AI) && shell_open(&s, APP_FOCUS));
    shell_focus_start(&s, 100);
    assert(shell_pin(&s, APP_FOCUS, 0) && shell_deploy(&s, APP_FOCUS, false));
    assert(s.focus_state == FOCUS_IDLE && !s.deadline_ms);
    assert(s.recent_count == 1 && s.recent[0] == APP_AI && !s.recent[1]);
    assert(!shell_undo(&s) && !shell_open(&s, APP_FOCUS) && shell_slot(&s, APP_FOCUS) == -1);
    assert(shell_deploy(&s, 31, true) && shell_pin(&s, 31, -1));
    assert(!shell_deploy(&s, 31, true) && shell_new(&s, 31));
    shell_prefs_t saved = s.prefs;
    uint32_t installed = (initial.mask & ~QG_APP_BIT(APP_FOCUS)) | QG_APP_BIT(31);
    assert(!shell_init_mask(&s, &saved, installed));
    assert(!s.recent_count && shell_slot(&s, 31) == 0 && !shell_installed(&s, APP_FOCUS));
    app_id_t list[SHELL_MAX_APPS];
    assert(shell_list(&s, list, false) == 8 && list[0] == 31);
    assert(shell_open(&s, 31) && !shell_new(&s, 31));
    assert(shell_hide(&s, 31, true) && shell_deploy(&s, 31, false));
    assert(!s.recent_count && !shell_hidden(&s, 31) && !shell_undo(&s));
    assert(shell_deploy(&s, 31, true) && shell_new(&s, 31));
    assert(shell_deploy(&s, 31, false) && !shell_new(&s, 31));

    // Persisted registry takes precedence over stale layout after a power cut.
    assert(shell_init_mask(&s, &saved, initial.mask));
    assert(shell_slot(&s, 31) == -1 && !shell_new(&s, 31) && shell_new(&s, APP_FOCUS));
    assert(shell_init_mask(&s, &saved, 1));
    assert(shell_list(&s, list, true) == 1 && list[0] == APP_SETTINGS);
    assert(shell_init_mask(&s, NULL, UINT32_MAX));
    assert(shell_list(&s, list, true) == SHELL_MAX_APPS);
    for (int i = 1; i <= SHELL_MAX_APPS; ++i) assert(shell_open(&s, i));
    assert(shell_deploy(&s, 31, false) && s.recent_count == SHELL_MAX_APPS - 1);
    assert(s.recent[0] == 30 && s.recent[s.recent_count] == APP_NONE);
}

int main(void)
{
    test_catalog();
    test_parser();
    test_deploy();
    puts("PASS: TF catalog, package validation, replacement, reboot and uninstall");
    return 0;
}
