/* Browser screencast output.
 *
 * Damage rectangles from hal/screen are accumulated, and once per loop
 * iteration the union of them is copied into a staging buffer. A background
 * thread broadcasts frames. Each viewer has a dedicated input reader so
 * RGA work, HTTP requests and slow video writes cannot stall touch reads.
 *
 *   server -> browser: [u8 1][u16 x][u16 y][u16 w][u16 h][w*h rgb565 LE]
 *   browser -> server: [u8 1][u16 x][u16 y][u8 pressed]
 *
 * Everything http/websocket lives in http.c / ws.c; this file only decides
 * when to send what. */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "config/config.h"
#include "hal/input.h"
#include "hal/screen.h"
#include "output/output.h"
#include "output/web/api.h"
#include "output/web/http.h"
#include "output/web/ws.h"

#ifndef HOMECTL_GPU
#define HOMECTL_GPU 0
#endif

#if HOMECTL_GPU
#include "output/web/gpu_mirror.h"
#endif

#define PKT_HDR 9
#define RX_MAX 4096
#define MAX_VIEWERS 4 /* several tabs / screens can watch at once */
#define GPU_MIRROR_INTERVAL_MS 100

static uint32_t mirror_interval_ms = GPU_MIRROR_INTERVAL_MS;

typedef struct {
    pthread_t thread;
    pthread_mutex_t tx;
    atomic_bool done;
    int fd, x, y;
} reader_t;

static pthread_mutex_t pointer_mu = PTHREAD_MUTEX_INITIALIZER;
static reader_t *owner;

static struct {
    output_cfg_t cfg;

    pthread_mutex_t mu;
    lv_area_t pend;
    bool pend_any;
    lv_area_t ready;
    bool ready_any;
    uint16_t *stage; /* browser-facing snapshot */
    uint8_t *tx;     /* packet being sent: PKT_HDR + w*h*2 */
    bool want_full;
    int sw, sh;      /* stream size (may differ from the logical UI on GPU) */

#if HOMECTL_GPU
    gpu_mirror_t *mirror;
    bool gpu;
    bool have_frame;
#endif

    int client[MAX_VIEWERS]; /* websocket fds, -1 = free slot */
    reader_t readers[MAX_VIEWERS];
    atomic_bool stop;
    pthread_t thread;
    bool threaded;
} W = {.client = {-1, -1, -1, -1}};

static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static int get16(const uint8_t *p) { return p[0] | (p[1] << 8); }

static void area_union(lv_area_t *dst, const lv_area_t *a, const lv_area_t *b)
{
    if (a->x1 < dst->x1) dst->x1 = a->x1;
    if (a->y1 < dst->y1) dst->y1 = a->y1;
    if (a->x2 > dst->x2) dst->x2 = a->x2;
    if (a->y2 > dst->y2) dst->y2 = a->y2;
    if (b->x1 < dst->x1) dst->x1 = b->x1;
    if (b->y1 < dst->y1) dst->y1 = b->y1;
    if (b->x2 > dst->x2) dst->x2 = b->x2;
    if (b->y2 > dst->y2) dst->y2 = b->y2;
}

static void drop_viewer(int i)
{
    if (i >= 0 && i < MAX_VIEWERS && W.client[i] >= 0) {
        reader_t *r = &W.readers[i];
        shutdown(r->fd, SHUT_RDWR);
        pthread_join(r->thread, NULL);
        pthread_mutex_destroy(&r->tx);
        close(W.client[i]);
        W.client[i] = -1;
    }
}

static int send_video(int i, size_t len)
{
    reader_t *r = &W.readers[i];
    pthread_mutex_lock(&r->tx);
    int rc = ws_send_binary(r->fd, W.tx, len);
    pthread_mutex_unlock(&r->tx);
    return rc;
}

static int viewer_count(void)
{
    int n = 0;
    for (int i = 0; i < MAX_VIEWERS; i++)
        if (W.client[i] >= 0) n++;
    return n;
}

/* --- screen_output hooks (lvgl thread) --- */

static void web_damage(const lv_area_t *area)
{
#if HOMECTL_GPU
    if (W.gpu) return;
#endif
    if (!W.stage) return;
    pthread_mutex_lock(&W.mu);
    if (W.pend_any) area_union(&W.pend, &W.pend, area);
    else {
        W.pend = *area;
        W.pend_any = true;
    }
    pthread_mutex_unlock(&W.mu);
}

