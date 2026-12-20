/* Home Assistant entity cache and service-call queue for the home UI cards.
 * This module deliberately talks to the local bridge only; it never holds the
 * Home Assistant token. */
#include "ai/ha_client.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai/ai_client.h"
#include "config/json.h"

#define HA_MAX_ENTITIES 256
#define HA_MAX_JOBS 8
#define HA_POLL_MS 3000
#define HA_POST_REFRESH_MS 300
#define HA_MAX_JSON (128 * 1024)

typedef struct {
    char entity_id[96];
    char action[32];
    char value[32];
} ha_job_t;

static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t thread;
    bool started;
    bool stop;
    bool online;
    bool forced;
    int force_left;
    uint32_t revision;
    uint32_t next_poll_ms;
    uint32_t list_sig;
    unsigned count;
    ha_entity_t *snap;
    ha_entity_t *next;
    ha_job_t jobs[HA_MAX_JOBS];
    int qhead;
    int qcount;
} H = {.mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};

static uint32_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

static uint32_t hash_entity(uint32_t h, const ha_entity_t *e)
{
    const char *parts[3] = {e->entity_id, e->name, e->domain};
    for (int p = 0; p < 3; p++)
        for (const char *s = parts[p]; *s; s++) {
            h ^= (uint8_t)*s;
            h *= 16777619u;
        }
    return h;
}

/* Wait for work or the next poll. Called with H.mu held. */
static void wait_locked(uint32_t target_ms)
{
    uint32_t now = mono_ms();
    if ((int32_t)(target_ms - now) <= 0) return;
    uint32_t delay = target_ms - now;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += delay / 1000;
    ts.tv_nsec += (long)(delay % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_cond_timedwait(&H.cv, &H.mu, &ts);
}

static bool parse_states(const uint8_t *body, size_t len, ha_entity_t *out, unsigned *count)
{
    char *text = malloc(len + 1);
    if (!text) return false;
    memcpy(text, body, len);
    text[len] = '\0';

    json_value_t *root = json_parse(text);
    free(text);
    bool ok = false;
    const json_value_t *arr = root ? json_get(root, "entities") : NULL;
    if (arr && json_type(arr) == JSON_ARR) {
        unsigned n = 0;
        for (int i = 0; i < json_len(arr) && n < HA_MAX_ENTITIES; i++) {
            const json_value_t *v = json_at(arr, i);
            if (!v || json_type(v) != JSON_OBJ) continue;
            const char *id = json_get_str(v, "entity_id", "");
            if (!*id) continue;
            ha_entity_t *e = &out[n++];
            memset(e, 0, sizeof(*e));
            snprintf(e->entity_id, sizeof(e->entity_id), "%s", id);
            snprintf(e->name, sizeof(e->name), "%s", json_get_str(v, "name", id));
            snprintf(e->state, sizeof(e->state), "%s", json_get_str(v, "state", ""));
            snprintf(e->unit, sizeof(e->unit), "%s", json_get_str(v, "unit", ""));
            const char *domain = json_get_str(v, "domain", "");
            if (!*domain) domain = strchr(id, '.') ? id : "";
            if (*domain && strchr(id, '.')) {
                size_t dl = (size_t)(strchr(id, '.') - id);
                if (dl >= sizeof(e->domain)) dl = sizeof(e->domain) - 1;
                memcpy(e->domain, id, dl);
                e->domain[dl] = '\0';
            } else {
                snprintf(e->domain, sizeof(e->domain), "%s", domain);
            }
            e->brightness = json_get_int(v, "brightness", -1);
            e->color_temp_kelvin = json_get_int(v, "color_temp_kelvin", -1);
            e->min_kelvin = json_get_int(v, "min_color_temp_kelvin", 2700);
            e->max_kelvin = json_get_int(v, "max_color_temp_kelvin", 6500);
            e->supports_brightness = json_get_bool(v, "supports_brightness", false);
            e->supports_color_temp = json_get_bool(v, "supports_color_temp", false);
        }
        *count = n;
        ok = true;
    }
    json_free(root);
    return ok;
}

static bool fetch_states(bool force)
{
    const char *path = force ? "/ha/states?force=1" : "/ha/states";
    uint8_t *body = NULL;
    size_t len = 0;
    if (!ai_client_http("GET", path, NULL, NULL, 0, &body, &len, HA_MAX_JSON)) return false;

    unsigned n = 0;
    bool ok = parse_states(body, len, H.next, &n);
    free(body);
    if (!ok) return false;

    uint32_t sig = 2166136261u;
    for (unsigned i = 0; i < n; i++) sig = hash_entity(sig, &H.next[i]);

    pthread_mutex_lock(&H.mu);
    bool structural = (n != H.count) || (sig != H.list_sig);
    ha_entity_t *tmp = H.snap;
    H.snap = H.next;
    H.next = tmp;
    H.count = n;
    H.list_sig = sig;
    if (structural) H.revision++;
    H.online = true;
    pthread_mutex_unlock(&H.mu);
    return true;
}

static bool execute_job(const ha_job_t *job)
{
    char body[512];
    int n;
    if (job->value[0])
        n = snprintf(body, sizeof(body),
                     "{\"entity_id\":\"%s\",\"action\":\"%s\",\"value\":\"%s\"}",
                     job->entity_id, job->action, job->value);
    else
        n = snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"action\":\"%s\"}",
                     job->entity_id, job->action);
    if (n <= 0 || n >= (int)sizeof(body)) return false;
    uint8_t *resp = NULL;
    size_t rlen = 0;
    bool ok = ai_client_http("POST", "/ha/execute", "application/json", body, (size_t)n, &resp,
                             &rlen, HA_MAX_JSON);
    free(resp);
    return ok;
}

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        ha_job_t job;
        bool have_job = false;
        bool poll = false;
        bool force = false;

        pthread_mutex_lock(&H.mu);
        for (;;) {
            if (H.stop) break;
            if (H.qcount > 0) {
                job = H.jobs[H.qhead];
                H.qhead = (H.qhead + 1) % HA_MAX_JOBS;
                H.qcount--;
                have_job = true;
                break;
            }
            uint32_t now = mono_ms();
            if ((int32_t)(H.next_poll_ms - now) <= 0) {
                poll = true;
                force = H.forced;
                H.forced = false;
                break;
            }
            wait_locked(H.next_poll_ms);
        }
        if (H.stop) {
            pthread_mutex_unlock(&H.mu);
            break;
        }
        pthread_mutex_unlock(&H.mu);

        if (have_job) {
            execute_job(&job);
            pthread_mutex_lock(&H.mu);
            H.force_left = 3;
            H.next_poll_ms = mono_ms() + HA_POST_REFRESH_MS;
            H.forced = true;
            pthread_cond_signal(&H.cv);
            pthread_mutex_unlock(&H.mu);
            continue;
        }

        if (poll) {
            bool ok = fetch_states(force);
            pthread_mutex_lock(&H.mu);
            if (!ok) H.online = false;
            if (force && H.force_left > 0) {
                H.force_left--;
                H.next_poll_ms = mono_ms() + 1000;
                H.forced = true;
            } else {
                H.next_poll_ms = mono_ms() + HA_POLL_MS;
                H.forced = false;
            }
            pthread_mutex_unlock(&H.mu);
        }
    }
    return NULL;
}

