/* Layer 1: wallpaper behind everything.
 *
 * The picture is decoded once into an RGB888 bitmap (tjpgd for jpeg, lodepng
 * for png - both bundled with lvgl) and then drawn scaled to cover the screen
 * (LV_IMAGE_ALIGN_COVER). A dark veil on top keeps the ui readable.
 * The path comes from the host config (config.json -> "wallpaper"). */
#include "ui/core/background.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "hal/fs.h"
#include "hal/screen.h"
#include "src/libs/lodepng/lodepng.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "ui/core/glass.h"
#include "ui/core/theme.h"
#include "ui/core/ui_params.h"

#define WALLPAPER_MAX_PIXELS (4 * 1024 * 1024)
#define WALLPAPER_MAX_WIDTH 16384 /* header.stride is 16 bit */
#define JPEG_WORK_SIZE 4096       /* recommended tjpgd work buffer */
#define WALLPAPER_PATH_MAX 256

static lv_obj_t *layer, *img;
static lv_image_dsc_t wallpaper_dsc;
static uint8_t *wallpaper_rgb;     /* jpeg: raw RGB888 pixels */
static lv_draw_buf_t *wallpaper_buf; /* png: lvgl's bundled lodepng returns a draw_buf */
static char wanted_path[WALLPAPER_PATH_MAX];
static uint32_t wallpaper_gen;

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

/* NOTE: the lodepng bundled with lvgl reads files through lv_fs (needs an
 * "A:" prefix) and returns a draw_buf in lodePNG's RGBA order; lvgl expects
 * BGRA for LV_COLOR_FORMAT_ARGB8888, so decode as RGBA then swap R/B in place.
 * Keep the draw_buf alive until the next reload. */
static bool decode_png_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long n = ftell(f);
    if (n <= 0 || n > 32 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    rewind(f);
    unsigned char *data = malloc((size_t)n);
    if (!data) {
        fclose(f);
        return false;
    }
    size_t got = fread(data, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) {
        free(data);
        return false;
    }
    unsigned ww = 0, hh = 0;
    lv_draw_buf_t *db = NULL;
    unsigned err = lodepng_decode32((unsigned char **)&db, &ww, &hh, data, got);
    free(data);
    if (err != 0 || !db) {
        printf("[bg] png decode error %u: %s\n", err, err ? lodepng_error_text(err) : "");
        return false;
    }
    if (ww == 0 || hh == 0 || ww > WALLPAPER_MAX_WIDTH ||
        (long long)ww * hh > WALLPAPER_MAX_PIXELS) {
        lv_draw_buf_destroy(db);
        return false;
    }
    /* lodePNG RGBA -> lvgl ARGB8888 (BGRA byte order) */
    for (uint32_t y = 0; y < hh; y++) {
        uint8_t *px = db->data + (size_t)y * db->header.stride;
        for (uint32_t x = 0; x < ww; x++, px += 4) {
            uint8_t r = px[0];
            px[0] = px[2];
            px[2] = r;
        }
    }
    wallpaper_buf = db;
    memset(&wallpaper_dsc, 0, sizeof(wallpaper_dsc));
    wallpaper_dsc.header = db->header;
    wallpaper_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    /* we present it as a plain image dsc (we free the draw_buf ourselves) */
    wallpaper_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    wallpaper_dsc.header.flags &= (uint32_t)~LV_IMAGE_FLAGS_ALLOCATED;
    wallpaper_dsc.data = db->data;
    wallpaper_dsc.data_size = db->data_size;
    return true;
}

static bool decode_wallpaper(const char *path)
{
    const char *dot = strrchr(path, '.');
    bool is_jpg = dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"));
    if (!is_jpg) return decode_png_file(path);

    int w = 0, h = 0;
    uint8_t *rgb = decode_jpeg_file(path, &w, &h);
    if (!rgb) return false;
    wallpaper_rgb = rgb;
    memset(&wallpaper_dsc, 0, sizeof(wallpaper_dsc));
    wallpaper_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    wallpaper_dsc.header.cf = LV_COLOR_FORMAT_RGB888;
    wallpaper_dsc.header.w = (uint32_t)w;
    wallpaper_dsc.header.h = (uint32_t)h;
    wallpaper_dsc.header.stride = (uint32_t)w * 3;
    wallpaper_dsc.data = rgb;
    wallpaper_dsc.data_size = (uint32_t)(w * 3 * h);
    return true;
}