static void web_tick(void)
{
#if HOMECTL_GPU
    if (W.gpu) return;
#endif
    if (!W.stage) return;
    const uint16_t *fb = screen_fb();
    pthread_mutex_lock(&W.mu);
    if (W.pend_any) {
        const lv_area_t *a = &W.pend;
        size_t row = (size_t)lv_area_get_width(a) * 2;
        for (int y = a->y1; y <= a->y2; y++)
            memcpy(W.stage + (size_t)y * W.cfg.w + a->x1, fb + (size_t)y * W.cfg.w + a->x1, row);
        if (W.ready_any) area_union(&W.ready, &W.ready, a);
        else {
            W.ready = *a;
            W.ready_any = true;
        }
        W.pend_any = false;
    }
    pthread_mutex_unlock(&W.mu);
}

static bool web_wants_full_refresh(void)
{
#if HOMECTL_GPU
    if (W.gpu) return false;
#endif
    if (!W.stage) return false;
    pthread_mutex_lock(&W.mu);
    bool v = W.want_full;
    W.want_full = false;
    pthread_mutex_unlock(&W.mu);
    return v;
}

/* --- server thread --- */

static void push_frame(void)
{
    if (!viewer_count()) return;

    int fw = 0, fh = 0;
    pthread_mutex_lock(&W.mu);
    if (W.ready_any) {
        int x = W.ready.x1, y = W.ready.y1;
        int w = lv_area_get_width(&W.ready), h = lv_area_get_height(&W.ready);
        uint8_t *p = W.tx;
        p[0] = 1;
        put16(p + 1, x);
        put16(p + 3, y);
        put16(p + 5, w);
        put16(p + 7, h);
        size_t row = (size_t)w * 2;
        for (int r = 0; r < h; r++)
            memcpy(p + PKT_HDR + (size_t)r * row, W.stage + (size_t)(y + r) * W.cfg.w + x, row);
        W.ready_any = false;
        fw = w;
        fh = h;
    }
    pthread_mutex_unlock(&W.mu);

    if (!fw) return;

    /* Broadcast the same packet. The stream cannot be resynchronised mid
     * packet, so a viewer that cannot keep up drops out (and reconnects). */
    size_t len = (size_t)PKT_HDR + (size_t)fw * fh * 2;
    for (int i = 0; i < MAX_VIEWERS; i++)
        if (W.client[i] >= 0 && send_video(i, len)) drop_viewer(i);
}

#if HOMECTL_GPU
static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)(ts.tv_nsec / 1000000);
}

/* Capture one complete logical frame through the RGA mirror.  Returns true
 * when a frame was successfully captured; a full packet is only sent when
 * it differs from the previous one, unless `force` is set (new viewer). */
static bool gpu_push_frame(bool force)
{
    if (!W.mirror || !viewer_count()) return false;
    if (!gpu_mirror_capture(W.mirror, W.stage, W.sw, W.sh)) return false;

    size_t payload = (size_t)W.sw * W.sh * 2;
    if (!force && W.have_frame && memcmp(W.tx + PKT_HDR, W.stage, payload) == 0) return true;

    uint8_t *p = W.tx;
    p[0] = 1;
    put16(p + 1, 0);
    put16(p + 3, 0);
    put16(p + 5, W.sw);
    put16(p + 7, W.sh);
    memcpy(p + PKT_HDR, W.stage, payload);
    W.have_frame = true;

    for (int i = 0; i < MAX_VIEWERS; i++)
        if (W.client[i] >= 0 && send_video(i, PKT_HDR + payload)) drop_viewer(i);
    return true;
}
#endif

static void on_ws_data(void *ctx, const uint8_t *p, size_t n, bool ping)
{
    reader_t *r = ctx;
    if (ping) {
        pthread_mutex_lock(&r->tx);
        if (ws_send_pong(r->fd, p, n)) shutdown(r->fd, SHUT_RDWR);
        pthread_mutex_unlock(&r->tx);
        return;
    }
    if (n < 6 || p[0] != 1) return;
    int x = get16(p + 1), y = get16(p + 3);
    bool pressed = p[5] != 0;
    /* The browser talks in stream pixels.  On the GPU mirror the stream may
     * be a scaled proxy of the logical LVGL display. */
    if (W.sw > 0 && W.sh > 0 && (W.sw != W.cfg.w || W.sh != W.cfg.h)) {
        x = x * W.cfg.w / W.sw;
        y = y * W.cfg.h / W.sh;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= W.cfg.w) x = W.cfg.w - 1;
    if (y >= W.cfg.h) y = W.cfg.h - 1;
    /* One logical pointer: another viewer cannot release this gesture. */
    pthread_mutex_lock(&pointer_mu);
    if (!owner && pressed) owner = r;
    if (owner == r) {
        r->x = x;
        r->y = y;
        input_push(x, y, pressed);
        if (!pressed) owner = NULL;
    }
    pthread_mutex_unlock(&pointer_mu);
}

