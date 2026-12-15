#include "plugin/plugin_host.h"

#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config/config.h"
#include "config/fsutil.h"

#define MANIFEST "plugin.json"
#define PLUGIN_CONFIG "config.json"
#define PLUGIN_STYLE "style.json"
#define ENTRY_SYMBOL "hc_plugin_entry"

/* CMake passes the same canonical label used to name page-<arch>.so. The
 * preprocessor fallback keeps manual builds working. */
#ifndef HOMECTL_PLUGIN_ARCH
#if defined(__x86_64__)
#define HOMECTL_PLUGIN_ARCH "x86_64"
#elif defined(__aarch64__)
#define HOMECTL_PLUGIN_ARCH "aarch64"
#elif defined(__arm__)
#define HOMECTL_PLUGIN_ARCH "armv7l"
#else
#define HOMECTL_PLUGIN_ARCH "unknown"
#endif
#endif

#define PLUGIN_ARCH HOMECTL_PLUGIN_ARCH

static struct {
    pthread_mutex_t mu;
    char plugins_dir[PLUGIN_PATH_MAX];
    plugin_info_t *active;
    volatile int changes;
} P = {.mu = PTHREAD_MUTEX_INITIALIZER, .plugins_dir = "plugins"};

void plugin_init(const char *plugins_dir)
{
    if (plugins_dir && *plugins_dir) {
        pthread_mutex_lock(&P.mu);
        snprintf(P.plugins_dir, sizeof(P.plugins_dir), "%s", plugins_dir);
        pthread_mutex_unlock(&P.mu);
    }
}

const char *plugin_plugins_dir(void) { return P.plugins_dir; }

void plugin_set_active(plugin_info_t *p) { P.active = p; }
plugin_info_t *plugin_active(void) { return P.active; }

int plugin_take_changes(void)
{
    pthread_mutex_lock(&P.mu);
    int ch = P.changes;
    P.changes = 0;
    pthread_mutex_unlock(&P.mu);
    return ch;
}

static void flag_change(void)
{
    pthread_mutex_lock(&P.mu);
    P.changes = PLUGIN_CHANGE;
    pthread_mutex_unlock(&P.mu);
}

/* --------------------------------------------------------------- scanning --- */

static bool valid_style_color(const char *s)
{
    if (!s) return false;
    if (strlen(s) != 7 || s[0] != '#') return false;
    for (int i = 1; i < 7; i++)
        if (!isxdigit((unsigned char)s[i])) return false;
    return true;
}

static void read_config_files(const char *dir, plugin_info_t *p)
{
    char path[PLUGIN_PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_CONFIG);
    char *text = read_file(path, NULL);
    p->config = text ? json_parse(text) : NULL;
    if (p->config && json_type(p->config) == JSON_OBJ) {
        snprintf(p->title, sizeof(p->title), "%s", json_get_str(p->config, "title", p->title));
        snprintf(p->subtitle, sizeof(p->subtitle), "%s",
                 json_get_str(p->config, "subtitle", p->subtitle));
        if (!strcmp(p->type, "image")) {
            const char *img = json_get_str(p->config, "image", "card.png");
            if (!valid_file_name(img)) img = "card.png";
            snprintf(p->image, sizeof(p->image), "%s/%s", dir, img);
        }
    }
    free(text);

    snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_STYLE);
    text = read_file(path, NULL);
    json_value_t *style = text ? json_parse(text) : NULL;
    if (style && json_type(style) == JSON_OBJ) {
        const char *a = json_get_str(style, "accent", NULL);
        const char *a2 = json_get_str(style, "accent2", NULL);
        if (valid_style_color(a)) snprintf(p->accent, sizeof(p->accent), "%s", a);
        if (valid_style_color(a2)) snprintf(p->accent2, sizeof(p->accent2), "%s", a2);
    }
    json_free(style);
    free(text);
}

