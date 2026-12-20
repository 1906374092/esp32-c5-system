// Serialized by the wireless manager. No user-supplied filename is used for
// an application slot: the signed QAP1 header determines its identity.
#include "qg_deploy.h"
#include "qg_native.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    char live[128], next[128], backup[128], previous[128], card[128];
} paths_t;

static bool paths(paths_t *p, const char *base, app_id_t id)
{
    if (!base || strlen(base) > 96 || id < 10 || id > SHELL_MAX_APPS) return false;
    if (!qg_native_path(p->live, sizeof p->live, base, id)) return false;
    snprintf(p->next, sizeof p->next, "%s/QGApps/V1/%02u.qnext", base, (unsigned)id);
    snprintf(p->backup, sizeof p->backup, "%s/QGApps/V1/%02u.qbak", base, (unsigned)id);
    snprintf(p->previous, sizeof p->previous, "%s/QGApps/V1/%02u.qprev", base, (unsigned)id);
    snprintf(p->card, sizeof p->card, "%s/QGApps/V1/%02u.qga", base, (unsigned)id);
    return true;
}

// A storage error is not evidence that a slot is free.
static int present(const char *path)
{
    struct stat st;
    if (!stat(path, &st)) return S_ISREG(st.st_mode) ? 1 : -1;
    return errno == ENOENT ? 0 : -1;
}

static uint32_t version_of(const qg_package_t *pkg)
{
    uint32_t version;
    memcpy(&version, pkg->native.version, sizeof version);
    return version;
}

static bool probe(const char *path, app_id_t id, qg_package_t *out)
{
    qg_native_info_t info;
    if (!qg_native_probe(path, id, &info)) return false;
    memset(out, 0, sizeof *out);
    out->abi = 1;
    out->route = QG_NATIVE_ROUTE;
    out->id = id;
    memcpy(out->native.version, &info.version, sizeof info.version);
    memcpy(out->native.digest, info.digest, sizeof info.digest);
    memcpy(out->name, info.name, sizeof out->name);
    memcpy(out->description, info.description, sizeof out->description);
    return qg_package_valid(id, out);
}

static const qg_package_t *record(const qg_catalog_t *catalog, app_id_t id)
{
    return (catalog->mask & QG_APP_BIT(id)) ? &catalog->item[id] : NULL;
}

static bool same(const qg_package_t *a, const qg_package_t *b)
{
    return !memcmp(a, b, sizeof *a);
}

// FAT cannot atomically replace an existing file. The NVS record determines
// which signed package won the transaction. Never remove an unknown file.
static bool recover_pair(app_id_t id, const char *live, const char *backup,
                         const char *retry, const qg_package_t *installed)
{
    int saved = present(backup);
    if (!saved) return true;
    qg_package_t old, current;
    if (saved < 0 || !probe(backup, id, &old)) return false;
    int exists = present(live);
    if (!exists) {
        if (installed && !same(installed, &old)) return false;
        return rename(backup, live) == 0;
    }
    if (exists < 0 || !probe(live, id, &current) ||
        version_of(&current) <= version_of(&old)) return false;
    if (!installed || same(installed, &current)) return !unlink(backup);
    if (!same(installed, &old) || !retry || present(retry)) return false;
    // The new file was published, but NVS still selects the previous version.
    return !rename(live, retry) && !rename(backup, live);
}

static bool recover_slot(const paths_t *p, app_id_t id, const qg_package_t *installed)
{
    if (installed && (installed->route != QG_NATIVE_ROUTE || !qg_package_valid(id, installed))) return false;
    if (present(p->card)) return false;
    return recover_pair(id, p->next, p->previous, NULL, NULL) &&
           recover_pair(id, p->live, p->backup, p->next, installed);
}

void qg_deploy_recover(const char *base, const qg_catalog_t *installed)
{
    if (!installed) return;
    paths_t p;
    for (app_id_t id = 10; id <= SHELL_MAX_APPS; ++id) {
        if (!paths(&p, base, id)) return;
        if (present(p.backup) || present(p.previous))
            recover_slot(&p, id, record(installed, id));
    }
}

uint32_t qg_deploy_pending(const char *base, app_id_t id, const qg_package_t *installed)
{
    paths_t p;
    qg_package_t pkg;
    if (!paths(&p, base, id) || !installed || installed->route != QG_NATIVE_ROUTE ||
        !qg_package_valid(id, installed) || present(p.next) != 1 || present(p.card) ||
        !probe(p.next, id, &pkg)) return 0;
    return version_of(&pkg) > version_of(installed) ? version_of(&pkg) : 0;
}

