/* 3D printer page (widget drawn).
 *
 * Layout ported from the KSDIY-F101 Bambu panel (Pages/Home/HomeView.c
 * landscape layout + Pages/Print + Pages/Control sheets), Apache-2.0,
 * https://github.com/Kevincoooool/KSDIY-F101
 *
 * The page reads the bridge's direct LAN printer service (MQTT/TLS 8883,
 * camera TLS 6000, FTPS 990). No printer access code is stored in the UI
 * or in this repository; it lives only in the ignored config/printer.json.
 *
 *   ┌ device card ┐ ┌ 当前任务 .............. [任务详情] ┐
 *   │ name        │ │ [thumb] file / 42% / remain       │
 *   │ ● 在线 打印中│ │         [=========------] layer   │
 *   │  printer    │ ├ 喷头 ────┬ 热床 ────┬ AMS ──────┤
 *   │  picture    │ └ 相机 存储 控制 耗材 ─────────────┘
 *   │ SN / link   │
 *   └─────────────┘
 *
 * Everything is sized from CFG. Values come from printer_client, which polls
 * the bridge snapshot; the panel never speaks MQTT itself. */
#include "ui/pages/printer/printer_page.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "ai/ai_client.h"
#include "ai/printer_client.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "ui/core/glass.h"
#include "ui/core/ui.h"
#include "ui/pages/printer/printer_internal.h"

printer_ui_t PR;
static uint32_t last_tick;

/* Direct camera and FTPS cover cache. Both images are fetched by a worker
 * thread and handed to LVGL through the *_seq counters; LVGL is only touched
 * from printer_page_tick() on the UI thread. */
#define PR_CAMERA_FS "/tmp/homectl-printer-camera.jpg"
#define PR_COVER_FS "/tmp/homectl-printer-cover.png"
#define PR_COVER_LV "A:/tmp/homectl-printer-cover.png"

static lv_obj_t *img_camera, *img_cover;
static lv_obj_t *ph_camera, *ph_cover;
static uint8_t *camera_rgb;
/* Single-slot mailbox. The producer never writes a displayed buffer. */
static uint8_t *pending_rgb;
static int pending_w, pending_h;
static lv_image_dsc_t camera_dsc;
static pthread_t media_thread;
static pthread_mutex_t media_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t media_cv = PTHREAD_COND_INITIALIZER;
static bool media_started, media_stopping;
static int media_camera_w, media_camera_h;
static uint32_t media_cover_seq;
static uint32_t media_seen_cover;

static uint32_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

typedef struct {
    FILE *f;
    uint8_t *rgb;
    int stride;
} camera_jpg_t;

static size_t camera_jpg_in(JDEC *jd, uint8_t *buf, size_t len)
{
    camera_jpg_t *c = jd->device;
    if (buf) return fread(buf, 1, len, c->f);
    return fseek(c->f, (long)len, SEEK_CUR) == 0 ? len : 0;
}

static int camera_jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
    camera_jpg_t *c = jd->device;
    int w = r->right - r->left + 1, h = r->bottom - r->top + 1;
    const uint8_t *src = bitmap;
    for (int y = 0; y < h; y++)
        memcpy(c->rgb + (size_t)(r->top + y) * c->stride + (size_t)r->left * 3,
               src + (size_t)y * w * 3, (size_t)w * 3);
    return 1;
}

static uint8_t *decode_camera_jpeg(const char *path, int *out_w, int *out_h)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    camera_jpg_t c = {.f = f};
    uint8_t *work = malloc(4096);
    JDEC *jd = calloc(1, sizeof(JDEC));
    uint8_t *rgb = NULL;
    if (work && jd && jd_prepare(jd, camera_jpg_in, work, 4096, &c) == JDR_OK &&
        jd->width > 0 && jd->height > 0 && (long long)jd->width * jd->height <= 4 * 1024 * 1024) {
        c.stride = jd->width * 3;
        rgb = malloc((size_t)c.stride * jd->height);
        c.rgb = rgb;
        if (rgb && jd_decomp(jd, camera_jpg_out, 0) != JDR_OK) {
            free(rgb);
            rgb = NULL;
        } else if (rgb) {
            *out_w = jd->width;
            *out_h = jd->height;
        }
    }
    free(work);
    free(jd);
    fclose(f);
    return rgb;
}

