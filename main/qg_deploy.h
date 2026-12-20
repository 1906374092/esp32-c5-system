#pragma once
#include "qg_packages.h"

// The caller serializes card operations and supplies an immutable installed
// snapshot. A successful commit must be durable before returning true.
typedef bool (*qg_commit_fn)(app_id_t id, const qg_package_t *pkg, bool install);

// On success out describes the uploaded file, update indicates a staged upgrade.
// Caller must clean up tmp if it still exists after the call.
const char *qg_deploy_upload(const char *base, const char *tmp,
    const qg_catalog_t *installed, qg_package_t *out, bool *update);
const char *qg_deploy_action(const char *base, const char *action, app_id_t id,
    uint32_t version, const qg_catalog_t *installed, qg_commit_fn commit, qg_package_t *out);
void qg_deploy_recover(const char *base, const qg_catalog_t *installed);
uint32_t qg_deploy_pending(const char *base, app_id_t id, const qg_package_t *installed);
