/* Cache coverage, not pixels from the screen. NanoVG still supplies the live
 * transform, scissor, color and opacity. Never retain LVGL tasks or strings. */
#include "hal/screen.h"
#include "src/draw/nanovg/lv_draw_nanovg_private.h"
#include "src/draw/lv_draw_label_private.h"
#include "src/font/lv_font_private.h"
#include "src/misc/lv_text_private.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define SLOTS 256
#define MAX_PIXELS 65536
#define MAX_TEXT 160
typedef struct {
    int w, h, radius, border;
    const lv_font_t *font;
    int spacing, line, align, dir, flags, bidi, tw, th;
    char text[MAX_TEXT];
} key_t_mask;
typedef struct {
    key_t_mask key;
    int handle;
    uint32_t used;
} mask_t;
static mask_t masks[SLOTS]; /* at most 16 MiB of A8 texels */
static unsigned hits, builds, shapes;
static NVGcontext *context;
static int mode = -1;

void gpu_masks_report(void)
{
    fprintf(stderr, "[masks] text=%u shape=%u built=%u\n", hits, shapes, builds);
    hits = shapes = builds = 0;
}

static mask_t *lookup(lv_draw_task_t *t, const key_t_mask *key)
{
    if (mode < 0) {
        const char *v = getenv("HOMECTL_MASKS");
        mode = v ? atoi(v) : 2;
    }
    if (!mode || (!key->font && mode < 2) || key->w <= 0 || key->h <= 0 ||
        key->w > 2048 || key->h > 512 || key->w * key->h > MAX_PIXELS) return NULL;
    NVGcontext *vg = ((lv_draw_nanovg_unit_t *)t->draw_unit)->vg;
    if (context != vg) {
        memset(masks, 0, sizeof(masks));
        context = vg;
    }
    uint32_t now = screen_frame_count(), oldest = 1;
    mask_t *slot = NULL;
    for (int i = 0; i < SLOTS; i++) {
        mask_t *m = &masks[i];
        if (!m->key.w) { slot = m; break; }
        if (m->key.w == key->w && m->key.h == key->h && !memcmp(&m->key, key, sizeof(*key))) {
            m->used = now;
            return m;
        }
        /* Commands in the current batch may still reference the texture. */
        if (now - m->used > oldest) { oldest = now - m->used; slot = m; }
    }
    if (!slot) return NULL;
    if (slot->handle > 0) nvgDeleteImage(vg, slot->handle);
    *slot = (mask_t){.key = *key, .used = now};
    return NULL; /* first sighting uses native paths; don't cache one-offs */
}

static void paint(mask_t *m, const lv_area_t *a, lv_color_t c, lv_opa_t opa)
{
    NVGpaint p = nvgImagePattern(context, a->x1, a->y1, m->key.w, m->key.h, 0, m->handle, 1);
    p.innerColor = p.outerColor = nvgRGBA(c.red, c.green, c.blue, opa);
    /* Edge coverage is already in A8; no second fringe mesh. Each NanoVG
     * task resets its own paint and clip state. */
    nvgShapeAntiAlias(context, 0);
    nvgBeginPath(context);
    nvgRect(context, a->x1, a->y1, m->key.w, m->key.h);
    nvgFillPaint(context, p);
    nvgFill(context);
    nvgShapeAntiAlias(context, 1);
}

/* Only the render owner touches the font engine. The iterator releases glyph
 * data after the callback. Accumulate overlapping glyph coverage source-over. */
static uint8_t alpha[MAX_PIXELS];
static bool valid;
static lv_area_t bounds;
static void glyph(lv_draw_task_t *t, lv_draw_glyph_dsc_t *g, lv_draw_fill_dsc_t *fill,
                  const lv_area_t *area)
{
    (void)t; (void)area;
    if (!valid || fill || !g || !g->_draw_buf || g->rotation ||
        g->format <= LV_FONT_GLYPH_FORMAT_NONE || g->format > LV_FONT_GLYPH_FORMAT_A8) {
        valid = false;
        return;
    }
    const lv_draw_buf_t *buf = lv_font_get_glyph_bitmap_internal(g->g, g->_draw_buf);
    if (!buf || buf->header.cf != LV_COLOR_FORMAT_A8) { valid = false; return; }
    int x = g->letter_coords->x1 - bounds.x1, y = g->letter_coords->y1 - bounds.y1;
    int width = lv_area_get_width(&bounds);
    if (x < 0 || y < 0 || x + buf->header.w > width ||
        y + buf->header.h > lv_area_get_height(&bounds)) { valid = false; return; }
    for (unsigned row = 0; row < buf->header.h; row++) {
        const uint8_t *src = buf->data + row * buf->header.stride;
        uint8_t *dst = alpha + (y + row) * width + x;
        for (unsigned col = 0; col < buf->header.w; col++)
            dst[col] += ((255 - dst[col]) * src[col] + 127) / 255;
    }
}

