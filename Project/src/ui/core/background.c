/* Layer 1: wallpaper behind everything.
 *
 * The picture is decoded once into an RGB888 bitmap (tjpgd for jpeg, lodepng
 * for png - both bundled with lvgl) and then drawn scaled to cover the screen
 * (LV_IMAGE_ALIGN_COVER). A dark veil on top keeps the UI readable.
 *
 * Files: newest assets/wallpaper-N.(jpg|png) written by the admin api, else
 * the shipped assets/wallpaper.jpg / .png, else the solid fallback colour. */
#include "ui/core/background.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "hal/fs.h"
#include "src/libs/lodepng/lodepng.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "ui/core/glass.h"
#include "ui/core/theme.h"
#include "ui/core/ui_params.h"

#define WALLPAPER_MAX_PIXELS (4 * 1024 * 1024)
#define WALLPAPER_MAX_WIDTH 16384 /* header.stride is 16 bit */
#define JPEG_WORK_SIZE 4096       /* recommended tjpgd work buffer */

static lv_obj_t *layer, *img;
static lv_image_dsc_t wallpaper_dsc;
static uint8_t *wallpaper_rgb;
static volatile bool reload_wanted;

/* ------------------------------------------------------------- decoders --- */

typedef struct {
    FILE *f;
    uint8_t *rgb;
    int stride;
} jpg_ctx_t;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t len)
{
    jpg_ctx_t *c = jd->device;
    if (buf) return fread(buf, 1, len, c->f);
    return fseek(c->f, (long)len, SEEK_CUR) == 0 ? len : 0;
}

static int jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
    jpg_ctx_t *c = jd->device;
    int w = r->right - r->left + 1, h = r->bottom - r->top + 1;
    const uint8_t *src = bitmap;
    for (int y = 0; y < h; y++)
        memcpy(c->rgb + (size_t)(r->top + y) * c->stride + (size_t)r->left * 3,
               src + (size_t)y * w * 3, (size_t)w * 3);
    return 1;
}

static uint8_t *decode_jpeg_file(const char *path, int *w, int *h)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    jpg_ctx_t c = {.f = f};
    uint8_t *work = malloc(JPEG_WORK_SIZE);
    JDEC *jd = calloc(1, sizeof(JDEC));
    uint8_t *rgb = NULL;
    if (work && jd && jd_prepare(jd, jpg_in, work, JPEG_WORK_SIZE, &c) == JDR_OK &&
        jd->width > 0 && jd->width <= WALLPAPER_MAX_WIDTH && jd->height > 0 &&
        (long long)jd->width * jd->height <= WALLPAPER_MAX_PIXELS) {
        c.stride = jd->width * 3;
        rgb = malloc((size_t)c.stride * jd->height);
        c.rgb = rgb;
        if (rgb && jd_decomp(jd, jpg_out, 0) != JDR_OK) {
            free(rgb);
            rgb = NULL;
        } else if (rgb) {
            *w = jd->width;
            *h = jd->height;
        }
    }
    free(work);
    free(jd);
    fclose(f);
    return rgb;
}

static uint8_t *decode_png_file(const char *path, int *w, int *h)
{
    unsigned ww = 0, hh = 0;
    uint8_t *rgb = NULL;
    if (lodepng_decode_file(&rgb, &ww, &hh, path, LCT_RGB, 8) != 0) return NULL;
    if (ww == 0 || hh == 0 || ww > WALLPAPER_MAX_WIDTH ||
        (long long)ww * hh > WALLPAPER_MAX_PIXELS) {
        free(rgb);
        return NULL;
    }
    *w = (int)ww;
    *h = (int)hh;
    return rgb;
}

static bool decode_wallpaper(const char *path)
{
    int w = 0, h = 0;
    const char *dot = strrchr(path, '.');
    bool is_jpg = dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"));
    uint8_t *rgb = is_jpg ? decode_jpeg_file(path, &w, &h) : decode_png_file(path, &w, &h);
    if (!rgb) return false;
    if (wallpaper_rgb) free(wallpaper_rgb);
    wallpaper_rgb = rgb;
    memset(&wallpaper_dsc, 0, sizeof(wallpaper_dsc));
    wallpaper_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    wallpaper_dsc.header.cf = LV_COLOR_FORMAT_RGB888;
    wallpaper_dsc.header.w = (uint32_t)w;
    wallpaper_dsc.header.h = (uint32_t)h;
    wallpaper_dsc.header.stride = (uint32_t)w * 3;
    wallpaper_dsc.data = rgb;
    wallpaper_dsc.data_size = (uint32_t)(w * h * 3);
    return true;
}

/* ------------------------------------------------------------- loading --- */

static const char *candidate(char *buf, size_t cap)
{
    if (fs_wallpaper_latest(buf, cap)) return buf;
    static const char *const fallbacks[] = {"assets/wallpaper.jpg", "assets/wallpaper.png"};
    for (unsigned i = 0; i < 2; i++) {
        if (fs_exists(fallbacks[i])) {
            snprintf(buf, cap, "%s", fallbacks[i]);
            return buf;
        }
    }
    return NULL;
}

static void load_wallpaper(void)
{
    if (img) {
        lv_obj_delete(img);
        img = NULL;
    }
    lv_obj_set_style_bg_opa(layer, LV_OPA_COVER, 0); /* solid fallback colour */

    char file[1024];
    const char *found = candidate(file, sizeof(file));
    if (!found || !decode_wallpaper(found)) return;

    img = lv_image_create(layer);
    lv_obj_remove_style_all(img);
    lv_obj_set_size(img, CFG.w, CFG.h);
    lv_obj_set_pos(img, 0, 0);
    lv_image_set_src(img, &wallpaper_dsc);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
    lv_obj_set_clickable(img, false);
    lv_obj_set_scrollable(img, false);
    lv_obj_move_to_index(img, 0); /* behind the dim veil */
}

static void reload_tick(lv_timer_t *t)
{
    (void)t;
    if (!reload_wanted) return;
    reload_wanted = false;
    load_wallpaper();
}

void background_request_reload(void) { reload_wanted = true; }

void background_init(void)
{
    layer = lv_obj_create(lv_layer_bottom());
    lv_obj_remove_style_all(layer);
    lv_obj_set_size(layer, CFG.w, CFG.h);
    lv_obj_set_pos(layer, 0, 0);
    lv_obj_set_style_bg_color(layer, CFG.bg, 0);
    lv_obj_set_style_bg_opa(layer, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(layer, false);
    lv_obj_set_clickable(layer, false);

    /* dim veil over the wallpaper so text stays readable */
    lv_obj_t *dim = lv_obj_create(layer);
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, CFG.w, CFG.h);
    lv_obj_set_pos(dim, 0, 0);
    lv_obj_set_style_bg_color(dim, lv_color_hex(UI_COLOR_SHADOW), 0);
    lv_obj_set_style_bg_opa(dim, CFG.wallpaper_dim, 0);
    lv_obj_set_scrollable(dim, false);
    lv_obj_set_clickable(dim, false);

    load_wallpaper();
    lv_timer_create(reload_tick, 400, NULL);
}
