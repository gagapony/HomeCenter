#include "config/config.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "config/fsutil.h"
#include "config/json.h"

#define HOST_FILE "config.json"
#define AI_FILE "ai.json"
#define PROMPTS_DIR "prompts"
#define PROMPT_MAX 8
#define PROMPT_NAME_MAX 64

static const char DEFAULT_AI_JSON[] =
    "{\n"
    "  \"wake_word\": \"小禾小禾\",\n"
    "  \"bridge\": \"\",\n"
    "  \"location\": \"杭州\",\n"
    "  \"mock\": true,\n"
    "  \"llm\": {\n"
    "    \"base_url\": \"https://api.deepseek.com/chat/completions\",\n"
    "    \"model\": \"deepseek-chat\",\n"
    "    \"api_key\": \"\"\n"
    "  },\n"
    "  \"asr\": {\n"
    "    \"url\": \"\",\n"
    "    \"model\": \"FunAudioLLM/SenseVoiceSmall\",\n"
    "    \"api_key\": \"\"\n"
    "  },\n"
    "  \"tts\": {\n"
    "    \"url\": \"\",\n"
    "    \"model\": \"tts-1\",\n"
    "    \"voice\": \"alloy\",\n"
    "    \"api_key\": \"\",\n"
    "    \"format\": \"wav\",\n"
    "    \"sample_rate\": 24000\n"
    "  },\n"
    "  \"ha\": {\n"
    "    \"url\": \"\",\n"
    "    \"token\": \"\",\n"
    "    \"domains\": \"light,switch,fan,cover,climate,humidifier,media_player,lock,sensor,binary_sensor\"\n"
    "  }\n"
    "}\n";

static const char DEFAULT_AGENT_MD[] =
    "# 小禾\n\n"
    "你是家里的语音助手「小禾」，回答简短自然，控制在 30 字以内。\n"
    "需要控制设备或查询状态时必须调用工具，不要编造设备状态。\n";

static const char DEFAULT_USER_MD[] =
    "# 关于我\n\n"
    "- 称呼：主人\n"
    "- 偏好：回答简短，直接给结论。\n";