static uint32_t media_hash(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void media_wait(uint32_t ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += (time_t)(ms / 1000);
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&media_mu);
    if (!media_stopping) pthread_cond_timedwait(&media_cv, &media_mu, &ts);
    pthread_mutex_unlock(&media_mu);
}

static bool media_fetch(const char *url, const char *fs_path, uint32_t *hash)
{
    uint8_t *body = NULL;
    size_t len = 0;
    if (!ai_client_http("GET", url, NULL, NULL, 0, &body, &len, 1024 * 1024) || !body || !len) {
        free(body);
        return false;
    }
    uint32_t h = media_hash(body, len);
    if (*hash == h) {
        free(body);
        return false;
    }
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.tmp", fs_path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(body, 1, len, f) == len;
    if (f) fclose(f);
    free(body);
    if (!ok || rename(tmp, fs_path) != 0) {
        unlink(tmp);
        return false;
    }
    *hash = h;
    return true;
}

static void *printer_media_worker(void *arg)
{
    (void)arg;
    char camera_url[320], cover_url[256];
    snprintf(camera_url, sizeof(camera_url), "/printer/camera?width=%d&height=%d",
             media_camera_w, media_camera_h);
    snprintf(cover_url, sizeof(cover_url), "/printer/cover");

    uint32_t camera_hash = 0, cover_hash = 0;
    uint32_t last_camera = 0, last_cover = 0;
    for (;;) {
        pthread_mutex_lock(&media_mu);
        bool stop = media_stopping;
        pthread_mutex_unlock(&media_mu);
        if (stop) break;

        if (printer_client_configured()) {
            uint32_t now = mono_ms();
            if (!last_camera || now - last_camera >= 1000) {
                if (media_fetch(camera_url, PR_CAMERA_FS, &camera_hash)) {
                    int w, h;
                    uint8_t *rgb = decode_camera_jpeg(PR_CAMERA_FS, &w, &h);
                    if (rgb) {
                        pthread_mutex_lock(&media_mu);
                        uint8_t *old = pending_rgb;
                        pending_rgb = rgb;
                        pending_w = w;
                        pending_h = h;
                        pthread_mutex_unlock(&media_mu);
                        free(old);
                    } else camera_hash = 0; /* retry a transient decode failure */
                }
                last_camera = now;
            }
            if (!last_cover || now - last_cover >= 4000) {
                if (media_fetch(cover_url, PR_COVER_FS, &cover_hash)) {
                    pthread_mutex_lock(&media_mu);
                    media_cover_seq++;
                    pthread_cond_broadcast(&media_cv);
                    pthread_mutex_unlock(&media_mu);
                }
                last_cover = now;
            }
        }
        media_wait(200);
    }
    return NULL;
}

static void media_start(void)
{
    if (media_started) return;
    unlink(PR_CAMERA_FS);
    unlink(PR_COVER_FS);
    pthread_mutex_lock(&media_mu);
    media_stopping = false;
    media_cover_seq = 0;
    media_camera_w = CFG.pr_camera_w;
    media_camera_h = CFG.pr_camera_h;
    pthread_mutex_unlock(&media_mu);
    media_seen_cover = 0;
    if (pthread_create(&media_thread, NULL, printer_media_worker, NULL) == 0)
        media_started = true;
}

static void media_shutdown(void)
{
    if (!media_started) return;
    pthread_mutex_lock(&media_mu);
    media_stopping = true;
    pthread_cond_broadcast(&media_cv);
    pthread_mutex_unlock(&media_mu);
    pthread_join(media_thread, NULL);
    free(pending_rgb);
    pending_rgb = NULL;
    media_started = false;
    unlink(PR_CAMERA_FS);
    unlink(PR_COVER_FS);
}

