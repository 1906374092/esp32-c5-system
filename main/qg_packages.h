#pragma once
#include "shell_model.h"
#include <stddef.h>

// QGA1 cards are data. QAP1 installed records reference authenticated ELF payloads.
enum { QG_CARD_ROUTE=32, QG_NATIVE_ROUTE=33, QG_CARD_PAGES=3, QG_FIRST_CARD=9 };
typedef struct {
    uint8_t abi, id, route, count;
    char name[19], description[52];
    union {
        char pages[QG_CARD_PAGES][97];
        struct { uint8_t digest[32], version[4]; } native;
    };
} qg_package_t;
typedef struct {
    uint32_t mask, rejected;
    qg_package_t item[SHELL_MAX_APPS+1];
} qg_catalog_t;
#define QG_APP_BIT(id) (UINT32_C(1) << (id))
#define QG_TF_BASE "/sdcard"
extern qg_catalog_t qg_installed, qg_available; // UI thread only
void qg_catalog_defaults(qg_catalog_t *out, bool include_cards);
bool qg_package_parse(app_id_t id, const char *src, size_t length, qg_package_t *out);
bool qg_package_valid(app_id_t id, const qg_package_t *p);
bool qg_catalog_scan(const char *root, qg_catalog_t *out);
bool qg_package_check(const char *root,app_id_t id,const qg_package_t *expected);
bool qg_market_request(app_id_t id,bool install); // id==0 refreshes the card catalog
void ui_market_result(app_id_t id,bool install,bool ok);

bool qg_package_field(char *dst,size_t cap,const char *v,size_t n);
bool qg_native_path(char *path,size_t n,const char *root,app_id_t id);
bool qg_launch_request(app_id_t id);
void ui_launch_result(app_id_t id,bool ok);
