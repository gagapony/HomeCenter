/* Polls the bridge's direct Bambu LAN service and queues control commands.
 * This is the printer equivalent of ha_client: no access code and no printer
 * protocol implementation live in the panel. */
#include "ai/printer_client.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai/ai_client.h"
#include "config/json.h"

#define PR_POLL_MS 1000
#define PR_POST_REFRESH_MS 250
#define PR_MAX_JOBS 8
#define PR_CMD_MAX 512
#define PR_MAX_JSON (64 * 1024)

typedef struct {
    char json[PR_CMD_MAX];
} pr_job_t;

static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t thread;
    bool started;
    bool stop;
    bool reachable;
    printer_state_t state;
    uint32_t revision;
    uint32_t next_poll_ms;
    pr_job_t jobs[PR_MAX_JOBS];
    int qhead, qcount;
} P = {.mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};

static uint32_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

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
    pthread_cond_timedwait(&P.cv, &P.mu, &ts);
}

static void copy_str(char *dst, size_t cap, const json_value_t *obj, const char *key)
{
    const char *s = json_get_str(obj, key, "");
    snprintf(dst, cap, "%s", s ? s : "");
}

static bool parse_state(const uint8_t *body, size_t len, printer_state_t *out)
{
    char *text = malloc(len + 1);
    if (!text) return false;
    memcpy(text, body, len);
    text[len] = '\0';
    json_value_t *root = json_parse(text);
    free(text);
    if (!root || json_type(root) != JSON_OBJ) {
        json_free(root);
        return false;
    }
    printer_state_t s = {0};
    s.online = json_get_bool(root, "online", false);
    s.configured = json_get_bool(root, "configured", false);
    s.has_data = json_get_bool(root, "has_data", false);
    copy_str(s.state, sizeof(s.state), root, "state");
    s.progress = json_get_int(root, "progress", 0);
    s.remaining = json_get_int(root, "remaining", -1);
    s.layer = json_get_int(root, "layer", 0);
    s.layers = json_get_int(root, "layers", 0);
    copy_str(s.job, sizeof(s.job), root, "job");
    copy_str(s.gcode_file, sizeof(s.gcode_file), root, "gcode_file");
    s.plate = json_get_int(root, "plate", 0);
    s.nozzle = json_get_int(root, "nozzle", 0);
    s.nozzle_target = json_get_int(root, "nozzle_target", 0);
    s.bed = json_get_int(root, "bed", 0);
    s.bed_target = json_get_int(root, "bed_target", 0);
    s.chamber = json_get_int(root, "chamber", 0);
    s.fan_part = json_get_int(root, "fan_part", 0);
    s.fan_aux = json_get_int(root, "fan_aux", 0);
    s.fan_chamber = json_get_int(root, "fan_chamber", 0);
    s.speed = json_get_int(root, "speed", 0);
    s.light = json_get_bool(root, "light", false);
    s.print_error = json_get_int(root, "print_error", 0);
    s.wifi = json_get_int(root, "wifi", 0);
    s.ams_temp = json_get_int(root, "ams_temp", 0);
    copy_str(s.filament, sizeof(s.filament), root, "filament");
    copy_str(s.last_command, sizeof(s.last_command), root, "last_command");
    copy_str(s.last_result, sizeof(s.last_result), root, "last_result");
    copy_str(s.last_error, sizeof(s.last_error), root, "last_error");
    s.needs_developer_mode = json_get_bool(root, "needs_developer_mode", false);
    copy_str(s.model, sizeof(s.model), root, "model");
    copy_str(s.ip, sizeof(s.ip), root, "ip");
    copy_str(s.serial, sizeof(s.serial), root, "serial");
    copy_str(s.task_id, sizeof(s.task_id), root, "task_id");
    s.cover_ready = json_get_bool(root, "cover_ready", false);
    s.can_pause = json_get_bool(root, "can_pause", false);
    s.can_resume = json_get_bool(root, "can_resume", false);
    s.can_stop = json_get_bool(root, "can_stop", false);
    s.can_move = json_get_bool(root, "can_move", false);
    s.can_extrude = json_get_bool(root, "can_extrude", false);
    s.can_temp = json_get_bool(root, "can_temp", false);
    s.can_fan = json_get_bool(root, "can_fan", false);
    s.can_speed = json_get_bool(root, "can_speed", false);
    s.can_light = json_get_bool(root, "can_light", false);
    s.can_calibrate = json_get_bool(root, "can_calibrate", false);
    const json_value_t *cap = json_get(root, "cap");
    if (cap && json_type(cap) == JSON_OBJ) {
        s.cap_mqtt_homing = json_get_bool(cap, "mqtt_homing", false);
        s.cap_mqtt_axis = json_get_bool(cap, "mqtt_axis", false);
        s.cap_mqtt_bed_temp = json_get_bool(cap, "mqtt_bed_temp", false);
    }
    json_free(root);
    *out = s;
    return true;
}

static bool fetch_state(printer_state_t *out)
{
    uint8_t *body = NULL;
    size_t len = 0;
    if (!ai_client_http("GET", "/printer/state", NULL, NULL, 0, &body, &len, PR_MAX_JSON)) return false;
    bool ok = parse_state(body, len, out);
    free(body);
    return ok;
}