void ha_client_init(void)
{
    pthread_mutex_lock(&H.mu);
    if (H.started) {
        pthread_mutex_unlock(&H.mu);
        return;
    }
    H.snap = calloc(HA_MAX_ENTITIES, sizeof(*H.snap));
    H.next = calloc(HA_MAX_ENTITIES, sizeof(*H.next));
    if (!H.snap || !H.next) {
        free(H.snap);
        free(H.next);
        H.snap = H.next = NULL;
        pthread_mutex_unlock(&H.mu);
        return;
    }
    H.started = true;
    H.stop = false;
    H.online = false;
    H.forced = true;
    H.force_left = 0;
    H.revision = 0;
    H.count = 0;
    H.list_sig = 0;
    H.qhead = H.qcount = 0;
    H.next_poll_ms = 0;
    pthread_mutex_unlock(&H.mu);

    if (pthread_create(&H.thread, NULL, worker, NULL) != 0) {
        pthread_mutex_lock(&H.mu);
        H.started = false;
        free(H.snap);
        free(H.next);
        H.snap = H.next = NULL;
        pthread_mutex_unlock(&H.mu);
    }
}

void ha_client_shutdown(void)
{
    pthread_mutex_lock(&H.mu);
    if (!H.started) {
        pthread_mutex_unlock(&H.mu);
        return;
    }
    H.stop = true;
    pthread_cond_signal(&H.cv);
    pthread_mutex_unlock(&H.mu);
    pthread_join(H.thread, NULL);
    pthread_mutex_lock(&H.mu);
    H.started = false;
    H.online = false;
    H.count = 0;
    H.revision = 0;
    free(H.snap);
    free(H.next);
    H.snap = H.next = NULL;
    pthread_mutex_unlock(&H.mu);
}

bool ha_client_online(void)
{
    pthread_mutex_lock(&H.mu);
    bool v = H.online;
    pthread_mutex_unlock(&H.mu);
    return v;
}

uint32_t ha_client_revision(void)
{
    pthread_mutex_lock(&H.mu);
    uint32_t v = H.revision;
    pthread_mutex_unlock(&H.mu);
    return v;
}

size_t ha_client_count(void)
{
    pthread_mutex_lock(&H.mu);
    size_t v = H.count;
    pthread_mutex_unlock(&H.mu);
    return v;
}

bool ha_client_at(size_t index, ha_entity_t *out)
{
    if (!out) return false;
    pthread_mutex_lock(&H.mu);
    bool ok = index < H.count;
    if (ok) *out = H.snap[index];
    pthread_mutex_unlock(&H.mu);
    return ok;
}

bool ha_client_get(const char *entity_id, ha_entity_t *out)
{
    if (!entity_id || !out) return false;
    pthread_mutex_lock(&H.mu);
    bool ok = false;
    for (unsigned i = 0; i < H.count; i++) {
        if (!strcmp(H.snap[i].entity_id, entity_id)) {
            *out = H.snap[i];
            ok = true;
            break;
        }
    }
    pthread_mutex_unlock(&H.mu);
    return ok;
}

bool ha_client_execute(const char *entity_id, const char *action, const char *value)
{
    if (!entity_id || !action) return false;
    pthread_mutex_lock(&H.mu);
    if (!H.started || H.qcount >= HA_MAX_JOBS) {
        pthread_mutex_unlock(&H.mu);
        return false;
    }
    ha_job_t *job = &H.jobs[(H.qhead + H.qcount) % HA_MAX_JOBS];
    snprintf(job->entity_id, sizeof(job->entity_id), "%s", entity_id);
    snprintf(job->action, sizeof(job->action), "%s", action);
    snprintf(job->value, sizeof(job->value), "%s", value ? value : "");
    H.qcount++;
    pthread_cond_signal(&H.cv);
    pthread_mutex_unlock(&H.mu);
    return true;
}