static void plugin_read(const char *owner, const char *name, const char *dir, plugin_info_t *p)
{
    memset(p, 0, sizeof(*p));
    snprintf(p->id, sizeof(p->id), "%s/%s", owner, name); /* owner already has the @ */
    snprintf(p->dir, sizeof(p->dir), "%s", dir);
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->version, sizeof(p->version), "0.0.0");
    snprintf(p->impl, sizeof(p->impl), "%s", "page");
    snprintf(p->title, sizeof(p->title), "%s", p->name);

    char path[PLUGIN_PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", dir, MANIFEST);
    char *text = read_file(path, NULL);
    if (!text) {
        snprintf(p->error, sizeof(p->error), "缺少 %s", MANIFEST);
        return;
    }
    json_value_t *m = json_parse(text);
    free(text);
    if (!m || json_type(m) != JSON_OBJ) {
        json_free(m);
        snprintf(p->error, sizeof(p->error), "%s 不是合法 JSON", MANIFEST);
        return;
    }
    const char *mid = json_get_str(m, "id", NULL);
    if (mid && strcmp(mid, p->id) != 0)
        snprintf(p->error, sizeof(p->error), "manifest id 与目录不一致");
    snprintf(p->name, sizeof(p->name), "%s", json_get_str(m, "name", name));
    snprintf(p->version, sizeof(p->version), "%s", json_get_str(m, "version", "0.0.0"));
    snprintf(p->type, sizeof(p->type), "%s", json_get_str(m, "type", ""));
    snprintf(p->description, sizeof(p->description), "%s", json_get_str(m, "description", ""));
    const char *impl = json_get_str(m, "impl", NULL);
    if (impl && valid_file_name(impl)) snprintf(p->impl, sizeof(p->impl), "%s", impl);
    const char *icon = json_get_str(m, "icon", NULL);
    if (icon && valid_file_name(icon)) snprintf(p->icon, sizeof(p->icon), "%s/%s", dir, icon);
    json_free(m);
    if (!p->error[0] && !strcmp(p->title, name)) snprintf(p->title, sizeof(p->title), "%s", p->name);

    if (!p->error[0] && !strcmp(p->type, "native") && !p->impl[0])
        snprintf(p->error, sizeof(p->error), "manifest 缺少 impl");
    if (!p->error[0] && strcmp(p->type, "native") && strcmp(p->type, "image"))
        snprintf(p->error, sizeof(p->error), "未知插件类型: %s", p->type);

    read_config_files(dir, p);
    if (!p->error[0] && !strcmp(p->type, "native")) {
        char so[PLUGIN_PATH_MAX * 2];
        snprintf(so, sizeof(so), "%s/%s-%s.so", dir, p->impl, PLUGIN_ARCH);
        if (access(so, R_OK) != 0) {
            snprintf(so, sizeof(so), "%s/%s.so", dir, p->impl);
            if (access(so, R_OK) != 0)
                snprintf(p->error, sizeof(p->error), "缺少实现 %s-%s.so", p->impl, PLUGIN_ARCH);
        }
    }
    if (!p->error[0] && !strcmp(p->type, "image")) {
        if (!p->image[0] || access(p->image, R_OK) != 0)
            snprintf(p->error, sizeof(p->error), "缺少图片 %s", p->image[0] ? p->image : "card.png");
    }
}

static int plugin_cmp(const void *a, const void *b)
{
    return strcmp(((const plugin_info_t *)a)->id, ((const plugin_info_t *)b)->id);
}

int plugin_scan(plugin_info_t *out, int max)
{
    int n = 0;
    char pdir[PLUGIN_PATH_MAX];
    pthread_mutex_lock(&P.mu);
    snprintf(pdir, sizeof(pdir), "%s", P.plugins_dir);
    pthread_mutex_unlock(&P.mu);

    DIR *d = opendir(pdir);
    if (!d) return 0;
    struct dirent *owner;
    while ((owner = readdir(d)) && n < max) {
        if (owner->d_name[0] != '@') continue;
        char opath[PLUGIN_PATH_MAX * 2];
        snprintf(opath, sizeof(opath), "%s/%s", pdir, owner->d_name);
        DIR *od = opendir(opath);
        if (!od) continue;
        struct dirent *ent;
        while ((ent = readdir(od)) && n < max) {
            if (ent->d_name[0] == '.') continue;
            char dir[PLUGIN_PATH_MAX * 2];
            snprintf(dir, sizeof(dir), "%s/%s", opath, ent->d_name);
            struct stat st;
            if (stat(dir, &st) || !S_ISDIR(st.st_mode)) continue;
            plugin_read(owner->d_name, ent->d_name, dir, &out[n]);
            n++;
        }
        closedir(od);
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof(*out), plugin_cmp);
    return n;
}

int plugin_find(const plugin_info_t *list, int n, const char *id)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].id, id)) return i;
    return -1;
}

/* ----------------------------------------------------------- host services --- */

static const char *host_config_get(const char *key, const char *def)
{
    plugin_info_t *p = P.active;
    if (!p || !p->config) return def;
    return json_get_str(p->config, key, def);
}

static void host_log(const char *msg)
{
    plugin_info_t *p = P.active;
    printf("[plugin %s] %s\n", p ? p->id : "?", msg ? msg : "");
    fflush(stdout);
}

/* ------------------------------------------------------------- load/unload --- */

static const char *arch_suffix(void) { return PLUGIN_ARCH; }

