/* Minimal HTTP/1.1 client for the ai bridge: POST /ask (json), POST /listen
 * (wav bytes), POST /tts (json -> wav bytes), GET /weather. POSIX sockets +
 * one worker thread, jobs queued FIFO (up to 4). Only ai_client_poll() (main
 * thread) invokes callbacks. */
#include "ai/ai_client.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "config/config.h"
#include "hal/fs.h"

#define REPLY_MAX 1024
#define QMAX 4
#define JSON_MAX (64 * 1024)
#define TTS_MAX (4 * 1024 * 1024)

typedef enum { REQ_ASK, REQ_LISTEN, REQ_WEATHER, REQ_TTS } req_kind_t;

typedef struct {
    req_kind_t kind;
    char text[256];
    uint8_t *wav;
    size_t wav_len;
    ai_client_cb_t cb;
    ai_client_tts_cb_t tts_cb;
    unsigned gen; /* weather generation, for cancellation */
} job_t;

static job_t queue[QMAX];
static int qhead, qcount;
static bool worker_running;
static bool result_done, result_ok;
static req_kind_t result_kind;
static char result_reply[REPLY_MAX], result_text[192];
static uint8_t *result_audio;
static size_t result_audio_len;
static ai_client_cb_t result_cb;
static ai_client_tts_cb_t result_tts_cb;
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
            out[o++] = *s;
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

/* find `needle` in binary buffer */
static long find_bytes(const uint8_t *hay, size_t n, const char *needle)
{
    size_t m = strlen(needle);
    if (m > n) return -1;
    for (size_t i = 0; i + m <= n; i++)
        if (!memcmp(hay + i, needle, m)) return (long)i;
    return -1;
}

/* Finds Content-Length in the response headers (case-insensitive). */
static long header_content_length(const char *hdr, size_t n)
{
    const char *name = "content-length:";
    size_t nl = strlen(name);
    for (size_t i = 0; i + nl < n; i++) {
        if ((i == 0 || hdr[i - 1] == '\n') && !strncasecmp(hdr + i, name, nl)) {
            const char *p = hdr + i + nl;
            while (p < hdr + n && (*p == ' ' || *p == '\t')) p++;
            char *end = NULL;
            long v = strtol(p, &end, 10);
            if (end != p && v >= 0) return v;
        }
    }
    return -1;
}

/* Performs one HTTP request and returns the malloc'd response body. */
bool ai_client_http(const char *method, const char *sub, const char *ctype, const void *body,
                    size_t body_len, uint8_t **out, size_t *out_len, size_t max_body)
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
    snprintf(path, sizeof(path), "%s%s", base, sub);

    char hdr[512];
    int hn;
    if (ctype)
        hn = snprintf(hdr, sizeof(hdr),
                      "%s %s HTTP/1.1\r\nHost: %s\r\nContent-Type: %s\r\n"
                      "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                      method, path, host, ctype, body_len);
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
            struct timeval tv = {10, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
                bool sent = true;
                for (int part = 0; part < 2 && sent; part++) {
                    const uint8_t *p = (const uint8_t *)(part == 0 ? (const void *)hdr : body);
                    size_t n = part == 0 ? (size_t)hn : body_len;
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
                    size_t cap = 2048, len = 0;
                    size_t hard_max = max_body + 16384;
                    uint8_t *buf = malloc(cap);
                    size_t hdr_end = 0;
                    long content_len = -1;
                    while (buf) {
                        if (len + 4096 >= cap) {
                            if (cap >= hard_max) break;
                            size_t ncap = cap * 2;
                            if (ncap > hard_max) ncap = hard_max;
                            uint8_t *nb = realloc(buf, ncap);
                            if (!nb) {
                                free(buf);
                                buf = NULL;
                                break;
                            }
                            buf = nb;
                            cap = ncap;
                        }
                        ssize_t n = recv(fd, buf + len, cap - 1 - len, 0);
                        if (n <= 0) break;
                        len += (size_t)n;
                        buf[len] = 0;
                        if (!hdr_end) {
                            long sep = find_bytes(buf, len, "\r\n\r\n");
                            if (sep >= 0) {
                                hdr_end = (size_t)sep + 4;
                                content_len = header_content_length((const char *)buf, hdr_end);
                            }
                        }
                        if (hdr_end) {
                            size_t have = len - hdr_end;
                            if (content_len >= 0 ? have >= (size_t)content_len
                                                 : have >= max_body)
                                break;
                        }
                    }
                    if (buf && hdr_end && !strncmp((char *)buf, "HTTP/1.", 7) &&
                        find_bytes(buf, hdr_end, " 200 ") > 0) {
                        size_t blen = len - hdr_end;
                        if (content_len >= 0) {
                            if (blen < (size_t)content_len) blen = 0; /* truncated */
                            else blen = (size_t)content_len;
                        }
                        if (blen > 0 && blen <= max_body) {
                            uint8_t *copy = malloc(blen);
                            if (copy) {
                                memcpy(copy, buf + hdr_end, blen);
                                *out = copy;
                                *out_len = blen;
                                ok = true;
                            }
                        }
                    }
                    free(buf);
                }
            }
            close(fd);
        }
        freeaddrinfo(ai);
    }
    return ok;
}