static void media_update(void)
{
    pthread_mutex_lock(&media_mu);
    uint8_t *rgb = pending_rgb;
    pending_rgb = NULL;
    int w = pending_w, h = pending_h;
    uint32_t cover_seq = media_cover_seq;
    pthread_mutex_unlock(&media_mu);

    if (rgb && img_camera) {
        bool resize = !camera_rgb || camera_dsc.header.w != w || camera_dsc.header.h != h;
        lv_image_cache_drop(&camera_dsc);
        uint8_t *old = camera_rgb;
        camera_rgb = rgb;
        memset(&camera_dsc, 0, sizeof(camera_dsc));
        camera_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        camera_dsc.header.cf = LV_COLOR_FORMAT_RGB888;
        camera_dsc.header.w = (uint32_t)w;
        camera_dsc.header.h = (uint32_t)h;
        camera_dsc.header.stride = (uint32_t)w * 3;
        camera_dsc.data = camera_rgb;
        camera_dsc.data_size = (uint32_t)(w * 3 * h);
        if (resize) {
            lv_image_set_src(img_camera, &camera_dsc);
            lv_obj_set_hidden(img_camera, false);
            if (ph_camera) lv_obj_set_hidden(ph_camera, true);
        } else {
            /* Same descriptor and geometry: only its pixels changed. */
            lv_obj_invalidate(img_camera);
        }
        free(old);
    } else free(rgb);
    if (img_cover && cover_seq != media_seen_cover) {
        media_seen_cover = cover_seq;
        lv_image_cache_drop(PR_COVER_LV);
        lv_image_set_src(img_cover, PR_COVER_LV);
        lv_obj_set_hidden(img_cover, false);
        if (ph_cover) lv_obj_set_hidden(ph_cover, true);
    }
}

const char *printer_status_text(const char *s)
{
    if (!s) return "—";
    if (!strcasecmp(s, "printing") || !strcasecmp(s, "running")) return "打印中";
    if (!strcasecmp(s, "paused") || !strcasecmp(s, "pause") ||
        !strcasecmp(s, "pausing")) return "已暂停";
    if (!strcasecmp(s, "prepare") || !strcasecmp(s, "preparing")) return "准备中";
    if (!strcasecmp(s, "finish") || !strcasecmp(s, "finished")) return "已完成";
    if (!strcasecmp(s, "failed") || !strcasecmp(s, "error")) return "失败";
    if (!strcasecmp(s, "idle")) return "空闲中";
    if (!strcasecmp(s, "unknown") || !strcasecmp(s, "unavailable")) return "—";
    return s;
}

static void on_control(lv_event_t *e)
{
    (void)e;
    printer_sheet_control_open();
}

static void on_job(lv_event_t *e)
{
    (void)e;
    printer_sheet_job_open();
}

static void on_settings(lv_event_t *e)
{
    (void)e;
    printer_sheet_settings_open();
}

