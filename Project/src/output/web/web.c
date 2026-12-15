/* Browser screencast output.
 *
 * Damage rectangles from hal/screen are accumulated, and once per loop
 * iteration the union of them is copied into a staging buffer. A background
 * thread streams those rectangles to the one connected browser and pushes its
 * touch events into hal/input.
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
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "hal/fs.h"
#include "hal/input.h"
#include "hal/screen.h"
#include "output/output.h"
#include "output/web/http.h"
#include "output/web/ws.h"

#define PKT_HDR 9
#define RX_MAX 4096
#define MAX_VIEWERS 4 /* several tabs / screens can watch at once */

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

    int client[MAX_VIEWERS]; /* websocket fds, -1 = free slot */
    volatile int stop;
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
        close(W.client[i]);
        W.client[i] = -1;
    }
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
        if (W.client[i] >= 0 && ws_send_binary(W.client[i], W.tx, len)) drop_viewer(i);
}

static void on_ws_data(const uint8_t *p, size_t n)
{
    if (n < 6 || p[0] != 1) return;
    int x = get16(p + 1), y = get16(p + 3);
    bool pressed = p[5] != 0;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= W.cfg.w) x = W.cfg.w - 1;
    if (y >= W.cfg.h) y = W.cfg.h - 1;
    input_push(x, y, pressed);
}

static void add_viewer(int fd)
{
    char hello[64];
    snprintf(hello, sizeof(hello), "{\"w\":%d,\"h\":%d}", W.cfg.w, W.cfg.h);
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
    W.client[slot] = fd;

    /* make sure the new viewer gets a complete picture */
    pthread_mutex_lock(&W.mu);
    W.want_full = true;
    pthread_mutex_unlock(&W.mu);
}

/* GET /api/wallpaper -> the wallpaper currently in use */
static void serve_current_wallpaper(int fd)
{
    char file[600];
    if (!fs_wallpaper_latest(file, sizeof(file))) {
        static const char *const fb[] = {"assets/wallpaper.jpg", "assets/wallpaper.png"};
        file[0] = '\0';
        for (unsigned i = 0; i < 2; i++)
            if (fs_exists(fb[i])) snprintf(file, sizeof(file), "%s", fb[i]);
    }
    if (!file[0]) {
        http_send_error(fd, 404, "No Wallpaper");
        return;
    }
    http_serve_path(fd, file);
}

/* POST /api/wallpaper (raw jpeg/png body) -> store + ask the ui to reload */
static bool handle_wallpaper_upload(int fd, const char *req)
{
    const size_t max = (size_t)(W.cfg.upload_max_bytes > 0 ? W.cfg.upload_max_bytes : 8 * 1024 * 1024);
    size_t len = http_content_length(req);
    if (len == 0) {
        http_send_error(fd, 400, "Empty Body");
        return true;
    }
    if (len > max) {
        http_send_error(fd, 413, "Too Large");
        return true;
    }
    uint8_t *buf = malloc(len);
    if (!buf) {
        http_send_error(fd, 500, "Out Of Memory");
        return true;
    }
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, buf + got, len - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    const char *ext = NULL;
    if (got == len) {
        if (len > 3 && buf[0] == 0xFF && buf[1] == 0xD8 && buf[2] == 0xFF) ext = "jpg";
        else if (len > 8 && !memcmp(buf, "\x89PNG\r\n\x1a\n", 8)) ext = "png";
    }
    char out[600] = "";
    bool ok = ext && fs_wallpaper_store(buf, len, ext, out, sizeof(out));
    free(buf);
    if (!ok) {
        http_send_error(fd, 415, "Expected JPEG or PNG");
        return true;
    }
    if (W.cfg.on_assets_changed) W.cfg.on_assets_changed();
    char body[256];
    int n = snprintf(body, sizeof(body), "{\"ok\":true,\"bytes\":%zu}", got);
    char hdr[256];
    int m = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                     "Content-Length: %d\r\nConnection: close\r\n\r\n",
                     n);
    send(fd, hdr, (size_t)m, MSG_NOSIGNAL);
    send(fd, body, (size_t)n, MSG_NOSIGNAL);
    return true;
}

static void handle_connection(int fd)
{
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
    bool is_post = !strcmp(method, "POST");
    if (!strcmp(path, "/ws")) {
        if (is_get && ws_accept(fd, req) == 0) {
            add_viewer(fd); /* fd now belongs to the websocket */
            return;
        }
        close(fd);
        return;
    }
    if (!strcmp(path, "/api/wallpaper")) {
        if (is_post) {
            handle_wallpaper_upload(fd, req);
            close(fd);
            return;
        }
        if (is_get) {
            serve_current_wallpaper(fd);
            close(fd);
            return;
        }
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
    printf("[web] http://0.0.0.0:%d/  (%dx%d)\n", W.cfg.port, W.cfg.w, W.cfg.h);
    fflush(stdout);

    while (!W.stop) {
        push_frame();

        struct pollfd pfd[1 + MAX_VIEWERS];
        int slot[1 + MAX_VIEWERS];
        int nf = 0;
        pfd[nf].fd = lfd;
        pfd[nf].events = POLLIN;
        nf++;
        for (int i = 0; i < MAX_VIEWERS; i++) {
            if (W.client[i] < 0) continue;
            slot[nf] = i;
            pfd[nf].fd = W.client[i];
            pfd[nf].events = POLLIN;
            nf++;
        }
        if (poll(pfd, (nfds_t)nf, 4) <= 0) continue;

        if (pfd[0].revents & POLLIN) {
            int cfd = accept(lfd, NULL, NULL);
            if (cfd >= 0) handle_connection(cfd);
        }
        for (int k = 1; k < nf; k++) {
            if (!(pfd[k].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            int ci = slot[k];
            if (W.client[ci] < 0) continue;
            uint8_t buf[1024];
            ssize_t n = recv(W.client[ci], buf, sizeof(buf), 0);
            if (n <= 0) {
                drop_viewer(ci);
            } else {
                bool closed = false;
                ws_consume(buf, (size_t)n, W.client[ci], on_ws_data, &closed);
                if (closed) drop_viewer(ci);
            }
        }
    }
    for (int i = 0; i < MAX_VIEWERS; i++) drop_viewer(i);
    close(lfd);
    return NULL;
}

static void web_shutdown(void)
{
    if (!W.threaded) return;
    W.stop = 1;
    pthread_join(W.thread, NULL);
    W.threaded = false;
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
    W.stage = malloc((size_t)cfg->w * cfg->h * 2);
    W.tx = malloc((size_t)cfg->w * cfg->h * 2 + PKT_HDR);
    if (!W.stage || !W.tx) abort();
    pthread_mutex_init(&W.mu, NULL);
    for (int i = 0; i < MAX_VIEWERS; i++) W.client[i] = -1;

    if (pthread_create(&W.thread, NULL, server_thread, NULL)) {
        perror("pthread_create");
        free(W.stage);
        free(W.tx);
        W.stage = NULL;
        return output_none_create(cfg);
    }
    W.threaded = true;
    return &web_output;
}
