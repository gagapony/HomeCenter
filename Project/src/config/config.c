#include "config/config.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config/json.h"

#define HOST_FILE "config.json"
#define PLUGIN_MANIFEST "plugin.json"
#define PLUGIN_CONFIG "config.json"

static struct {
    pthread_mutex_t mu;
    char config_dir[CONFIG_PATH_MAX];
    char plugins_dir[CONFIG_PATH_MAX];
    config_host_t host;
    volatile int changes;
} C = {.mu = PTHREAD_MUTEX_INITIALIZER,
       .config_dir = "config",
       .plugins_dir = "plugins"};

/* ---------------------------------------------------------- small utils --- */

typedef struct {
    char *buf;
    size_t len, cap;
} sbuf_t;

static void sb_add(sbuf_t *b, const char *s)
{
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 256;
        while (cap < b->len + n + 1) cap *= 2;
        b->buf = realloc(b->buf, cap);
        b->cap = cap;
    }
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
}

static void sb_addf(sbuf_t *b, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_add(b, tmp);
}

static void sb_add_json_str(sbuf_t *b, const char *s)
{
    char esc[1024];
    json_escape(s ? s : "", esc, sizeof(esc));
    sb_add(b, "\"");
    sb_add(b, esc);
    sb_add(b, "\"");
}

