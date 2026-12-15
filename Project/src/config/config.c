#include "config/config.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/fsutil.h"
#include "config/json.h"

#define HOST_FILE "config.json"

static struct {
    pthread_mutex_t mu;
    char config_dir[CONFIG_PATH_MAX];
    char plugins_dir[CONFIG_PATH_MAX];
    config_host_t host;
    volatile int changes;
} C = {.mu = PTHREAD_MUTEX_INITIALIZER, .config_dir = "config", .plugins_dir = "plugins"};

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
    sb_addf(&b, "{\n  \"version\": 1,\n  \"server\": {\n    \"port\": %d,\n    \"allow\": [",
            h->port);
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
        char next[CONFIG_MAX_PAGES][CONFIG_ID_MAX];
        int nn = 0;
        for (int i = 0; i < json_len(pages) && nn < CONFIG_MAX_PAGES; i++) {
            const char *s = json_str(json_at(pages, i), NULL);
            if (!s || !config_valid_id(s)) continue;
            bool dup = false;
            for (int k = 0; k < nn; k++)
                if (!strcmp(next[k], s)) dup = true;
            if (!dup) snprintf(next[nn++], CONFIG_ID_MAX, "%s", s);
        }
        memcpy(C.host.pages, next, sizeof(C.host.pages));
        C.host.pages_n = nn;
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
        uint32_t mask =
            prefix == 0 ? 0 : (prefix == 32 ? 0xFFFFFFFFu : ~((1u << (32 - prefix)) - 1u));
        if ((ip & mask) == (net & mask)) return true;
    }
    return false;
}
