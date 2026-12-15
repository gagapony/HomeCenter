/* Minimal HTTP/1.1 POST client for the ai bridge.
 * Only http:// (LAN), one request at a time, JSON string reply extraction. */
#include "ai/ai_client.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "hal/fs.h"

#define REPLY_MAX 512

static char pending_reply[REPLY_MAX];
static bool pending_ok;
static bool pending_done;
static ai_client_cb_t pending_cb;
static char pending_text[256];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static bool busy;

const char *ai_client_url(void) { return fs_bridge_url(); }

/* extracts the value of "reply": "..." into out, unescaping \\" and \\n */
static bool json_string(const char *body, const char *key, char *out, size_t cap)
{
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
            if (*p == 'n') *out++ = '\n';
            else if (*p == 't') *out++ = '\t';
            else *out++ = *p;
            o++;
            p++;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = '\0';
    return true;
}

static void *worker(void *arg)
{
    (void)arg;
    char text[256];
    pthread_mutex_lock(&mu);
    snprintf(text, sizeof(text), "%s", pending_text);
    pthread_mutex_unlock(&mu);

    /* http://host[:port][/path] */
    const char *url = ai_client_url();
    char host[200] = "127.0.0.1", path[128] = "/ask";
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
        snprintf(path, sizeof(path), "%s", slash);
    } else {
        snprintf(hostport, sizeof(hostport), "%s", h);
    }
    char *colon = strchr(hostport, ':');
    if (colon) {
        *colon = '\0';
        port = atoi(colon + 1);
    }
    snprintf(host, sizeof(host), "%s", hostport);

    char body[512];
    /* the text goes into a JSON string; quotes are stripped, newlines escaped */
    char esc[512];
    size_t e = 0;
    for (const char *s = text; *s && e + 2 < sizeof(esc); s++) {
        if (*s == '"' || *s == '\\') esc[e++] = ' ';
        else if (*s == '\n') { esc[e++] = '\\'; esc[e++] = 'n'; }
        else esc[e++] = *s;
    }
    esc[e] = '\0';
    snprintf(body, sizeof(body), "{\"text\":\"%s\"}", esc);

    char req[1536];
    int rn = snprintf(req, sizeof(req),
                      "POST %s HTTP/1.1\r\nHost: %s\r\nContent-Type: application/json\r\n"
                      "Content-Length: %d\r\nConnection: close\r\n\r\n%s",
                      path, host, (int)strlen(body), body);

    bool ok = false;
    char reply[REPLY_MAX] = "";
    struct addrinfo hints = {0}, *ai = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char portstr[8];
    snprintf(portstr, sizeof(portstr), "%d", port);
    if (getaddrinfo(host, portstr, &hints, &ai) == 0 && ai) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd >= 0) {
            struct timeval tv = {3, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
                size_t off = 0;
                bool sent = true;
                while (off < (size_t)rn) {
                    ssize_t n = send(fd, req + off, (size_t)rn - off, MSG_NOSIGNAL);
                    if (n <= 0) { sent = false; break; }
                    off += (size_t)n;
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
                    if (b && json_string(b + 4, "reply", reply, sizeof(reply))) ok = true;
                }
            }
            close(fd);
        }
        freeaddrinfo(ai);
    }

    pthread_mutex_lock(&mu);
    snprintf(pending_reply, sizeof(pending_reply), "%.*s", (int)sizeof(pending_reply) - 1,
             ok ? reply : "");
    pending_ok = ok;
    pending_done = true;
    busy = false;
    pthread_mutex_unlock(&mu);
    return NULL;
}

void ai_client_ask(const char *text, ai_client_cb_t cb)
{
    pthread_mutex_lock(&mu);
    if (busy) {
        pthread_mutex_unlock(&mu);
        return;
    }
    busy = true;
    pending_done = false;
    pending_cb = cb;
    snprintf(pending_text, sizeof(pending_text), "%s", text ? text : "");
    pthread_mutex_unlock(&mu);

    pthread_t t;
    if (pthread_create(&t, NULL, worker, NULL)) {
        pthread_mutex_lock(&mu);
        busy = false;
        pending_done = true;
        pending_ok = false;
        pending_reply[0] = '\0';
        pthread_mutex_unlock(&mu);
        return;
    }
    pthread_detach(t);
}

void ai_client_poll(void)
{
    ai_client_cb_t cb = NULL;
    bool ok = false;
    char reply[REPLY_MAX];
    pthread_mutex_lock(&mu);
    if (pending_done) {
        pending_done = false;
        ok = pending_ok;
        snprintf(reply, sizeof(reply), "%s", pending_reply);
        cb = pending_cb;
        pending_cb = NULL;
    }
    pthread_mutex_unlock(&mu);
    if (cb) cb(ok, reply);
}