bool plugin_load(plugin_info_t *p)
{
    if (p->loaded) return true;
    if (p->error[0] || strcmp(p->type, "native") != 0) return false;

    char path[PLUGIN_PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s-%s.so", p->dir, p->impl, arch_suffix());
    if (access(path, R_OK) != 0) {
        snprintf(path, sizeof(path), "%s/%s.so", p->dir, p->impl);
        if (access(path, R_OK) != 0) {
            snprintf(p->error, sizeof(p->error), "缺少实现 %s-%s.so", p->impl, arch_suffix());
            return false;
        }
    }
    void *dl = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!dl) {
        snprintf(p->error, sizeof(p->error), "dlopen 失败: %.70s", dlerror());
        return false;
    }
    const hc_plugin_t *(*entry)(void) = (const hc_plugin_t *(*)(void))dlsym(dl, ENTRY_SYMBOL);
    if (!entry) {
        dlclose(dl);
        snprintf(p->error, sizeof(p->error), "缺少入口符号 %s", ENTRY_SYMBOL);
        return false;
    }
    const hc_plugin_t *abi = entry();
    if (!abi || abi->abi_version != HC_PLUGIN_ABI_VERSION) {
        dlclose(dl);
        snprintf(p->error, sizeof(p->error), "ABI 版本不匹配 (需要 %u)", HC_PLUGIN_ABI_VERSION);
        return false;
    }
    if (!abi->id || strcmp(abi->id, p->id) != 0) {
        dlclose(dl);
        snprintf(p->error, sizeof(p->error), "实现 id 与插件 id 不一致");
        return false;
    }
    if (!abi->create) {
        dlclose(dl);
        snprintf(p->error, sizeof(p->error), "实现缺少 create()");
        return false;
    }
    p->dl = dl;
    p->abi = abi;
    p->loaded = true;
    p->host.abi_version = HC_PLUGIN_ABI_VERSION;
    p->host.plugin_id = p->id;
    p->host.plugin_dir = p->dir;
    p->host.config_get = host_config_get;
    p->host.log = host_log;
    return true;
}

void plugin_unload(plugin_info_t *p)
{
    if (!p) return;
    if (p->loaded) {
        plugin_set_active(p);
        if (p->abi && p->abi->destroy) p->abi->destroy();
        plugin_set_active(NULL);
    }
    if (p->dl) {
        dlclose(p->dl);
        p->dl = NULL;
    }
    p->abi = NULL;
    p->loaded = false;
    json_free(p->config);
    p->config = NULL;
}

/* ---------------------------------------------------------------- admin --- */

char *plugin_list_json(void)
{
    plugin_info_t list[PLUGIN_MAX];
    int n = plugin_scan(list, PLUGIN_MAX);
    config_host_t h;
    config_host(&h);

    sbuf_t b = {0};
    sb_add(&b, "[");
    for (int i = 0; i < n; i++) {
        plugin_info_t *p = &list[i];
        bool enabled = false;
        for (int k = 0; k < h.pages_n; k++)
            if (!strcmp(h.pages[k], p->id)) enabled = true;
        if (i) sb_add(&b, ",");
        sb_add(&b, "{\"id\":");
        sb_add_json_str(&b, p->id);
        sb_add(&b, ",\"name\":");
        sb_add_json_str(&b, p->name);
        sb_add(&b, ",\"version\":");
        sb_add_json_str(&b, p->version);
        sb_add(&b, ",\"type\":");
        sb_add_json_str(&b, p->type);
        sb_add(&b, ",\"impl\":");
        sb_add_json_str(&b, p->impl);
        sb_add(&b, ",\"description\":");
        sb_add_json_str(&b, p->description);
        sb_add(&b, ",\"title\":");
        sb_add_json_str(&b, p->title);
        sb_add(&b, ",\"subtitle\":");
        sb_add_json_str(&b, p->subtitle);
        sb_add(&b, ",\"accent\":");
        sb_add_json_str(&b, p->accent);
        sb_add(&b, ",\"accent2\":");
        sb_add_json_str(&b, p->accent2);
        sb_add(&b, ",\"error\":");
        sb_add_json_str(&b, p->error);
        sb_add(&b, ",\"config\":");
        char *cfg_text = p->config && json_type(p->config) == JSON_OBJ ? json_serialize(p->config) : NULL;
        sb_add(&b, cfg_text ? cfg_text : "{}");
        free(cfg_text);
        sb_add(&b, ",\"style\":");
        char spath[PLUGIN_PATH_MAX * 2 + 32];
        snprintf(spath, sizeof(spath), "%s/%s", p->dir, PLUGIN_STYLE);
        char *stext = read_file(spath, NULL);
        json_value_t *style = stext ? json_parse(stext) : NULL;
        free(stext);
        char *style_text = style && json_type(style) == JSON_OBJ ? json_serialize(style) : NULL;
        sb_add(&b, style_text ? style_text : "{}");
        free(style_text);
        json_free(style);
        sb_addf(&b, ",\"enabled\":%s}", enabled ? "true" : "false");
        json_free(p->config);
    }
    sb_add(&b, "]");
    return b.buf;
}