static bool execute_job(const pr_job_t *job)
{
    uint8_t *resp = NULL;
    size_t rlen = 0;
    bool ok = ai_client_http("POST", "/printer/command", "application/json", job->json,
                             strlen(job->json), &resp, &rlen, PR_MAX_JSON);
    free(resp);
    return ok;
}

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        pr_job_t job;
        bool have_job = false;
        bool poll = false;

        pthread_mutex_lock(&P.mu);
        for (;;) {
            if (P.stop) break;
            if (P.qcount > 0) {
                job = P.jobs[P.qhead];
                P.qhead = (P.qhead + 1) % PR_MAX_JOBS;
                P.qcount--;
                have_job = true;
                break;
            }
            uint32_t now = mono_ms();
            if ((int32_t)(P.next_poll_ms - now) <= 0) {
                poll = true;
                break;
            }
            wait_locked(P.next_poll_ms);
        }
        if (P.stop) {
            pthread_mutex_unlock(&P.mu);
            break;
        }
        pthread_mutex_unlock(&P.mu);

        if (have_job) {
            execute_job(&job);
            pthread_mutex_lock(&P.mu);
            P.next_poll_ms = mono_ms() + PR_POST_REFRESH_MS;
            pthread_cond_signal(&P.cv);
            pthread_mutex_unlock(&P.mu);
            continue;
        }
        if (poll) {
            printer_state_t next;
            bool ok = fetch_state(&next);
            pthread_mutex_lock(&P.mu);
            if (ok) {
                if (next.online != P.state.online || next.state[0] != P.state.state[0] ||
                    strcmp(next.job, P.state.job) != 0 || next.progress != P.state.progress ||
                    strcmp(next.job, P.state.job) != 0)
                    P.revision++;
                P.state = next;
                P.reachable = true;
            } else {
                P.reachable = false;
                P.state.online = false;
                P.revision++;
            }
            P.next_poll_ms = mono_ms() + (ok ? PR_POLL_MS : 2000);
            pthread_mutex_unlock(&P.mu);
        }
    }
    return NULL;
}

void printer_client_init(void)
{
    pthread_mutex_lock(&P.mu);
    if (P.started) {
        pthread_mutex_unlock(&P.mu);
        return;
    }
    P.stop = false;
    P.reachable = false;
    memset(&P.state, 0, sizeof(P.state));
    P.revision = 0;
    P.qhead = P.qcount = 0;
    P.next_poll_ms = 0;
    P.started = true;
    pthread_mutex_unlock(&P.mu);
    if (pthread_create(&P.thread, NULL, worker, NULL) != 0) {
        pthread_mutex_lock(&P.mu);
        P.started = false;
        pthread_mutex_unlock(&P.mu);
    }
}

void printer_client_shutdown(void)
{
    pthread_mutex_lock(&P.mu);
    if (!P.started) {
        pthread_mutex_unlock(&P.mu);
        return;
    }
    P.stop = true;
    pthread_cond_broadcast(&P.cv);
    pthread_mutex_unlock(&P.mu);
    pthread_join(P.thread, NULL);
    pthread_mutex_lock(&P.mu);
    P.started = false;
    P.reachable = false;
    P.state.online = false;
    P.qcount = 0;
    pthread_mutex_unlock(&P.mu);
}

bool printer_client_reachable(void)
{
    pthread_mutex_lock(&P.mu);
    bool v = P.reachable;
    pthread_mutex_unlock(&P.mu);
    return v;
}

bool printer_client_online(void)
{
    pthread_mutex_lock(&P.mu);
    bool v = P.reachable && P.state.online;
    pthread_mutex_unlock(&P.mu);
    return v;
}

bool printer_client_configured(void)
{
    pthread_mutex_lock(&P.mu);
    bool v = P.reachable && P.state.configured;
    pthread_mutex_unlock(&P.mu);
    return v;
}

bool printer_client_has_data(void)
{
    pthread_mutex_lock(&P.mu);
    bool v = P.reachable && P.state.has_data;
    pthread_mutex_unlock(&P.mu);
    return v;
}

uint32_t printer_client_revision(void)
{
    pthread_mutex_lock(&P.mu);
    uint32_t v = P.revision;
    pthread_mutex_unlock(&P.mu);
    return v;
}

bool printer_client_snapshot(printer_state_t *out)
{
    if (!out) return false;
    pthread_mutex_lock(&P.mu);
    bool ok = P.reachable;
    if (ok) *out = P.state;
    pthread_mutex_unlock(&P.mu);
    return ok;
}

bool printer_client_command(const char *json)
{
    if (!json || !json[0] || strlen(json) >= PR_CMD_MAX) return false;
    pthread_mutex_lock(&P.mu);
    if (!P.started || P.stop || P.qcount >= PR_MAX_JOBS) {
        pthread_mutex_unlock(&P.mu);
        return false;
    }
    pr_job_t *slot = &P.jobs[(P.qhead + P.qcount) % PR_MAX_JOBS];
    snprintf(slot->json, sizeof(slot->json), "%s", json);
    P.qcount++;
    pthread_cond_signal(&P.cv);
    pthread_mutex_unlock(&P.mu);
    return true;
}
