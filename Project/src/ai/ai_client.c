/* Minimal HTTP/1.1 client for the ai bridge: POST /ask (json), POST /listen
 * (wav bytes), GET /weather. POSIX sockets + one worker thread, jobs queued
 * FIFO (up to 4). Only ai_client_poll() (main thread) invokes callbacks. */
#include "ai/ai_client.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "config/config.h"
#include "hal/fs.h"

#define REPLY_MAX 1024
#define QMAX 4

typedef enum { REQ_ASK, REQ_LISTEN, REQ_WEATHER } req_kind_t;

typedef struct {
    req_kind_t kind;
    char text[256];
    uint8_t *wav;
    size_t wav_len;
    ai_client_cb_t cb;
    unsigned gen; /* weather generation, for cancellation */
} job_t;

static job_t queue[QMAX];
static int qhead, qcount;
static bool worker_running;
static bool result_done, result_ok;
static req_kind_t result_kind;
static char result_reply[REPLY_MAX], result_text[192];
static ai_client_cb_t result_cb;
static unsigned weather_gen = 1;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

const char *ai_client_url(void)
{
    static char url[256];
    config_ai_t a;
    config_ai(&a);
    if (!a.bridge[0]) return fs_bridge_url();
    snprintf(url, sizeof(url), "%s", a.bridge);
    return url;
}

bool ai_json_string(const char *body, const char *key, char *out, size_t cap)
{
    if (!body || !key || !out || cap == 0) return false;
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(body, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p = strchr(p, '"');
    if (!p) return false;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[o++] = '\n';
            else if (*p == 't') out[o++] = '\t';
            else out[o++] = *p;
            p++;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = '\0';
    return true;
}

static void json_escape_into(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *s = in ? in : ""; *s && o + 2 < cap; s++) {
        if (*s == '"' || *s == '\\') {
            out[o++] = '\\';
            out[o++] = *s == '"' ? '"' : '\\';
        } else if (*s == '\n') {
            if (o + 2 >= cap) break;
            out[o++] = '\\';
            out[o++] = 'n';
        } else {
            out[o++] = *s;
        }
    }
    out[o] = '\0';
}

/* performs the HTTP request for one job; fills reply/text */
static bool do_request(const job_t *jb, char *reply, size_t reply_cap, char *text, size_t text_cap)
{
    const char *url = ai_client_url();
    char host[160] = "127.0.0.1", base[128] = "", path[160];
    int port = 8787;
    const char *h = url;
    if (!strncmp(h, "http://", 7)) h += 7;
    const char *slash = strchr(h, '/');
    char hostport[160];
    if (slash) {
        size_t n = (size_t)(slash - h);
        if (n >= sizeof(hostport)) n = sizeof(hostport) - 1;
        memcpy(hostport, h, n);
        hostport[n] = '\0';
        snprintf(base, sizeof(base), "%s", slash);
    } else {
        snprintf(hostport, sizeof(hostport), "%s", h);
    }
    char *colon = strchr(hostport, ':');
    if (colon) {
        *colon = '\0';
        port = atoi(colon + 1);
    }
    snprintf(host, sizeof(host), "%s", hostport);
    size_t bl = strlen(base);
    while (bl > 1 && base[bl - 1] == '/') base[--bl] = '\0';

    const char *method = "POST", *ctype = "application/json";
    const char *sub = "/ask";
    char body[512];
    const void *raw = body;
    size_t raw_len = 0;
    if (jb->kind == REQ_WEATHER) {
        method = "GET";
        ctype = NULL;
        sub = "/weather";
    } else if (jb->kind == REQ_LISTEN) {
        ctype = "audio/wav";
        sub = "/listen";
        raw = jb->wav;
        raw_len = jb->wav_len;
    } else {
        char esc[512];
        json_escape_into(jb->text, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"text\":\"%s\"}", esc);
        raw_len = strlen(body);
    }
    snprintf(path, sizeof(path), "%s%s", base, sub);

    char hdr[512];
    int hn;
    if (ctype)
        hn = snprintf(hdr, sizeof(hdr),
                      "%s %s HTTP/1.1\r\nHost: %s\r\nContent-Type: %s\r\n"
                      "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                      method, path, host, ctype, raw_len);
    else
        hn = snprintf(hdr, sizeof(hdr),
                      "%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", method, path,
                      host);

    bool ok = false;
    struct addrinfo hints = {0}, *ai = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char portstr[8];
    snprintf(portstr, sizeof(portstr), "%d", port);
    if (getaddrinfo(host, portstr, &hints, &ai) == 0 && ai) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd >= 0) {
            struct timeval tv = {8, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
                bool sent = true;
                for (int part = 0; part < 2 && sent; part++) {
                    const uint8_t *p = (const uint8_t *)(part == 0 ? hdr : raw);
                    size_t n = (size_t)(part == 0 ? hn : (int)raw_len);
                    size_t off = 0;
                    while (off < n) {
                        ssize_t w = send(fd, p + off, n - off, MSG_NOSIGNAL);
                        if (w <= 0) {
                            sent = false;
                            break;
                        }
                        off += (size_t)w;
                    }
                }
                if (sent) {
                    char resp[4096];
                    size_t len = 0;
                    while (len + 1 < sizeof(resp)) {
                        ssize_t n = recv(fd, resp + len, sizeof(resp) - 1 - len, 0);
                        if (n <= 0) break;
                        len += (size_t)n;
                    }
                    resp[len] = '\0';
                    const char *b = strstr(resp, "\r\n\r\n");
                    bool status_ok = !strncmp(resp, "HTTP/1.", 7) && strstr(resp, " 200 ");
                    if (b && status_ok) {
                        b += 4;
                        if (jb->kind == REQ_WEATHER) {
                            snprintf(reply, reply_cap, "%s", b);
                            ok = true;
                        } else {
                            char r[REPLY_MAX] = "";
                            if (ai_json_string(b, "reply", r, sizeof(r))) {
                                snprintf(reply, reply_cap, "%s", r);
                                ok = true;
                            }
                            ai_json_string(b, "text", text, text_cap);
                        }
                    }
                }
            }
            close(fd);
        }
        freeaddrinfo(ai);
    }
    return ok;
}

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        job_t jb;
        pthread_mutex_lock(&mu);
        if (qcount == 0) {
            worker_running = false;
            pthread_mutex_unlock(&mu);
            break;
        }
        jb = queue[qhead];
        qhead = (qhead + 1) % QMAX;
        qcount--;
        pthread_mutex_unlock(&mu);

        char reply[REPLY_MAX] = "", text[192] = "";
        bool ok = do_request(&jb, reply, sizeof(reply), text, sizeof(text));

        pthread_mutex_lock(&mu);
        bool stale = jb.kind == REQ_WEATHER && jb.gen != weather_gen;
        if (!stale) {
            snprintf(result_reply, sizeof(result_reply), "%s", reply);
            snprintf(result_text, sizeof(result_text), "%s", text);
            result_ok = ok;
            result_kind = jb.kind;
            result_cb = jb.cb;
            result_done = true;
        }
        pthread_mutex_unlock(&mu);
        free(jb.wav);
    }
    return NULL;
}