static void *read_pointer(void *arg)
{
    reader_t *r = arg;
    uint8_t buf[1024];
    size_t used = 0;
    bool closed = false;
    while (!closed && used < sizeof(buf)) {
        ssize_t n = recv(r->fd, buf + used, sizeof(buf) - used, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
        size_t consumed = ws_consume(buf, used, r, on_ws_data, &closed);
        used -= consumed;
        if (used) memmove(buf, buf + consumed, used);
    }
    pthread_mutex_lock(&pointer_mu);
    if (owner == r) {
        input_push(r->x, r->y, false);
        owner = NULL;
    }
    pthread_mutex_unlock(&pointer_mu);
    r->done = true;
    return NULL;
}

static void add_viewer(int fd)
{
    char hello[64];
    snprintf(hello, sizeof(hello), "{\"w\":%d,\"h\":%d}", W.sw, W.sh);
    if (ws_send_text(fd, hello)) {
        close(fd);
        return;
    }
    struct timeval tv = {2, 0}; /* a live browser always drains */
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int slot = -1;
    for (int i = 0; i < MAX_VIEWERS; i++)
        if (W.client[i] < 0) {
            slot = i;
            break;
        }
    if (slot < 0) { /* all slots taken: recycle the oldest */
        slot = 0;
        drop_viewer(0);
    }
    reader_t *r = &W.readers[slot];
    r->fd = fd;
    r->done = false;
    /* Clear the HTTP request timeout: idle viewers are normal. */
    struct timeval idle = {0};
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &idle, sizeof(idle)) ||
        pthread_mutex_init(&r->tx, NULL)) {
        close(fd);
        return;
    }
    if (pthread_create(&r->thread, NULL, read_pointer, r)) {
        pthread_mutex_destroy(&r->tx);
        close(fd);
        return;
    }
    W.client[slot] = fd;

    /* make sure the new viewer gets a complete picture */
    pthread_mutex_lock(&W.mu);
    W.want_full = true;
    pthread_mutex_unlock(&W.mu);
}

static void handle_connection(int fd)
{
    /* ip allow list from the host config (empty = allow everyone) */
    struct sockaddr_in peer = {0};
    socklen_t pl = sizeof(peer);
    if (getpeername(fd, (struct sockaddr *)&peer, &pl) == 0 &&
        !config_ip_allowed(peer.sin_addr.s_addr)) {
        http_send_error(fd, 403, "Forbidden");
        close(fd);
        return;
    }

    struct timeval tv = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    char req[RX_MAX];
    if (!http_read_request(fd, req, sizeof(req))) {
        close(fd);
        return;
    }
    char method[8] = {0}, path[512] = {0};
    if (!http_method_path(req, method, sizeof(method), path, sizeof(path))) {
        http_send_error(fd, 400, "Bad Request");
        close(fd);
        return;
    }
    bool is_get = !strcmp(method, "GET");
    if (!strcmp(path, "/ws")) {
        if (is_get && ws_accept(fd, req) == 0) {
            add_viewer(fd); /* fd now belongs to the websocket */
            return;
        }
        close(fd);
        return;
    }
    /* admin json api */
    if (!strncmp(path, "/api/", 5)) {
        if (!api_handle(fd, method, path, req, W.cfg.upload_max_bytes))
            http_send_error(fd, 404, "Not Found");
        close(fd);
        return;
    }
    if (!is_get) {
        http_send_error(fd, 405, "Method Not Allowed");
        close(fd);
        return;
    }
    http_serve_file(fd, W.cfg.root, path);
    close(fd);
}

static void *server_thread(void *arg)
{
    (void)arg;
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        perror("socket");
        return NULL;
    }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)W.cfg.port);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) || listen(lfd, 8)) {
        perror("bind/listen");
        close(lfd);
        return NULL;
    }
    printf("[web] http://0.0.0.0:%d/  (%dx%d)\n", W.cfg.port, W.sw, W.sh);
    fflush(stdout);