static struct {
    pthread_mutex_t mu;
    char config_dir[CONFIG_PATH_MAX];
    char plugins_dir[CONFIG_PATH_MAX];
    config_host_t host;
    config_ai_t ai;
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

/* --------------------------------------------------------- ai config --- */

static void ai_file_path_locked(char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", C.config_dir, AI_FILE);
}

static void prompts_dir_locked(char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", C.config_dir, PROMPTS_DIR);
}

static bool seed_file(const char *path, const char *text)
{
    if (access(path, R_OK) == 0) return true;
    return write_file_atomic(path, text, strlen(text));
}

static void ai_from_json(const json_value_t *root, config_ai_t *a)
{
    memset(a, 0, sizeof(*a));
    snprintf(a->wake_word, sizeof(a->wake_word), "%s", "小禾小禾");
    snprintf(a->location, sizeof(a->location), "%s", "杭州");
    if (!root || json_type(root) != JSON_OBJ) return;
    const char *w = json_get_str(root, "wake_word", NULL);
    const char *b = json_get_str(root, "bridge", NULL);
    const char *l = json_get_str(root, "location", NULL);
    if (w) snprintf(a->wake_word, sizeof(a->wake_word), "%s", w);
    if (b) snprintf(a->bridge, sizeof(a->bridge), "%s", b);
    if (l) snprintf(a->location, sizeof(a->location), "%s", l);
}

static void ai_seed_and_load_locked(void)
{
    char path[CONFIG_PATH_MAX * 2], pdir[CONFIG_PATH_MAX * 2];
    mkdir_p(C.config_dir);
    prompts_dir_locked(pdir, sizeof(pdir));
    mkdir_p(pdir);

    char f[CONFIG_PATH_MAX * 3];
    snprintf(f, sizeof(f), "%s/%s", pdir, "Agent.md");
    seed_file(f, DEFAULT_AGENT_MD);
    snprintf(f, sizeof(f), "%s/%s", pdir, "User.md");
    seed_file(f, DEFAULT_USER_MD);

    ai_file_path_locked(path, sizeof(path));
    char *text = read_file(path, NULL);
    if (!text) {
        write_file_atomic(path, DEFAULT_AI_JSON, strlen(DEFAULT_AI_JSON));
        text = read_file(path, NULL);
    }
    json_value_t *root = text ? json_parse(text) : NULL;
    ai_from_json(root, &C.ai);
    json_free(root);
    free(text);
}

static int prompt_name_cmp(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static bool prompt_name_ok(const char *n)
{
    size_t len = n ? strlen(n) : 0;
    return valid_file_name(n) && len > 3 && !strcasecmp(n + len - 3, ".md");
}

void config_ai(config_ai_t *out)
{
    pthread_mutex_lock(&C.mu);
    *out = C.ai;
    pthread_mutex_unlock(&C.mu);
}

char *config_ai_admin_json(void)
{
    pthread_mutex_lock(&C.mu);
    char path[CONFIG_PATH_MAX * 2], pdir[CONFIG_PATH_MAX * 2];
    ai_file_path_locked(path, sizeof(path));
    prompts_dir_locked(pdir, sizeof(pdir));
    char *text = read_file(path, NULL);
    if (!text) text = strdup(DEFAULT_AI_JSON);
    json_value_t *root = json_parse(text);
    free(text);
    if (!root || json_type(root) != JSON_OBJ) {
        json_free(root);
        root = json_parse(DEFAULT_AI_JSON);
    }
    char *cfg_text = json_serialize(root);
    json_free(root);

    char names[PROMPT_MAX][PROMPT_NAME_MAX];
    int nn = 0;
    DIR *d = opendir(pdir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && nn < PROMPT_MAX) {
            if (!prompt_name_ok(e->d_name)) continue;
            snprintf(names[nn], PROMPT_NAME_MAX, "%s", e->d_name);
            nn++;
        }
        closedir(d);
    }
    qsort(names, (size_t)nn, PROMPT_NAME_MAX, prompt_name_cmp);

    sbuf_t b = {0};
    sb_add(&b, "{\n  \"config\": ");
    sb_add(&b, cfg_text ? cfg_text : "{}");
    sb_add(&b, ",\n  \"prompts\": {");
    for (int i = 0; i < nn; i++) {
        char fp[CONFIG_PATH_MAX * 3];
        snprintf(fp, sizeof(fp), "%s/%s", pdir, names[i]);
        char *body = read_file(fp, NULL);
        if (i) sb_add(&b, ",");
        sb_add(&b, "\n    ");
        sb_add_json_str(&b, names[i]);
        sb_add(&b, ": ");
        sb_add_json_str(&b, body ? body : "");
        free(body);
    }
    if (nn) sb_add(&b, "\n  ");
    sb_add(&b, "}\n}\n");
    free(cfg_text);
    pthread_mutex_unlock(&C.mu);
    return b.buf;
}

bool config_ai_admin_save(const char *body)
{
    json_value_t *root = json_parse(body);
    if (!root || json_type(root) != JSON_OBJ) {
        json_free(root);
        return false;
    }
    const json_value_t *cfg = json_get(root, "config");
    if (!cfg || json_type(cfg) != JSON_OBJ) {
        json_free(root);
        return false;
    }
    char *cfg_text = json_serialize(cfg);
    if (!cfg_text) {
        json_free(root);
        return false;
    }
    pthread_mutex_lock(&C.mu);
    char path[CONFIG_PATH_MAX * 2], pdir[CONFIG_PATH_MAX * 2];
    ai_file_path_locked(path, sizeof(path));
    prompts_dir_locked(pdir, sizeof(pdir));
    mkdir_p(C.config_dir);
    mkdir_p(pdir);
    bool ok = write_file_atomic(path, cfg_text, strlen(cfg_text));
    if (ok) {
        ai_from_json(cfg, &C.ai);
        C.changes |= CONFIG_CHANGE_AI;
    }
    const json_value_t *prompts = json_get(root, "prompts");
    if (ok && prompts && json_type(prompts) == JSON_OBJ) {
        for (int i = 0; i < json_len(prompts) && ok; i++) {
            const char *name = json_key_at(prompts, i);
            const json_value_t *val = json_val_at(prompts, i);
            if (!prompt_name_ok(name) || json_type(val) != JSON_STR) {
                ok = false;
                break;
            }
            char fp[CONFIG_PATH_MAX * 3];
            snprintf(fp, sizeof(fp), "%s/%s", pdir, name);
            const char *txt = json_str(val, "");
            ok = write_file_atomic(fp, txt, strlen(txt));
        }
    }
    pthread_mutex_unlock(&C.mu);
    free(cfg_text);
    json_free(root);
    return ok;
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
    ai_seed_and_load_locked();
    pthread_mutex_unlock(&C.mu);
    printf("[config] dir=%s plugins=%s pages=%d port=%d wake=%s location=%s\n", C.config_dir,
           C.plugins_dir, C.host.pages_n, C.host.port, C.ai.wake_word, C.ai.location);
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