// Only call for an absent destination or a verified, strictly older file.
// Keep the original until the moved file is verified and NVS is committed.
static const char *publish(const char *src, const char *dest, const char *backup,
                           const qg_package_t *candidate, qg_commit_fn commit)
{
    int old = present(dest);
    if (old < 0 || present(backup) || (old && rename(dest, backup)))
        return "无法备份原包，请检查 TF 卡";
    bool moved = !rename(src, dest);
    qg_package_t check;
    if (!moved || !probe(dest, candidate->id, &check) || !same(candidate, &check) ||
        (commit && !commit(candidate->id, candidate, true))) {
        if ((moved && (present(src) || rename(dest, src))) ||
            (old && (present(dest) || rename(backup, dest))))
            return "写入中断，请重新挂载 TF 卡恢复原包";
        return "操作失败，原有版本已保留";
    }
    // If cleanup fails, recovery can verify the committed file on next mount.
    if (old) unlink(backup);
    return NULL;
}

const char *qg_deploy_upload(const char *base, const char *tmp,
    const qg_catalog_t *installed, qg_package_t *out, bool *update)
{
    if (!tmp || !installed || !out || !update) return "无效上传";
    *update = false;
    unsigned char header[6];
    FILE *file = fopen(tmp, "rb");
    if (!file) return "无法读取上传文件";
    bool valid = fread(header, 1, sizeof header, file) == sizeof header;
    if (fclose(file) || !valid || memcmp(header, "QAP1", 4)) return "请选择有效的 .qapp 安装包";
    app_id_t id = header[5];
    paths_t p;
    if (!paths(&p, base, id) || !probe(tmp, id, out)) return "安装包签名、编号或格式不正确";
    const qg_package_t *active = record(installed, id);
    if (!recover_slot(&p, id, active)) return "编号冲突或卡内备份异常，请检查 TF 卡";
    qg_package_t current;
    int exists = present(p.live);
    if (exists < 0 || (exists && !probe(p.live, id, &current))) return "原包无法校验，已保留原文件";
    if (!exists) {
        if (active && !same(active, out)) return "请先放回已安装版本的原包";
        return publish(tmp, p.live, p.backup, out, NULL);
    }
    if (active && !same(active, &current)) return "卡内原包与安装记录不一致";
    if (same(out, &current)) return NULL;
    if (version_of(out) <= version_of(&current)) return "请上传版本号更高的安装包";
    int waiting = present(p.next);
    if (waiting < 0 || (waiting && !probe(p.next, id, &current))) return "待更新包无法校验";
    if (waiting && !same(out, &current) && version_of(out) <= version_of(&current))
        return "已有同版本或更高版本的待更新包";
    if (active) {
        *update = true;
        if (waiting && same(out, &current)) return NULL;
        return publish(tmp, p.next, p.previous, out, NULL);
    }
    const char *error = publish(tmp, p.live, p.backup, out, NULL);
    if (!error && waiting) unlink(p.next);
    return error;
}

const char *qg_deploy_action(const char *base, const char *action, app_id_t id,
    uint32_t version, const qg_catalog_t *installed, qg_commit_fn commit, qg_package_t *out)
{
    paths_t p;
    if (!paths(&p, base, id) || !action || !installed || !commit || !out || !version)
        return "无效操作";
    bool install = !strcmp(action, "install");
    bool update = !strcmp(action, "update");
    if (!install && !update && strcmp(action, "uninstall")) return "不支持此操作";
    const qg_package_t *active = record(installed, id);
    if (install && active) return "应用已安装，请刷新";
    if (!install && !active) return "应用未安装，请刷新";
    if (!recover_slot(&p, id, active)) return "编号冲突或卡内备份异常，请检查 TF 卡";
    if (active && !qg_package_check(base, id, active)) return "卡内原包与安装记录不一致";
    if (!probe(update ? p.next : p.live, id, out) || version_of(out) != version)
        return "安装包已变化，请刷新后重试";
    if (update) {
        if (version <= version_of(active)) return "请使用更高版本的安装包";
        return publish(p.next, p.live, p.backup, out, commit);
    }
    if (!install && !same(out, active)) return "安装记录不一致，请刷新";
    return commit(id, out, install) ? NULL : "保存安装记录失败";
}