static lv_obj_t *temp_tile(lv_obj_t *parent, const char *caption, lv_obj_t **value,
                           lv_obj_t **target)
{
    lv_obj_t *tile = ui_card(parent, CFG.pad_sm);
    lv_obj_set_width(tile, 0);
    lv_obj_set_flex_grow(tile, 1);
    lv_obj_set_height(tile, lv_pct(100));
    lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tile, 0, 0);

    ui_label(tile, caption, CFG.font_small, CFG.text_dim);
    lv_obj_t *r = ui_row(tile, CFG.gap / 2);
    *value = ui_label(r, "—", CFG.font_num, CFG.text);
    if (target) {
        *target = ui_label(r, "—", CFG.font_small, CFG.text_dim);
        lv_obj_set_flex_grow(*target, 1);
        lv_obj_set_style_text_align(*target, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(*target, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(*target, lv_font_get_line_height(CFG.font_small));
    }
    return tile;
}

void printer_page_build(lv_obj_t *parent, const hc_host_api_t *host)
{
    memset(&PR, 0, sizeof(PR));
    last_tick = 0;
    if (camera_rgb) {
        lv_image_cache_drop(&camera_dsc);
        free(camera_rgb);
        camera_rgb = NULL;
    }

    if (host) {
        snprintf(PR.ip, sizeof(PR.ip), "%s", host->config_get("ip", ""));
        snprintf(PR.model, sizeof(PR.model), "%s", host->config_get("model", ""));
        snprintf(PR.serial, sizeof(PR.serial), "%s", host->config_get("serial", ""));
    }

    const int pad = CFG.pad_sm;
    const int gap = CFG.gap;

    lv_obj_t *row = ui_row(parent, gap);
    lv_obj_set_flex_grow(row, 1);

    /* left: device card */
    lv_obj_t *dev = ui_card(row, pad);
    lv_obj_set_width(dev, lv_pct(CFG.pr_device_w_pct));
    lv_obj_set_height(dev, lv_pct(100));
    lv_obj_set_flex_flow(dev, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(dev, CFG.gap_sm, 0);

    PR.lbl_name = ui_label(dev, PR.model[0] ? PR.model : "打印机", CFG.font_title, CFG.text);
    lv_obj_set_width(PR.lbl_name, lv_pct(100));
    lv_label_set_long_mode(PR.lbl_name, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *state = ui_row(dev, CFG.gap_sm);
    PR.dot = ui_dot(state, CFG.text_dim, CFG.pr_device_dot);
    PR.lbl_online = ui_label(state, "—", CFG.font_small, CFG.text_dim);
    PR.lbl_state = ui_label(state, "—", CFG.font_small, CFG.text_dim);

    lv_obj_t *cam = lv_obj_create(dev);
    lv_obj_set_width(cam, lv_pct(100));
    lv_obj_set_height(cam, CFG.pr_camera_h);
    ui_glass_surface(cam, UI_GLASS_WIDGET, CFG.radius_sm);
    lv_obj_set_scrollable(cam, false);
    lv_obj_set_style_pad_all(cam, 0, 0);
    /* Let the image path clip itself to the rounded frame instead of
     * rendering the children through intermediate corner layers on every
     * deck transform. */
    ph_camera = ui_label(cam, LV_SYMBOL_VIDEO, CFG.font_title, CFG.text_dim);
    lv_obj_center(ph_camera);
    img_camera = lv_image_create(cam);
    lv_obj_set_style_radius(img_camera, CFG.radius_sm, 0);
    lv_obj_set_size(img_camera, lv_pct(100), lv_pct(100));
    lv_image_set_inner_align(img_camera, LV_IMAGE_ALIGN_COVER);
    lv_obj_set_clickable(img_camera, false);
    lv_obj_set_hidden(img_camera, true);

    /* Absorb the leftover card height so the info and button sit on the
     * bottom edge without adding another glass layer. */
    lv_obj_t *spacer = lv_obj_create(dev);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, lv_pct(100), 0);
    lv_obj_set_flex_grow(spacer, 1);
    lv_obj_set_scrollable(spacer, false);
    lv_obj_set_clickable(spacer, false);

    PR.lbl_serial = ui_label(dev, PR.serial[0] ? PR.serial : "—", CFG.font_small, CFG.text_dim);
    lv_obj_set_width(PR.lbl_serial, lv_pct(100));
    lv_label_set_long_mode(PR.lbl_serial, LV_LABEL_LONG_MODE_DOTS);
    char ipbuf[128];
    snprintf(ipbuf, sizeof(ipbuf), "LAN %s", PR.ip[0] ? PR.ip : "—");
    PR.lbl_ip = ui_label(dev, ipbuf, CFG.font_small, CFG.text_dim);
    lv_obj_set_width(PR.lbl_ip, lv_pct(100));
    lv_label_set_long_mode(PR.lbl_ip, LV_LABEL_LONG_MODE_DOTS);

    ui_button_ex(dev, "局域网直连", UI_BTN_SUBTLE, UI_BTN_FULL, CFG.pr_btn_sm,
                 on_settings, NULL);

    /* right: workspace */
    lv_obj_t *ws = ui_col(row, gap);
    lv_obj_set_width(ws, 0);
    lv_obj_set_flex_grow(ws, 1);
    lv_obj_set_height(ws, lv_pct(100));

    lv_obj_t *job = ui_card(ws, pad);
    lv_obj_set_width(job, lv_pct(100));
    lv_obj_set_flex_grow(job, 1);
    lv_obj_set_flex_flow(job, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(job, CFG.gap_sm, 0);

    lv_obj_t *jh = ui_row(job, gap);
    lv_obj_t *jt = ui_label(jh, "当前任务", CFG.font, CFG.text);
    lv_obj_set_flex_grow(jt, 1);
    ui_button_ex(jh, "任务详情", UI_BTN_SUBTLE, UI_BTN_FIT, CFG.pr_btn_xs, on_job, NULL);

    lv_obj_t *jb = ui_row(job, gap);
    lv_obj_set_flex_grow(jb, 1);

    lv_obj_t *thumb = lv_obj_create(jb);
    lv_obj_remove_style_all(thumb);
    lv_obj_set_size(thumb, CFG.pr_thumb, CFG.pr_thumb);
    ui_glass_surface(thumb, UI_GLASS_WIDGET, CFG.radius_sm);
    lv_obj_set_style_pad_all(thumb, 0, 0);
    lv_obj_set_scrollable(thumb, false);
    ph_cover = ui_label(thumb, LV_SYMBOL_FILE, CFG.font_title, CFG.text_dim);
    lv_obj_center(ph_cover);
    img_cover = lv_image_create(thumb);
    lv_obj_set_style_radius(img_cover, CFG.radius_sm, 0);
    lv_obj_set_size(img_cover, lv_pct(100), lv_pct(100));
    lv_image_set_inner_align(img_cover, LV_IMAGE_ALIGN_CONTAIN);
    lv_obj_set_clickable(img_cover, false);
    lv_obj_set_hidden(img_cover, true);
    lv_obj_set_clickable(thumb, true);
    lv_obj_add_event_cb(thumb, on_job, LV_EVENT_CLICKED, NULL);

    lv_obj_t *det = ui_col(jb, CFG.gap_sm);
    lv_obj_set_width(det, 0);
    lv_obj_set_flex_grow(det, 1);

    PR.lbl_file = ui_label(det, "—", CFG.font, CFG.text);
    lv_obj_set_width(PR.lbl_file, lv_pct(100));
    lv_label_set_long_mode(PR.lbl_file, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *pr = ui_row(det, CFG.gap_sm);
    PR.lbl_pct = ui_label(pr, "—", CFG.font_num, CFG.accent);
    PR.lbl_remain = ui_label(pr, "剩余 —", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(PR.lbl_remain, 1);
    lv_obj_set_style_text_align(PR.lbl_remain, LV_TEXT_ALIGN_RIGHT, 0);

    PR.bar = ui_bar(det, 0);

    PR.lbl_layer = ui_label(det, "—", CFG.font_small, CFG.text_dim);
    lv_obj_set_width(PR.lbl_layer, lv_pct(100));
    lv_label_set_long_mode(PR.lbl_layer, LV_LABEL_LONG_MODE_DOTS);

    /* temperatures */
    lv_obj_t *temps = ui_row(ws, gap);
    lv_obj_set_height(temps, CFG.pr_temp_row_h);
    temp_tile(temps, "喷头", &PR.lbl_nozzle_val, &PR.lbl_nozzle_tgt);
    temp_tile(temps, "热床", &PR.lbl_bed_val, &PR.lbl_bed_tgt);
    temp_tile(temps, "AMS", &PR.lbl_ams_val, NULL);

    /* page shortcuts */
    lv_obj_t *acts = ui_row(ws, gap);
    lv_obj_set_height(acts, CFG.pr_shortcut_row_h);
    ui_icon_button(acts, LV_SYMBOL_LIST, "任务", on_job, NULL);
    ui_icon_button(acts, LV_SYMBOL_BARS, "控制", on_control, NULL);
    ui_icon_button(acts, LV_SYMBOL_SETTINGS, "设置", on_settings, NULL);

    media_start();
    printer_page_tick();
}

static void set_label(lv_obj_t *label, const char *text)
{
    if (!label || !text) return;
    const char *cur = lv_label_get_text(label);
    if (cur && !strcmp(cur, text)) return;
    lv_label_set_text(label, text);
}

static void set_text_color(lv_obj_t *obj, lv_color_t color)
{
    if (!obj) return;
    lv_color_t cur = lv_obj_get_style_text_color(obj, LV_PART_MAIN);
    if (!lv_color_eq(cur, color)) lv_obj_set_style_text_color(obj, color, 0);
}

static void set_bg_color(lv_obj_t *obj, lv_color_t color)
{
    if (!obj) return;
    lv_color_t cur = lv_obj_get_style_bg_color(obj, LV_PART_MAIN);
    if (!lv_color_eq(cur, color)) lv_obj_set_style_bg_color(obj, color, 0);
}

static void fmt_remaining(int mins, char *out, size_t cap)
{
    if (mins < 0) {
        snprintf(out, cap, "剩余 —");
    } else if (mins >= 60) {
        snprintf(out, cap, "剩余 %d 小时 %d 分钟", mins / 60, mins % 60);
    } else {
        snprintf(out, cap, "剩余 %d 分钟", mins);
    }
}

void printer_page_tick(void)
{
    if (!PR.lbl_state) return;

    uint32_t now = lv_tick_get();
    if (last_tick && now - last_tick < 500) return;
    last_tick = now;

    bool reach = printer_client_reachable();
    bool configured = printer_client_configured();
    printer_state_t st;
    bool have = printer_client_snapshot(&st);
    bool online = have && st.online;
    const char *online_text = "连接中";
    if (reach) online_text = configured ? (online ? "在线" : "离线") : "未配置";
    set_label(PR.lbl_online, online_text);
    lv_color_t online_color = online ? CFG.accent2 :
                              (reach && configured ? CFG.danger : CFG.text_dim);
    set_bg_color(PR.dot, online_color);
    set_text_color(PR.lbl_online, online_color);

    const char *state_text = "—";
    if (reach && have) {
        if (!configured) state_text = "未配置";
        else if (!online) state_text = "离线";
        else if (st.print_error) state_text = "错误";
        else state_text = printer_status_text(st.state);
    } else if (reach && !configured) {
        state_text = "未配置";
    }
    set_label(PR.lbl_state, state_text);
    set_text_color(PR.lbl_state,
                   (!strcmp(state_text, "错误") || !strcmp(state_text, "离线"))
                       ? CFG.danger : CFG.text_dim);

    if (have) {
        if (st.model[0]) snprintf(PR.model, sizeof(PR.model), "%s", st.model);
        if (st.serial[0]) snprintf(PR.serial, sizeof(PR.serial), "%s", st.serial);
        if (st.ip[0]) snprintf(PR.ip, sizeof(PR.ip), "%s", st.ip);
    }
    set_label(PR.lbl_name, PR.model[0] ? PR.model : "打印机");
    set_label(PR.lbl_serial, PR.serial[0] ? PR.serial : "—");
    if (PR.lbl_ip) {
        char ipbuf[128];
        snprintf(ipbuf, sizeof(ipbuf), "LAN %s", PR.ip[0] ? PR.ip : "—");
        set_label(PR.lbl_ip, ipbuf);
    }

    const char *file = (have && st.job[0]) ? st.job : "—";
    set_label(PR.lbl_file, file);

    int progress = have ? st.progress : 0;
    if (progress < 0) progress = 0;
    if (progress > 100) progress = 100;
    if (have) {
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", progress);
        set_label(PR.lbl_pct, pct);
    } else {
        set_label(PR.lbl_pct, "—");
    }
    if (lv_bar_get_value(PR.bar) != progress) lv_bar_set_value(PR.bar, progress, LV_ANIM_OFF);

    char text[160];
    if (have) fmt_remaining(st.remaining, text, sizeof(text));
    else snprintf(text, sizeof(text), "剩余 —");
    set_label(PR.lbl_remain, text);

    if (have && st.layers > 0) {
        if (st.filament[0])
            snprintf(text, sizeof(text), "第 %d / %d 层 - %s", st.layer, st.layers, st.filament);
        else
            snprintf(text, sizeof(text), "第 %d / %d 层", st.layer, st.layers);
    } else if (have && st.filament[0]) {
        snprintf(text, sizeof(text), "%s", st.filament);
    } else {
        snprintf(text, sizeof(text), "—");
    }
    set_label(PR.lbl_layer, text);

    char val[32], tgt[32];
    if (have) {
        snprintf(val, sizeof(val), "%d°C", st.nozzle);
        snprintf(tgt, sizeof(tgt), "/ %d°C", st.nozzle_target);
    } else {
        snprintf(val, sizeof(val), "—");
        snprintf(tgt, sizeof(tgt), "/ —");
    }
    set_label(PR.lbl_nozzle_val, val);
    set_label(PR.lbl_nozzle_tgt, tgt);

    if (have) {
        snprintf(val, sizeof(val), "%d°C", st.bed);
        snprintf(tgt, sizeof(tgt), "/ %d°C", st.bed_target);
    } else {
        snprintf(val, sizeof(val), "—");
        snprintf(tgt, sizeof(tgt), "/ —");
    }
    set_label(PR.lbl_bed_val, val);
    set_label(PR.lbl_bed_tgt, tgt);

    if (have && st.ams_temp > 0) snprintf(val, sizeof(val), "%d°C", st.ams_temp);
    else snprintf(val, sizeof(val), "—");
    set_label(PR.lbl_ams_val, val);

    media_update();
    printer_sheets_tick();
}

void printer_page_destroy(void)
{
    media_shutdown();
    if (camera_rgb) {
        lv_image_cache_drop(&camera_dsc);
        free(camera_rgb);
        camera_rgb = NULL;
    }
    lv_image_cache_drop(PR_COVER_LV);
    img_camera = img_cover = NULL;
    ph_camera = ph_cover = NULL;
    memset(&PR, 0, sizeof(PR));
    last_tick = 0;
}