static bool mkdir_p(const char *path)
{
    char tmp[CONFIG_PATH_MAX * 2];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

static char *read_file(const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 4 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    return buf;
}

static bool write_file_atomic(const char *path, const void *data, size_t len)
{
    char tmp[CONFIG_PATH_MAX * 2];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

static void rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char child[CONFIG_PATH_MAX * 2];
                snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
                rm_rf(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

static bool valid_file_name(const char *n)
{
    if (!n || !*n || n[0] == '.' || strstr(n, "..")) return false;
    for (const char *p = n; *p; p++)
        if (*p == '/' || *p == '\\') return false;
    return strlen(n) < 96;
}

bool config_valid_id(const char *id)
{
    if (!id || id[0] != '@') return false;
    const char *slash = strchr(id, '/');
    if (!slash || slash == id + 1 || !slash[1] || strchr(slash + 1, '/')) return false;
    if (strlen(id) >= CONFIG_ID_MAX) return false;
    for (const char *p = id; *p; p++) {
        if (p == slash || p == id) continue; /* '@' prefix and '/' separator */
        if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '-' ||
              *p == '_' || *p == '.'))
            return false;
    }
    return true;
}

static void id_to_rel_dir(const char *id, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", C.plugins_dir, id); /* plugins/@owner/name */
}

/* ------------------------------------------------------------ host file --- */

static const char *const DEFAULT_PAGES[] = {
    "@gagapony/ai-assistant",
    "@gagapony/3d-printer",
    "@gagapony/home-dashboard",
    "@gagapony/router",
};

static void host_defaults(config_host_t *h)
{
    memset(h, 0, sizeof(*h));
    h->port = 10800;
    snprintf(h->wallpaper, sizeof(h->wallpaper), "%s", "assets/wallpaper.jpg");
    for (unsigned i = 0; i < sizeof(DEFAULT_PAGES) / sizeof(DEFAULT_PAGES[0]); i++)
        snprintf(h->pages[h->pages_n++], CONFIG_ID_MAX, "%s", DEFAULT_PAGES[i]);
}

static void host_from_json(const json_value_t *root, config_host_t *h)
{
    host_defaults(h);
    if (!root || json_type(root) != JSON_OBJ) return;
    const json_value_t *srv = json_get(root, "server");
    if (srv) {
        int port = json_get_int(srv, "port", h->port);
        if (port > 0) h->port = port;
        const json_value_t *allow = json_get(srv, "allow");
        h->allow_n = 0;
        for (int i = 0; i < json_len(allow) && h->allow_n < CONFIG_MAX_ALLOW; i++) {
            const char *s = json_str(json_at(allow, i), NULL);
            if (s && *s) snprintf(h->allow[h->allow_n++], 64, "%s", s);
        }
    }
    const char *wp = json_get_str(root, "wallpaper", NULL);
    if (wp && *wp) snprintf(h->wallpaper, sizeof(h->wallpaper), "%s", wp);
    const json_value_t *pages = json_get(root, "pages");
    if (pages && json_type(pages) == JSON_ARR) {
        h->pages_n = 0;
        for (int i = 0; i < json_len(pages) && h->pages_n < CONFIG_MAX_PAGES; i++) {
            const char *s = json_str(json_at(pages, i), NULL);
            if (s && config_valid_id(s))
                snprintf(h->pages[h->pages_n++], CONFIG_ID_MAX, "%s", s);
        }
    }
}

static char *host_to_json_locked(void)
{
    sbuf_t b = {0};
    config_host_t *h = &C.host;
    sb_addf(&b, "{\n  \"version\": 1,\n  \"server\": {\n    \"port\": %d,\n    \"allow\": [", h->port);
    for (int i = 0; i < h->allow_n; i++) {
        if (i) sb_add(&b, ", ");
        sb_add_json_str(&b, h->allow[i]);
    }
    sb_add(&b, "]\n  },\n  \"wallpaper\": ");
    sb_add_json_str(&b, h->wallpaper);
    sb_add(&b, ",\n  \"pages\": [\n");
    for (int i = 0; i < h->pages_n; i++) {
        sb_add(&b, "    ");
        sb_add_json_str(&b, h->pages[i]);
        sb_add(&b, i + 1 < h->pages_n ? ",\n" : "\n");
    }
    sb_add(&b, "  ]\n}\n");
    return b.buf;
}

static void host_save_locked(void)
{
    mkdir_p(C.config_dir);
    char path[CONFIG_PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", C.config_dir, HOST_FILE);
    char *json = host_to_json_locked();
    if (json) write_file_atomic(path, json, strlen(json));
    free(json);
}

void config_init(const char *config_dir, const char *plugins_dir)
{
    pthread_mutex_lock(&C.mu);
    if (config_dir && *config_dir) snprintf(C.config_dir, sizeof(C.config_dir), "%s", config_dir);
    if (plugins_dir && *plugins_dir)
        snprintf(C.plugins_dir, sizeof(C.plugins_dir), "%s", plugins_dir);

    char path[CONFIG_PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", C.config_dir, HOST_FILE);
    char *text = read_file(path, NULL);
    if (text) {
        json_value_t *root = json_parse(text);
        host_from_json(root, &C.host);
        json_free(root);
        free(text);
    } else {
        host_defaults(&C.host);
        host_save_locked(); /* seed config/config.json on first run */
    }
    pthread_mutex_unlock(&C.mu);
    printf("[config] dir=%s plugins=%s pages=%d port=%d\n", C.config_dir, C.plugins_dir,
           C.host.pages_n, C.host.port);
}

const char *config_config_dir(void) { return C.config_dir; }
const char *config_plugins_dir(void) { return C.plugins_dir; }

void config_host(config_host_t *out)
{
    pthread_mutex_lock(&C.mu);
    *out = C.host;
    pthread_mutex_unlock(&C.mu);
}

int config_take_changes(void)
{
    pthread_mutex_lock(&C.mu);
    int ch = C.changes;
    C.changes = 0;
    pthread_mutex_unlock(&C.mu);
    return ch;
}

char *config_host_json(void)
{
    pthread_mutex_lock(&C.mu);
    char *s = host_to_json_locked();
    pthread_mutex_unlock(&C.mu);
    return s;
}

/* ------------------------------------------------------------- plugins --- */

static void plugin_read(const char *owner, const char *name, const char *dir, config_plugin_t *p)
{
    memset(p, 0, sizeof(*p));
    snprintf(p->id, sizeof(p->id), "%s/%s", owner, name); /* owner already has the @ */
    snprintf(p->dir, sizeof(p->dir), "%s", dir);
    snprintf(p->name, sizeof(p->name), "%s", name);

    char path[CONFIG_PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_MANIFEST);
    char *text = read_file(path, NULL);
    if (!text) {
        snprintf(p->error, sizeof(p->error), "缺少 %s", PLUGIN_MANIFEST);
        return;
    }
    json_value_t *m = json_parse(text);
    free(text);
    if (!m || json_type(m) != JSON_OBJ) {
        json_free(m);
        snprintf(p->error, sizeof(p->error), "%s 不是合法 JSON", PLUGIN_MANIFEST);
        return;
    }
    snprintf(p->name, sizeof(p->name), "%s", json_get_str(m, "name", name));
    snprintf(p->version, sizeof(p->version), "%s", json_get_str(m, "version", "0.0.0"));
    snprintf(p->type, sizeof(p->type), "%s", json_get_str(m, "type", ""));
    snprintf(p->description, sizeof(p->description), "%s", json_get_str(m, "description", ""));
    const char *mid = json_get_str(m, "id", NULL);
    if (mid && strcmp(mid, p->id) != 0)
        snprintf(p->error, sizeof(p->error), "manifest id 与目录不一致");
    json_free(m);

    snprintf(p->title, sizeof(p->title), "%s", p->name);
    snprintf(p->subtitle, sizeof(p->subtitle), "%s", "");
    snprintf(p->image, sizeof(p->image), "%s", "");
    snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_CONFIG);
    text = read_file(path, NULL);
    if (text) {
        json_value_t *c = json_parse(text);
        free(text);
        if (c && json_type(c) == JSON_OBJ) {
            snprintf(p->title, sizeof(p->title), "%s", json_get_str(c, "title", p->title));
            snprintf(p->subtitle, sizeof(p->subtitle), "%s",
                     json_get_str(c, "subtitle", p->subtitle));
            if (!strcmp(p->type, "image")) {
                const char *img = json_get_str(c, "image", "card.png");
                if (!valid_file_name(img)) img = "card.png";
                snprintf(p->image, sizeof(p->image), "%s/%s", dir, img);
            }
        }
        json_free(c);
    }
    if (!p->error[0] && !strcmp(p->type, "image")) {
        if (!p->image[0] || access(p->image, R_OK) != 0)
            snprintf(p->error, sizeof(p->error), "缺少图片 %s", p->image[0] ? p->image : "card.png");
    } else if (!p->error[0] && strcmp(p->type, "builtin:printer") &&
               strcmp(p->type, "builtin:ai") && strcmp(p->type, "image")) {
        snprintf(p->error, sizeof(p->error), "未知插件类型: %s", p->type);
    }
}

static int plugin_cmp(const void *a, const void *b)
{
    return strcmp(((const config_plugin_t *)a)->id, ((const config_plugin_t *)b)->id);
}

int config_plugins_scan(config_plugin_t *out, int max)
{
    int n = 0;
    pthread_mutex_lock(&C.mu);
    char pdir[CONFIG_PATH_MAX];
    snprintf(pdir, sizeof(pdir), "%s", C.plugins_dir);
    pthread_mutex_unlock(&C.mu);

    DIR *d = opendir(pdir);
    if (!d) return 0;
    struct dirent *owner;
    while ((owner = readdir(d)) && n < max) {
        if (owner->d_name[0] != '@') continue;
        char opath[CONFIG_PATH_MAX * 2];
        snprintf(opath, sizeof(opath), "%s/%s", pdir, owner->d_name);
        DIR *od = opendir(opath);
        if (!od) continue;
        struct dirent *ent;
        while ((ent = readdir(od)) && n < max) {
            if (ent->d_name[0] == '.') continue;
            char dir[CONFIG_PATH_MAX * 2];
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

int config_plugin_find(const config_plugin_t *list, int n, const char *id)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].id, id)) return i;
    return -1;
}

char *config_plugins_json(void)
{
    config_plugin_t list[CONFIG_MAX_PLUGINS];
    int n = config_plugins_scan(list, CONFIG_MAX_PLUGINS);
    config_host_t h;
    config_host(&h);

    sbuf_t b = {0};
    sb_add(&b, "[");
    for (int i = 0; i < n; i++) {
        config_plugin_t *p = &list[i];
        bool enabled = false;
        for (int k = 0; k < h.pages_n; k++)
            if (!strcmp(h.pages[k], p->id)) enabled = true;
        if (i) sb_add(&b, ",");
        sb_add(&b, "{\"id\":"); sb_add_json_str(&b, p->id);
        sb_add(&b, ",\"name\":"); sb_add_json_str(&b, p->name);
        sb_add(&b, ",\"version\":"); sb_add_json_str(&b, p->version);
        sb_add(&b, ",\"type\":"); sb_add_json_str(&b, p->type);
        sb_add(&b, ",\"description\":"); sb_add_json_str(&b, p->description);
        sb_add(&b, ",\"title\":"); sb_add_json_str(&b, p->title);
        sb_add(&b, ",\"subtitle\":"); sb_add_json_str(&b, p->subtitle);
        sb_add(&b, ",\"error\":"); sb_add_json_str(&b, p->error);
        sb_addf(&b, ",\"enabled\":%s}", enabled ? "true" : "false");
    }
    sb_add(&b, "]");
    return b.buf;
}

/* --------------------------------------------------------- admin writes --- */

bool config_apply_json(const char *body)
{
    json_value_t *root = json_parse(body);
    if (!root || json_type(root) != JSON_OBJ) {
        json_free(root);
        return false;
    }
    pthread_mutex_lock(&C.mu);
    int changes = 0;
    const json_value_t *pages = json_get(root, "pages");
    if (pages && json_type(pages) == JSON_ARR) {
        config_host_t next;
        host_from_json(NULL, &next);
        next.pages_n = 0;
        for (int i = 0; i < json_len(pages) && next.pages_n < CONFIG_MAX_PAGES; i++) {
            const char *s = json_str(json_at(pages, i), NULL);
            if (s && config_valid_id(s)) {
                bool dup = false;
                for (int k = 0; k < next.pages_n; k++)
                    if (!strcmp(next.pages[k], s)) dup = true;
                if (!dup) snprintf(next.pages[next.pages_n++], CONFIG_ID_MAX, "%s", s);
            }
        }
        memcpy(C.host.pages, next.pages, sizeof(C.host.pages));
        C.host.pages_n = next.pages_n;
        changes |= CONFIG_CHANGE_PAGES;
    }
    const json_value_t *srv = json_get(root, "server");
    if (srv) {
        const json_value_t *allow = json_get(srv, "allow");
        if (allow && json_type(allow) == JSON_ARR) {
            C.host.allow_n = 0;
            for (int i = 0; i < json_len(allow) && C.host.allow_n < CONFIG_MAX_ALLOW; i++) {
                const char *s = json_str(json_at(allow, i), NULL);
                if (s && *s) snprintf(C.host.allow[C.host.allow_n++], 64, "%s", s);
            }
        }
        int port = json_get_int(srv, "port", 0);
        if (port > 0 && port < 65536) C.host.port = port;
    }
    const char *wp = json_get_str(root, "wallpaper", NULL);
    if (wp && *wp) {
        snprintf(C.host.wallpaper, sizeof(C.host.wallpaper), "%s", wp);
        changes |= CONFIG_CHANGE_WALLPAPER;
    }
    host_save_locked();
    if (changes) C.changes |= changes;
    pthread_mutex_unlock(&C.mu);
    json_free(root);
    return true;
}

bool config_set_wallpaper(const char *path)
{
    pthread_mutex_lock(&C.mu);
    snprintf(C.host.wallpaper, sizeof(C.host.wallpaper), "%s", path ? path : "");
    host_save_locked();
    C.changes |= CONFIG_CHANGE_WALLPAPER;
    pthread_mutex_unlock(&C.mu);
    return true;
}

bool config_plugin_set_config(const char *id, const char *json_body)
{
    if (!config_valid_id(id)) return false;
    json_value_t *v = json_parse(json_body);
    if (!v || json_type(v) != JSON_OBJ) {
        json_free(v);
        return false;
    }
    json_free(v);
    char dir[CONFIG_PATH_MAX * 2];
    id_to_rel_dir(id, dir, sizeof(dir));
    char path[CONFIG_PATH_MAX * 2 + 32];
    snprintf(path, sizeof(path), "%s/%s", dir, PLUGIN_CONFIG);
    if (access(dir, R_OK) != 0) return false;
    bool ok = write_file_atomic(path, json_body, strlen(json_body));
    if (ok) C.changes |= CONFIG_CHANGE_PAGES;
    return ok;
}

/* base64 decode for binary plugin files */
static int b64val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static uint8_t *b64_decode(const char *in, size_t *out_len)
{
    size_t n = strlen(in);
    uint8_t *out = malloc(n * 3 / 4 + 4);
    if (!out) return NULL;
    size_t o = 0;
    int acc = 0, bits = 0;
    for (const char *p = in; *p; p++) {
        if (*p == '=' || *p == '\n' || *p == '\r' || *p == ' ') continue;
        int v = b64val(*p);
        if (v < 0) { free(out); return NULL; }
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (uint8_t)(acc >> bits);
        }
    }
    *out_len = o;
    return out;
}