static bool dir_of_id(const char *id, char *dir, size_t cap)
{
    if (!config_valid_id(id)) return false;
    pthread_mutex_lock(&P.mu);
    snprintf(dir, cap, "%s/%s", P.plugins_dir, id);
    pthread_mutex_unlock(&P.mu);
    return true;
}

bool plugin_save(const char *id, const char *json_body)
{
    char dir[PLUGIN_PATH_MAX * 2];
    if (!dir_of_id(id, dir, sizeof(dir)) || access(dir, R_OK) != 0) return false;
    json_value_t *root = json_parse(json_body);
    if (!root || json_type(root) != JSON_OBJ) {
        json_free(root);
        return false;
    }
    bool ok = true;
    char path[PLUGIN_PATH_MAX * 2 + 32];

    const json_value_t *config = json_get(root, "config");
    if (config) {
        if (json_type(config) != JSON_OBJ) {
            ok = false;
        } else {
            char *text = json_serialize(config);
            snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_CONFIG);
            ok = text && write_file_atomic(path, text, strlen(text));
            free(text);
        }
    }
    const json_value_t *style = json_get(root, "style");
    if (ok && style) {
        if (json_type(style) != JSON_OBJ) {
            ok = false;
        } else {
            char *text = json_serialize(style);
            snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_STYLE);
            ok = text && write_file_atomic(path, text, strlen(text));
            free(text);
        }
    }
    json_free(root);
    if (ok) flag_change();
    return ok;
}

bool plugin_install(const char *json_body)
{
    json_value_t *root = json_parse(json_body);
    if (!root || json_type(root) != JSON_OBJ) {
        json_free(root);
        return false;
    }
    const char *id = json_get_str(root, "id", NULL);
    const json_value_t *files = json_get(root, "files");
    if (!config_valid_id(id) || !files || json_type(files) != JSON_ARR || json_len(files) == 0) {
        json_free(root);
        return false;
    }
    char dir[PLUGIN_PATH_MAX * 2];
    if (!dir_of_id(id, dir, sizeof(dir)) || !mkdir_p(dir)) {
        json_free(root);
        return false;
    }
    bool ok = true, has_manifest = false;
    for (int i = 0; i < json_len(files) && ok; i++) {
        const json_value_t *f = json_at(files, i);
        const char *name = json_get_str(f, "name", NULL);
        const char *text = json_get_str(f, "text", NULL);
        const char *b64 = json_get_str(f, "base64", NULL);
        if (!valid_file_name(name) || (!text && !b64)) {
            ok = false;
            break;
        }
        if (!strcmp(name, MANIFEST)) {
            json_value_t *m = json_parse(text ? text : "");
            const char *mid = m ? json_get_str(m, "id", NULL) : NULL;
            has_manifest = mid && !strcmp(mid, id);
            json_free(m);
            if (!has_manifest) {
                ok = false;
                break;
            }
        }
        char path[PLUGIN_PATH_MAX * 2 + 128];
        snprintf(path, sizeof(path), "%s/%s", dir, name);
        if (text) {
            ok = write_file_atomic(path, text, strlen(text));
        } else {
            size_t len = 0;
            uint8_t *raw = b64_decode(b64, &len);
            if (!raw) {
                ok = false;
                break;
            }
            ok = write_file_atomic(path, raw, len);
            free(raw);
        }
    }
    json_free(root);
    if (ok && has_manifest) flag_change();
    return ok && has_manifest;
}

bool plugin_remove(const char *id)
{
    char dir[PLUGIN_PATH_MAX * 2];
    if (!dir_of_id(id, dir, sizeof(dir))) return false;
    rm_rf(dir);
    flag_change();
    return true;
}

bool plugin_asset_save(const char *id, const char *name, const char *b64)
{
    if (!valid_file_name(name) || !b64) return false;
    const char *dot = strrchr(name, '.');
    if (!dot || (strcasecmp(dot, ".png") && strcasecmp(dot, ".jpg") && strcasecmp(dot, ".jpeg")))
        return false;
    char dir[PLUGIN_PATH_MAX * 2];
    if (!dir_of_id(id, dir, sizeof(dir)) || access(dir, R_OK) != 0) return false;
    size_t len = 0;
    uint8_t *raw = b64_decode(b64, &len);
    if (!raw) return false;
    bool ok = len > 0 && len <= 8 * 1024 * 1024;
    if (ok) {
        char path[PLUGIN_PATH_MAX * 2 + 128];
        snprintf(path, sizeof(path), "%s/%s", dir, name);
        ok = write_file_atomic(path, raw, len);
    }
    free(raw);
    if (ok) flag_change();
    return ok;
}