#if HOMECTL_GPU
    uint64_t next_gpu_capture = 0;
#endif
    while (!W.stop) {
#if HOMECTL_GPU
        if (W.gpu) {
            uint64_t now = monotonic_ms();
            bool force;
            pthread_mutex_lock(&W.mu);
            force = W.want_full;
            pthread_mutex_unlock(&W.mu);
            if (W.mirror && viewer_count() && (force || now >= next_gpu_capture)) {
                if (gpu_push_frame(force) && force) {
                    pthread_mutex_lock(&W.mu);
                    W.want_full = false;
                    pthread_mutex_unlock(&W.mu);
                }
                next_gpu_capture = now + mirror_interval_ms;
            }
        } else
#endif
        {
            push_frame();
        }

        for (int i = 0; i < MAX_VIEWERS; i++)
            if (W.client[i] >= 0 && W.readers[i].done) drop_viewer(i);
        struct pollfd listener = {.fd = lfd, .events = POLLIN};
        if (poll(&listener, 1, 4) > 0 && (listener.revents & POLLIN)) {
            int cfd = accept(lfd, NULL, NULL);
            if (cfd >= 0) handle_connection(cfd);
        }
    }
    for (int i = 0; i < MAX_VIEWERS; i++) drop_viewer(i);
    close(lfd);
    return NULL;
}

static void web_shutdown(void)
{
    if (W.threaded) {
        W.stop = 1;
        pthread_join(W.thread, NULL);
        W.threaded = false;
    }
#if HOMECTL_GPU
    if (W.mirror) {
        gpu_mirror_close(W.mirror);
        W.mirror = NULL;
    }
#endif
}

static const screen_output_t web_output = {
    .name = "web",
    .damage = web_damage,
    .tick = web_tick,
    .wants_full_refresh = web_wants_full_refresh,
    .shutdown = web_shutdown,
};

const screen_output_t *output_web_create(const output_cfg_t *cfg)
{
    if (!cfg || cfg->port <= 0) return output_none_create(cfg); /* disabled */

    W.cfg = *cfg;
    if (getenv("HOMECTL_MIRROR_MS")) {
        unsigned long ms = strtoul(getenv("HOMECTL_MIRROR_MS"), NULL, 10);
        if (ms >= 100 && ms <= 60000) mirror_interval_ms = (uint32_t)ms;
    }
    W.sw = cfg->w;
    W.sh = cfg->h;
#if HOMECTL_GPU
    W.gpu = screen_uses_gpu();
    if (W.gpu) {
        W.sw = screen_w();
        W.sh = screen_h();
        /* Raw RGB565: half dimensions at 10 Hz cost ~37 Mbit/s at 720p.
         * Keep the panel native and let RGA downscale only the web stream. */
        int pct = 50;
        if (getenv("HOMECTL_MIRROR_SCALE")) pct = atoi(getenv("HOMECTL_MIRROR_SCALE"));
        if (pct >= 25 && pct <= 100) {
            W.sw = screen_w() * pct / 100;
            W.sh = screen_h() * pct / 100;
        }
        W.mirror = gpu_mirror_open(screen_w(), screen_h(), screen_gpu_rotation());
        if (!W.mirror)
            fprintf(stderr, "[web] GPU mirror is unavailable; browser will get no video\n");
        W.have_frame = false;
        W.want_full = false;
    }
#endif
    if (W.sw <= 0 || W.sh <= 0) {
        W.sw = cfg->w;
        W.sh = cfg->h;
    }
    W.stage = malloc((size_t)W.sw * W.sh * 2);
    W.tx = malloc((size_t)W.sw * W.sh * 2 + PKT_HDR);
    if (!W.stage || !W.tx) abort();
    pthread_mutex_init(&W.mu, NULL);
    for (int i = 0; i < MAX_VIEWERS; i++) W.client[i] = -1;

    if (pthread_create(&W.thread, NULL, server_thread, NULL)) {
        perror("pthread_create");
        free(W.stage);
        free(W.tx);
        W.stage = NULL;
#if HOMECTL_GPU
        if (W.mirror) {
            gpu_mirror_close(W.mirror);
            W.mirror = NULL;
        }
#endif
        return output_none_create(cfg);
    }
    W.threaded = true;
    return &web_output;
}