bool config_plugin_install(const char *json_body)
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
    char dir[CONFIG_PATH_MAX * 2];
    id_to_rel_dir(id, dir, sizeof(dir));
    if (!mkdir_p(dir)) {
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
        if (!strcmp(name, PLUGIN_MANIFEST)) {
            json_value_t *m = json_parse(text ? text : "");
            const char *mid = m ? json_get_str(m, "id", NULL) : NULL;
            has_manifest = mid && !strcmp(mid, id);
            json_free(m);
            if (!has_manifest) {
                ok = false;
                break;
            }
        }
        char path[CONFIG_PATH_MAX * 2 + 128];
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
    if (ok && has_manifest) C.changes |= CONFIG_CHANGE_PAGES;
    return ok && has_manifest;
}

bool config_plugin_remove(const char *id)
{
    if (!config_valid_id(id)) return false;
    char dir[CONFIG_PATH_MAX * 2];
    id_to_rel_dir(id, dir, sizeof(dir));
    rm_rf(dir);
    /* also drop it from the page order */
    pthread_mutex_lock(&C.mu);
    for (int i = 0; i < C.host.pages_n; i++) {
        if (!strcmp(C.host.pages[i], id)) {
            memmove(C.host.pages[i], C.host.pages[i + 1],
                    (size_t)(C.host.pages_n - i - 1) * sizeof(C.host.pages[0]));
            C.host.pages_n--;
            i--;
        }
    }
    host_save_locked();
    C.changes |= CONFIG_CHANGE_PAGES | CONFIG_CHANGE_PLUGINS;
    pthread_mutex_unlock(&C.mu);
    return true;
}

/* --------------------------------------------------------------- ip allow --- */

static bool ipv4_parse(const char *s, uint32_t *ip, int *prefix)
{
    unsigned a, b, c, d;
    int n = 0;
    *prefix = 32;
    if (sscanf(s, "%u.%u.%u.%u%n", &a, &b, &c, &d, &n) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    if (s[n] == '/') {
        int p = atoi(s + n + 1);
        if (p < 0 || p > 32) return false;
        *prefix = p;
    } else if (s[n] != '\0') {
        return false;
    }
    *ip = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

bool config_ip_allowed(uint32_t ip_be)
{
    config_host_t h;
    config_host(&h);
    if (h.allow_n == 0) return true;
    uint32_t ip = ntohl(ip_be);
    for (int i = 0; i < h.allow_n; i++) {
        uint32_t net;
        int prefix;
        if (!ipv4_parse(h.allow[i], &net, &prefix)) continue;
        uint32_t mask = prefix == 0 ? 0 : (prefix == 32 ? 0xFFFFFFFFu : ~((1u << (32 - prefix)) - 1u));
        if ((ip & mask) == (net & mask)) return true;
    }
    return false;
}
