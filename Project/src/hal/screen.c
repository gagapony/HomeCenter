#include "hal/screen.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef HOMECTL_GPU
#define HOMECTL_GPU 0
#endif

static uint16_t *fb;
static int fb_w, fb_h;
static const screen_output_t *out;
static uint32_t frame_count;

static void frame_count_cb(lv_event_t *e)
{
    (void)e;
    frame_count++;
}

#if HOMECTL_GPU
static bool gpu_active;
static int gpu_content_rot;
static uint32_t stats_frames;
static uint32_t stats_last_ms;
static uint32_t stats_last_frame_ms;
static bool stats_trace;
#define GPU_DRM_DEVICE "/dev/dri/card0"

static void stats_render_cb(lv_event_t *e)
{
    (void)e;
    stats_frames++;
    if (stats_trace) {
        uint32_t now = lv_tick_get();
        fprintf(stderr, "[screen] frame dt=%u ms\n", now - stats_last_frame_ms);
        stats_last_frame_ms = now;
    }
}

static void stats_timer_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    uint32_t dt = now - stats_last_ms;
    if (dt == 0) return;
    fprintf(stderr, "[screen] GPU frames/s: %.1f\n", (double)stats_frames * 1000.0 / (double)dt);
    stats_frames = 0;
    stats_last_ms = now;
}
#endif

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    int w = lv_area_get_width(area), h = lv_area_get_height(area);
    const uint16_t *src = (const uint16_t *)px_map;
    for (int y = 0; y < h; y++)
        memcpy(fb + (size_t)(area->y1 + y) * fb_w + area->x1, src + (size_t)y * w, (size_t)w * 2);

    if (out && out->damage) out->damage(area);
    lv_display_flush_ready(disp);
}

static void screen_init_software(int w, int h)
{
    fb_w = w;
    fb_h = h;
    fb = calloc((size_t)w * h, sizeof(uint16_t));
    if (!fb) abort();

    /* One partial buffer of ~1/8 screen keeps memory small. */
    int lines = h / 8;
    if (lines < 32) lines = 32;
    if (lines > h) lines = h;
    size_t buf_bytes = (size_t)w * lines * 2;
    void *buf1 = malloc(buf_bytes);
    void *buf2 = malloc(buf_bytes);
    if (!buf1 || !buf2) abort();

    lv_display_t *disp = lv_display_create(w, h);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, buf1, buf2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_add_event_cb(disp, frame_count_cb, LV_EVENT_RENDER_READY, NULL);
}

#if HOMECTL_GPU
static bool drm_device_available(const char *path)
{
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    close(fd);
    return true;
}

static bool screen_init_gpu(const screen_opts_t *opts)
{
    lv_display_t *disp = lv_linux_drm_create();
    if (!disp) {
        fprintf(stderr, "[screen] lv_linux_drm_create failed\n");
        return false;
    }
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_ARGB8888);

    lv_result_t r = lv_linux_drm_set_file(disp, GPU_DRM_DEVICE, -1);
    if (r != LV_RESULT_OK) {
        fprintf(stderr, "[screen] lv_linux_drm_set_file(%s) failed\n", GPU_DRM_DEVICE);
        return false;
    }

    /* The DRM mode is the panel's native orientation.  Our UI is logical
     * landscape, so the GPU has to rotate the scene into that mode.  This is
     * the same clockwise content rotation that the software fb driver uses. */
    int pw = lv_display_get_horizontal_resolution(disp);
    int ph = lv_display_get_vertical_resolution(disp);
    int rot = opts->rotate;
    if (rot < 0) {
        if (opts->w == pw && opts->h == ph) rot = 0;
        else if (opts->w == ph && opts->h == pw) rot = 90;
        else {
            fprintf(stderr, "[screen] logical %dx%d does not fit panel mode %dx%d; use --fb-rotate\n",
                    opts->w, opts->h, pw, ph);
            return false;
        }
    }

    bool mode_ok = (rot == 0 || rot == 180)
                       ? (opts->w == pw && opts->h == ph)
                       : (opts->w == ph && opts->h == pw);
    if (!mode_ok) {
        fprintf(stderr, "[screen] %d deg needs logical %s, got %dx%d for panel %dx%d\n",
                rot, (rot == 0 || rot == 180) ? "matched to panel" : "swapped", opts->w, opts->h, pw, ph);
        return false;
    }

    lv_display_rotation_t lv_rot;
    switch (rot) {
    case 0: lv_rot = LV_DISPLAY_ROTATION_0; break;
    /* LVGL names the display rotation in the opposite direction to the
     * clockwise content rotation used by --fb-rotate. */
    case 90: lv_rot = LV_DISPLAY_ROTATION_270; break;
    case 180: lv_rot = LV_DISPLAY_ROTATION_180; break;
    case 270: lv_rot = LV_DISPLAY_ROTATION_90; break;
    default:
        fprintf(stderr, "[screen] unsupported rotation %d\n", rot);
        return false;
    }
    lv_display_set_rotation(disp, lv_rot);