/* ------------------------------------------------------------- loading --- */

/* Composite the two constant veils once, not on every GPU frame. Both
 * decoded formats use BGR byte order. Flatten PNG alpha over the fallback. */
static lv_color_t tint_pixel(lv_color_t c)
{
    c = lv_color_mix(lv_color_hex(UI_COLOR_SHADOW), c, CFG.wallpaper_dim);
    return lv_color_mix(CFG.glass_display, c, CFG.opa_display);
}

static void tint_wallpaper(void)
{
    uint8_t *data = wallpaper_rgb ? wallpaper_rgb : wallpaper_buf->data;
    int step = wallpaper_rgb ? 3 : 4;
    for (uint32_t y = 0; y < wallpaper_dsc.header.h; y++) {
        uint8_t *px = data + (size_t)y * wallpaper_dsc.header.stride;
        for (uint32_t x = 0; x < wallpaper_dsc.header.w; x++, px += step) {
            lv_color_t c = lv_color_make(px[2], px[1], px[0]);
            if (step == 4) {
                c = lv_color_mix(c, CFG.bg, px[3]);
                px[3] = 255;
            }
            c = tint_pixel(c);
            px[0] = c.blue;
            px[1] = c.green;
            px[2] = c.red;
        }
    }
}

static void load_wallpaper(void)
{
    wallpaper_gen++;
    if (img) {
        lv_obj_delete(img);
        img = NULL;
    }
    if (wallpaper_rgb) {
        free(wallpaper_rgb);
        wallpaper_rgb = NULL;
    }
    if (wallpaper_buf) {
        lv_draw_buf_destroy(wallpaper_buf);
        wallpaper_buf = NULL;
    }
    lv_obj_set_style_bg_opa(layer, LV_OPA_COVER, 0); /* solid fallback colour */

    const char *path = wanted_path[0] ? wanted_path : "assets/wallpaper.jpg";
    if (!fs_exists(path) || !decode_wallpaper(path)) {
        printf("[bg] wallpaper unavailable: %s\n", path);
        return;
    }

    if (CFG.blur_display == 0) {
        tint_wallpaper();
        lv_obj_set_style_bg_opa(layer, LV_OPA_TRANSP, 0);
    }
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

void background_set_path(const char *path)
{
    snprintf(wanted_path, sizeof(wanted_path), "%s", path ? path : "");
    if (layer) load_wallpaper();
}

const lv_image_dsc_t *background_wallpaper_src(void)
{
    return (wallpaper_rgb || wallpaper_buf) ? &wallpaper_dsc : NULL;
}

uint32_t background_wallpaper_generation(void) { return wallpaper_gen; }

void background_init(const char *path)
{
    snprintf(wanted_path, sizeof(wanted_path), "%s", path ? path : "");

    layer = lv_obj_create(lv_layer_bottom());
    lv_obj_remove_style_all(layer);
    lv_obj_set_size(layer, CFG.w, CFG.h);
    lv_obj_set_pos(layer, 0, 0);
    lv_obj_set_style_bg_color(layer, CFG.bg, 0);
    lv_obj_set_style_bg_opa(layer, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(layer, false);
    lv_obj_set_clickable(layer, false);

    if (CFG.blur_display == 0) {
        lv_obj_set_style_bg_color(layer, tint_pixel(CFG.bg), 0);
        load_wallpaper();
        return;
    }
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

}

lv_obj_t *background_layer_obj(void)
{
    return layer;
}

void background_set_visible(bool visible)
{
    if (layer) lv_obj_set_hidden(layer, !visible);
}