/* ask / listen / weather: JSON response body */
static bool do_json_request(const job_t *jb, char *reply, size_t reply_cap, char *text,
                            size_t text_cap)
{
    const char *method = "POST", *sub = "/ask", *ctype = "application/json";
    char body[512];
    const void *raw = body;
    size_t raw_len = 0;
    if (jb->kind == REQ_WEATHER) {
        method = "GET";
        sub = "/weather";
        ctype = NULL;
    } else if (jb->kind == REQ_LISTEN) {
        sub = "/listen";
        ctype = "audio/wav";
        raw = jb->wav;
        raw_len = jb->wav_len;
    } else {
        char esc[512];
        json_escape_into(jb->text, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"text\":\"%s\"}", esc);
        raw_len = strlen(body);
    }
    uint8_t *resp = NULL;
    size_t rlen = 0;
    if (!ai_client_http(method, sub, ctype, raw, raw_len, &resp, &rlen, JSON_MAX)) return false;
    bool ok = false;
    resp = realloc(resp, rlen + 1);
    if (resp) {
        resp[rlen] = 0;
        if (jb->kind == REQ_WEATHER) {
            snprintf(reply, reply_cap, "%.*s", (int)(reply_cap - 1), (const char *)resp);
            ok = true;
        } else {
            char r[REPLY_MAX] = "";
            if (ai_json_string((const char *)resp, "reply", r, sizeof(r))) {
                snprintf(reply, reply_cap, "%s", r);
                ok = true;
            }
            ai_json_string((const char *)resp, "text", text, text_cap);
        }
        free(resp);
    }
    return ok;
}

static bool do_tts_request(const job_t *jb, uint8_t **audio, size_t *audio_len)
{
    char esc[512];
    char body[640];
    json_escape_into(jb->text, esc, sizeof(esc));
    snprintf(body, sizeof(body), "{\"text\":\"%s\"}", esc);
    return ai_client_http("POST", "/tts", "application/json", body, strlen(body), audio, audio_len,
                          TTS_MAX);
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

        if (jb.kind == REQ_TTS) {
            uint8_t *audio = NULL;
            size_t alen = 0;
            bool ok = do_tts_request(&jb, &audio, &alen);
            pthread_mutex_lock(&mu);
            free(result_audio);
            result_audio = audio;
            result_audio_len = alen;
            result_ok = ok;
            result_kind = jb.kind;
            result_tts_cb = jb.tts_cb;
            result_cb = NULL;
            result_done = true;
            pthread_mutex_unlock(&mu);
            free(jb.wav);
            continue;
        }

        char reply[REPLY_MAX] = "", text[192] = "";
        bool ok = do_json_request(&jb, reply, sizeof(reply), text, sizeof(text));

        pthread_mutex_lock(&mu);
        bool stale = jb.kind == REQ_WEATHER && jb.gen != weather_gen;
        if (!stale) {
            snprintf(result_reply, sizeof(result_reply), "%s", reply);
            snprintf(result_text, sizeof(result_text), "%s", text);
            result_ok = ok;
            result_kind = jb.kind;
            result_cb = jb.cb;
            result_tts_cb = NULL;
            result_done = true;
        }
        pthread_mutex_unlock(&mu);
        free(jb.wav);
    }
    return NULL;
}

static bool enqueue(req_kind_t kind, const char *text, const uint8_t *wav, size_t wav_len,
                    ai_client_cb_t cb, ai_client_tts_cb_t tts_cb)
{
    job_t jb;
    memset(&jb, 0, sizeof(jb));
    jb.kind = kind;
    jb.cb = cb;
    jb.tts_cb = tts_cb;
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
    return enqueue(REQ_ASK, text ? text : "", NULL, 0, cb, NULL);
}

bool ai_client_listen(const void *wav, size_t len, ai_client_cb_t cb)
{
    if (!wav || !len) return false;
    return enqueue(REQ_LISTEN, NULL, (const uint8_t *)wav, len, cb, NULL);
}

bool ai_client_weather(ai_client_cb_t cb) { return enqueue(REQ_WEATHER, NULL, NULL, 0, cb, NULL); }

bool ai_client_tts(const char *text, ai_client_tts_cb_t cb)
{
    if (!text || !*text || !cb) return false;
    return enqueue(REQ_TTS, text, NULL, 0, NULL, cb);
}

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
    ai_client_tts_cb_t tcb = NULL;
    uint8_t *audio = NULL;
    size_t alen = 0;
    bool ok = false;
    req_kind_t kind = REQ_ASK;
    char reply[REPLY_MAX], text[192];
    pthread_mutex_lock(&mu);
    if (result_done) {
        result_done = false;
        ok = result_ok;
        kind = result_kind;
        if (kind == REQ_TTS) {
            audio = result_audio;
            alen = result_audio_len;
            result_audio = NULL;
            result_audio_len = 0;
            tcb = result_tts_cb;
            result_tts_cb = NULL;
        } else {
            snprintf(reply, sizeof(reply), "%s", result_reply);
            snprintf(text, sizeof(text), "%s", result_text);
            cb = result_cb;
            result_cb = NULL;
        }
    }
    pthread_mutex_unlock(&mu);
    if (kind == REQ_TTS) {
        if (tcb) tcb(ok, audio, alen);
        free(audio);
    } else if (cb) {
        cb(ok, reply, text);
    }
}