static void upload(mask_t *m)
{
    m->handle = nvgCreateImage(context, m->key.w, m->key.h, 0, NVG_TEXTURE_ALPHA, alpha);
    if (m->handle <= 0) m->handle = -1;
    else builds++;
}

void __real_lv_draw_nanovg_label(lv_draw_task_t *, const lv_draw_label_dsc_t *, const lv_area_t *);
void __wrap_lv_draw_nanovg_label(lv_draw_task_t *t, const lv_draw_label_dsc_t *d, const lv_area_t *a)
{
    if (!d->font || !d->text || d->rotation || d->ofs_x || d->ofs_y || d->decor ||
        d->outline_stroke_width || d->sel_start != LV_DRAW_LABEL_NO_TXT_SEL || d->hint ||
        (d->flag & LV_TEXT_FLAG_RECOLOR) || d->text_length != LV_TEXT_LEN_MAX) goto native;
    size_t len = strnlen(d->text, MAX_TEXT);
    if (len < 2 || len >= MAX_TEXT) goto native;
    key_t_mask k = {.w=lv_area_get_width(a), .h=lv_area_get_height(a), .font=d->font,
        .spacing=d->letter_space, .line=d->line_space, .align=d->align, .dir=d->bidi_dir,
        .flags=d->flag, .bidi=d->has_bided, .tw=d->text_size.x, .th=d->text_size.y};
    memcpy(k.text, d->text, len);
    mask_t *m = lookup(t, &k);
    if (!m || m->handle < 0) goto native;
    if (!m->handle) {
        lv_draw_task_t copy = *t;
        copy.clip_area = bounds = *a;
        memset(alpha, 0, k.w * k.h);
        valid = true;
        lv_draw_label_iterate_characters(&copy, d, a, glyph);
        if (!valid) { m->handle = -1; goto native; }
        upload(m);
        if (m->handle < 0) goto native;
    }
    hits++;
    paint(m, a, d->color, d->opa);
    return;
native:
    __real_lv_draw_nanovg_label(t, d, a);
}

static bool shape(lv_draw_task_t *t, const lv_area_t *a, int r, int border,
                  lv_color_t color, lv_opa_t opa)
{
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    if (r <= 0 || border < 0 || w < 4 || h < 4) return false;
    r = LV_MIN(r, LV_MIN(w,h) / 2);
    if (border > r) return false;
    key_t_mask k = {.w=w, .h=h, .radius=r, .border=border};
    mask_t *m = lookup(t, &k);
    if (!m || m->handle < 0) return false;
    if (!m->handle) {
        memset(alpha, 255, w*h);
        if (border) for (int y=border; y<h-border; y++)
            memset(alpha + y*w + border, 0, w-2*border);
        for (int y=0; y<r; y++) for (int x=0; x<r; x++) {
            float dx = r-x-0.5f, dy = r-y-0.5f;
            float edge = r + 0.5f - sqrtf(dx*dx + dy*dy);
            float cov = fminf(1, fmaxf(0, edge));
            if (border) cov -= fminf(1, fmaxf(0, edge-border));
            alpha[y*w+x] = alpha[y*w+w-1-x] = alpha[(h-1-y)*w+x] =
                alpha[(h-y)*w-1-x] = (uint8_t)(255*cov+0.5f);
        }
        upload(m);
        if (m->handle < 0) return false;
    }
    shapes++;
    paint(m, a, color, opa);
    return true;
}

void __real_lv_draw_nanovg_border(lv_draw_task_t *, const lv_draw_border_dsc_t *, const lv_area_t *);
void __wrap_lv_draw_nanovg_border(lv_draw_task_t *t, const lv_draw_border_dsc_t *d, const lv_area_t *a)
{
    if (d->side == LV_BORDER_SIDE_FULL && d->width > 0 &&
        shape(t, a, d->radius, d->width, d->color, d->opa)) return;
    __real_lv_draw_nanovg_border(t, d, a);
}

void __real_lv_draw_nanovg_fill(lv_draw_task_t *, const lv_draw_fill_dsc_t *, const lv_area_t *);
void __wrap_lv_draw_nanovg_fill(lv_draw_task_t *t, const lv_draw_fill_dsc_t *d, const lv_area_t *a)
{
    if (d->grad.dir == LV_GRAD_DIR_NONE && shape(t, a, d->radius, 0, d->color, d->opa)) return;
    __real_lv_draw_nanovg_fill(t, d, a);
}