static bool enqueue(req_kind_t kind, const char *text, const uint8_t *wav, size_t wav_len,
                    ai_client_cb_t cb)
{
    job_t jb;
    memset(&jb, 0, sizeof(jb));
    jb.kind = kind;
    jb.cb = cb;
    if (text) snprintf(jb.text, sizeof(jb.text), "%s", text);
    if (wav && wav_len) {
        jb.wav = malloc(wav_len);
        if (!jb.wav) return false;
        memcpy(jb.wav, wav, wav_len);
        jb.wav_len = wav_len;
    }
    pthread_mutex_lock(&mu);
    if (qcount >= QMAX) {
        pthread_mutex_unlock(&mu);
        free(jb.wav);
        return false;
    }
    if (kind == REQ_WEATHER) jb.gen = weather_gen;
    queue[(qhead + qcount) % QMAX] = jb;
    qcount++;
    bool spawn = false;
    if (!worker_running) {
        worker_running = true;
        spawn = true;
    }
    pthread_mutex_unlock(&mu);

    if (spawn) {
        pthread_t t;
        if (pthread_create(&t, NULL, worker, NULL)) {
            pthread_mutex_lock(&mu);
            worker_running = false;
            pthread_mutex_unlock(&mu);
            return false;
        }
        pthread_detach(t);
    }
    return true;
}

bool ai_client_ask(const char *text, ai_client_cb_t cb)
{
    return enqueue(REQ_ASK, text ? text : "", NULL, 0, cb);
}

bool ai_client_listen(const void *wav, size_t len, ai_client_cb_t cb)
{
    if (!wav || !len) return false;
    return enqueue(REQ_LISTEN, NULL, (const uint8_t *)wav, len, cb);
}

bool ai_client_weather(ai_client_cb_t cb) { return enqueue(REQ_WEATHER, NULL, NULL, 0, cb); }

void ai_client_cancel_weather(void)
{
    pthread_mutex_lock(&mu);
    weather_gen++;
    if (result_done && result_kind == REQ_WEATHER) {
        result_done = false;
        result_cb = NULL;
    }
    pthread_mutex_unlock(&mu);
}

void ai_client_poll(void)
{
    ai_client_cb_t cb = NULL;
    bool ok = false;
    char reply[REPLY_MAX], text[192];
    pthread_mutex_lock(&mu);
    if (result_done) {
        result_done = false;
        ok = result_ok;
        snprintf(reply, sizeof(reply), "%s", result_reply);
        snprintf(text, sizeof(text), "%s", result_text);
        cb = result_cb;
        result_cb = NULL;
    }
    pthread_mutex_unlock(&mu);
    if (cb) cb(ok, reply, text);
}
