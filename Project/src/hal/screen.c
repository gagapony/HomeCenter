#include "hal/screen.h"

#include <stdlib.h>
#include <string.h>

static uint16_t *fb;
static int fb_w, fb_h;
static const screen_output_t *out;

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    int w = lv_area_get_width(area), h = lv_area_get_height(area);
    const uint16_t *src = (const uint16_t *)px_map;
    for (int y = 0; y < h; y++)
        memcpy(fb + (size_t)(area->y1 + y) * fb_w + area->x1, src + (size_t)y * w, (size_t)w * 2);

    if (out && out->damage) out->damage(area);
    lv_display_flush_ready(disp);
}

void screen_init(int w, int h)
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
}

void screen_set_output(const screen_output_t *o) { out = o; }

void screen_invalidate_all(void) { lv_obj_invalidate(lv_screen_active()); }

uint16_t *screen_fb(void) { return fb; }
int screen_w(void) { return fb_w; }
int screen_h(void) { return fb_h; }