#if LV_USE_DRAW_NANOVG
    lv_display_set_matrix_rotation(disp, true);
#else
    /* The EGL present shader applies the panel rotation for the texture-cache
     * draw unit; rotating via an LVGL matrix layer is unsupported there. */
    lv_display_set_matrix_rotation(disp, false);
#endif

    if (lv_display_get_horizontal_resolution(disp) != opts->w ||
        lv_display_get_vertical_resolution(disp) != opts->h) {
        fprintf(stderr, "[screen] rotated display is %dx%d, expected %dx%d\n",
                lv_display_get_horizontal_resolution(disp), lv_display_get_vertical_resolution(disp),
                opts->w, opts->h);
        return false;
    }

    lv_display_add_event_cb(disp, frame_count_cb, LV_EVENT_RENDER_READY, NULL);

    gpu_active = true;
    gpu_content_rot = rot;
    printf("[screen] Mali GPU + NanoVG + DRM %s, panel %dx%d, logical %dx%d, rotate %d deg\n",
           GPU_DRM_DEVICE, pw, ph, opts->w, opts->h, rot);
    fflush(stdout);
    lv_timer_t *rt = lv_display_get_refr_timer(disp);
    if (rt) lv_timer_set_period(rt, 8);
    if (getenv("HOMECTL_GPU_STATS")) {
        stats_last_ms = lv_tick_get();
        stats_last_frame_ms = stats_last_ms;
        stats_trace = getenv("HOMECTL_GPU_TRACE") != NULL;
        lv_display_add_event_cb(disp, stats_render_cb, LV_EVENT_RENDER_READY, NULL);
        lv_timer_create(stats_timer_cb, 1000, NULL);
    }
    return true;
}
#endif

bool screen_init(const screen_opts_t *opts)
{
    if (!opts) return false;
    fb_w = opts->w;
    fb_h = opts->h;

#if HOMECTL_GPU
    if (opts->gpu) {
        if (!drm_device_available(GPU_DRM_DEVICE)) {
            fprintf(stderr, "[screen] %s is unavailable, falling back to software framebuffer\n",
                    GPU_DRM_DEVICE);
        } else {
            /* Once the DRM/EGL path has been entered there is a GPU renderer
             * installed, so a failure here is fatal instead of silently mixing
             * it with the software path. */
            return screen_init_gpu(opts);
        }
    }
#endif

    screen_init_software(opts->w, opts->h);
    return true;
}

void screen_set_output(const screen_output_t *o) { out = o; }

void screen_invalidate_all(void) { lv_obj_invalidate(lv_screen_active()); }

uint16_t *screen_fb(void) { return fb; }
int screen_w(void) { return fb_w; }
int screen_h(void) { return fb_h; }

uint32_t screen_frame_count(void) { return frame_count; }

bool screen_uses_gpu(void)
{
#if HOMECTL_GPU
    return gpu_active;
#else
    return false;
#endif
}

int screen_gpu_rotation(void)
{
#if HOMECTL_GPU
    return gpu_active ? gpu_content_rot : 0;
#else
    return 0;
#endif
}
