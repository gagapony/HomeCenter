/* Page deck.
 *
 * At rest the focused page fills the whole screen and the bottom strip is
 * hidden. Card motion always renders the live page widgets (plates resize,
 * content scales), so the status bar clock and every page stay real time.
 * The bottom band scrubs through all pages. */
#include "ui/core/deck.h"

#include "hal/fs.h"
#include "hal/screen.h"
#include "ui/core/glass.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"

#include <math.h>
#include <stdbool.h>

#define MAX_PAGES 12

static lv_obj_t *cards[MAX_PAGES];
/* One glass plate per page lives in the screen layer (not transformed), so the
 * transparent tint works in the deck view too. The card above it holds
 * the scaled content with a transparent background. */
static lv_obj_t *plates[MAX_PAGES];
static bool baked_glass;
static int applied_scale[MAX_PAGES]; /* zero for new or hidden cards */
static int applied_radius[MAX_PAGES];
static int count;
static lv_indev_t *indev;

static lv_obj_t *strip, *thumb;

static float pos;       /* fractional page index */
static int32_t anim_val;
static float snap_from, snap_to, snap_zoom;
static float zoom;      /* 0 = focused page fullscreen, 1 = deck view */
static int32_t zoom_val;

static bool press_active, dragging, blocked, scrub;
static lv_point_t start;
static float base;
static bool bench_active, bench_reverse;
static uint32_t bench_last_ms;


static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static bool deck_is_flat(void)
{
#if HOMECTL_GPU
    return !screen_uses_gpu();
#else
    return false;
#endif
}

static void layout(void)
{
    if (count <= 0) return;
    int cx = CFG.w / 2;
    bool flat = deck_is_flat();
    float z = flat ? 0.0f : zoom;
    /* All renderers move two live pages as a pair with one uniform scale.
     * The pitch places the next card at the viewport edge at integer positions. */
    int pair_scale = (int)lroundf(256 + z * (CFG.deck_scale - 256));
    int pair_width = (CFG.w * pair_scale + 128) / 256;
    float pitch = (float)((CFG.w + pair_width + 1) / 2);
    int h = CFG.h - CFG.bar_h;
    for (int i = 0; i < count; i++) {
        float d = (float)i - pos;
        int scale = pair_scale;
        int x = (int)lroundf(d * pitch);
        int cw = (CFG.w * scale + 128) / 256;
        int ch = (h * scale + 128) / 256;
        int px = cx + x - cw / 2;
        bool hidden = px >= CFG.w || px + cw <= 0 || fabsf(d) >= 1.0f;
        lv_obj_set_hidden(plates[i], hidden);
        lv_obj_set_hidden(cards[i], hidden);
        if (hidden) {
            applied_scale[i] = 0;
            continue;
        }

        lv_obj_set_pos(cards[i], x, CFG.bar_h);
        int radius = (int)(CFG.radius * z);
        if (applied_scale[i] != scale || applied_radius[i] != radius) {
            if (!flat) lv_obj_set_style_transform_scale(cards[i], scale, 0);
            lv_obj_set_size(plates[i], cw, ch);
            lv_obj_set_style_radius(plates[i], radius, 0);
            applied_scale[i] = scale;
            applied_radius[i] = radius;
        }
        lv_obj_set_pos(plates[i], px, CFG.bar_h + h / 2 - ch / 2);
        if (!baked_glass) ui_glass_shadow(plates[i], (int)(CFG.card_shadow_w * z));
    }

    /* strip: only while the deck is out */
    if (strip) {
        lv_obj_set_hidden(strip, zoom < 0.02f);
        lv_obj_set_style_bg_opa(strip, (lv_opa_t)(CFG.btn_opa_subtle * zoom), 0);
        if (thumb) {
            lv_obj_set_style_bg_opa(thumb, (lv_opa_t)(CFG.btn_opa_filled * zoom), 0);
            int tw = lv_obj_get_style_width(thumb, 0);
            float t = count > 1 ? pos / (float)(count - 1) : 0.0f;
            lv_obj_set_pos(thumb, (int)lroundf(t * (float)(CFG.strip_w - tw)), 0);
        }
    }
}

static void pos_cb(void *var, int32_t v)
{
    int32_t *p = var;
    *p = v;
    float t = (float)v / 1000.0f;
    pos = snap_from + (snap_to - snap_from) * t;
    zoom = snap_zoom * (1.0f - t);
    layout();
}

static void zoom_cb(void *var, int32_t v)
{
    int32_t *p = var;
    *p = v;
    zoom = (float)v / 1000.0f;
    layout();
}

static void zoom_anim_to(float target, int ms)
{
    int32_t from = (int32_t)lroundf(zoom * 1000.0f);
    int32_t to = (int32_t)lroundf(target * 1000.0f);
    lv_anim_delete(&zoom_val, zoom_cb);
    if (from == to) {
        zoom = target;
        layout();
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &zoom_val);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, (uint32_t)ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, zoom_cb);
    lv_anim_start(&a);
}

static void go_pos(float target)
{
    if (count < 1) return;
    target = clampf(target, 0.0f, (float)(count - 1));
    int32_t from = (int32_t)lroundf(pos * 1000.0f);
    int32_t to = (int32_t)lroundf(target * 1000.0f);
    lv_anim_delete(&anim_val, pos_cb);
    if (from == to) {
        pos = target;
        layout();
        zoom_anim_to(0.0f, CFG.zoom_out_ms);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    /* One eased timeline, one layout per animation sample. */
    lv_anim_delete(&zoom_val, zoom_cb);
    snap_from = pos;
    snap_to = target;
    snap_zoom = zoom;
    lv_anim_set_var(&a, &anim_val);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, CFG.anim_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, pos_cb);
    lv_anim_start(&a);
}

void ui_deck_go(int idx) { go_pos((float)idx); }
int ui_deck_focus(void) { return (int)lroundf(pos); }
float ui_deck_zoom(void) { return zoom; }
int ui_deck_count(void) { return count; }

void ui_deck_benchmark_set(bool active)
{
    if (active) {
        if (count <= 0) return;
        bench_active = true;
        bench_reverse = false;
        bench_last_ms = lv_tick_get();
        press_active = dragging = blocked = scrub = false;
        lv_anim_delete(&anim_val, pos_cb);
        lv_anim_delete(&zoom_val, zoom_cb);
        pos = 0.0f;
        zoom = 1.0f;
        anim_val = 0;
        zoom_val = 1000;
        layout();
        return;
    }
    if (!bench_active) return;
    bench_active = false;
    press_active = dragging = blocked = scrub = false;
    go_pos(roundf(pos));
}

bool ui_deck_benchmark_active(void) { return bench_active; }

void ui_deck_refresh(void) { layout(); }

void ui_deck_set_indev(lv_indev_t *i) { indev = i; }

void ui_deck_tick(void)
{
    if (bench_active) {
        uint32_t now = lv_tick_get();
        uint32_t dt = now - bench_last_ms;
        bench_last_ms = now;
        if (dt > 100) dt = 100;
        if (count > 1) {
            float step = (float)dt / 1000.0f * UI_BENCH_PAGES_PER_SEC;
            if (bench_reverse) {
                pos -= step;
                if (pos <= 0.0f) {
                    pos = 0.0f;
                    bench_reverse = false;
                }
            } else {
                pos += step;
                if (pos >= (float)(count - 1)) {
                    pos = (float)(count - 1);
                    bench_reverse = true;
                }
            }
        }
        zoom = 1.0f;
        zoom_val = 1000;
        anim_val = (int32_t)lroundf(pos * 1000.0f);
        layout();
        return;
    }
    if (ui_sheet_visible()) {
        if (press_active) {
            press_active = false;
            if (dragging) go_pos(roundf(pos));
            dragging = false;
            blocked = false;
            scrub = false;
        }
        return;
    }
    if (!indev || count < 2) return;

    lv_indev_state_t st = lv_indev_get_state(indev);
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (st == LV_INDEV_STATE_PRESSED) {
        if (!press_active) {
            press_active = true;
            start = p;
            base = pos;
            /* a widget that owns the gesture (button, slider, switch) blocks
             * both page dragging and the bottom scrub band */
            bool claimed = ui_input_claimed();
            scrub = !claimed && p.y >= CFG.h - CFG.strip_touch_h;
            blocked = claimed;
            dragging = scrub;
            if (dragging) {
                lv_anim_delete(&anim_val, pos_cb);
                zoom_anim_to(1.0f, CFG.zoom_ms);
            }
        }
        if (!blocked) {
            float dx = (float)(p.x - start.x), dy = (float)(p.y - start.y);
            if (!dragging && fabsf(dx) > (float)CFG.swipe_px * 0.5f && fabsf(dx) > fabsf(dy)) {
                /* A previous snap may have advanced since pointer-down. */
                base = pos;
                dragging = true;
                lv_anim_delete(&anim_val, pos_cb);
                zoom_anim_to(1.0f, CFG.zoom_ms);
            }
            if (dragging) {
                float np = scrub ? base + dx / (float)CFG.w * (float)(count - 1)
                                 : base - dx / (float)CFG.drag_px;
                if (!scrub) np = clampf(np, roundf(base) - 1, roundf(base) + 1);
                np = clampf(np, 0.0f, (float)(count - 1));
                if (np != pos) {
                    pos = np;
                    anim_val = (int32_t)lroundf(pos * 1000.0f);
                    layout();
                }
            }
        }
    } else if (press_active) {
        press_active = false;
        if (dragging) {
            float dx = (float)(p.x - start.x), dy = (float)(p.y - start.y);
            float target;
            if (scrub) target = roundf(pos);
            else if (fabsf(dx) > (float)CFG.swipe_px && fabsf(dx) > fabsf(dy))
                target = roundf(base) + (dx < 0 ? 1.0f : -1.0f);
            else target = roundf(base);
            go_pos(target);
        }
        dragging = false;
        blocked = false;
        scrub = false;
    }
}

static void deck_teardown(void)
{
    for (int i = 0; i < MAX_PAGES; i++) {
        if (cards[i]) {
            lv_obj_delete(cards[i]);
            cards[i] = NULL;
        }
        if (plates[i]) {
            lv_obj_delete(plates[i]);
            plates[i] = NULL;
        }
    }
    /* the strip is created on lv_layer_top in the same call; deleting it also
     * removes the thumb child */
    if (strip) {
        lv_obj_delete(strip);
        strip = NULL;
        thumb = NULL;
    }
    count = 0;
    lv_anim_delete(&anim_val, pos_cb);
    lv_anim_delete(&zoom_val, zoom_cb);
    pos = 0;
    zoom = 0;
    anim_val = 0;
    zoom_val = 0;
    press_active = dragging = blocked = scrub = false;
    bench_active = bench_reverse = false;
    bench_last_ms = 0;
}

void ui_deck_init(const ui_page_t *const *pages, int n_pages)
{
    deck_teardown();
    count = n_pages < MAX_PAGES ? n_pages : MAX_PAGES;
    if (count <= 0) return; /* transient call while pages are being reloaded */
    bool flat = deck_is_flat();
    /* background.c composites the tint once, independent of card scale. */
    baked_glass = CFG.blur_display == 0;
    for (int i = 0; i < count; i++) {
        const ui_page_t *p = pages[i];

        lv_obj_t *plate = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(plate);
        ui_glass_surface(plate, UI_GLASS_DISPLAY, 0);
        if (baked_glass) lv_obj_set_style_bg_opa(plate, LV_OPA_TRANSP, 0);
        ui_glass_shadow(plate, 0);
        if (flat) {
            lv_obj_set_size(plate, CFG.w, CFG.h - CFG.bar_h);
            lv_obj_set_pos(plate, 0, CFG.bar_h);
        }
        lv_obj_set_scrollable(plate, false);
        lv_obj_set_clickable(plate, false);
        lv_obj_set_overflow_visible(plate, false);
        plates[i] = plate;
        applied_scale[i] = 0;

        /* one page = one card filling the area below the status bar, scaled
         * down only while dragging (transparent: the plate is the glass) */
        lv_obj_t *c = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, CFG.w, CFG.h - CFG.bar_h);
        lv_obj_set_style_pad_all(c, CFG.pad, 0);
        lv_obj_set_style_pad_row(c, CFG.gap, 0);
        lv_obj_set_style_transform_pivot_x(c, CFG.w / 2, 0);
        lv_obj_set_style_transform_pivot_y(c, (CFG.h - CFG.bar_h) / 2, 0);
        if (flat) lv_obj_set_pos(c, 0, CFG.bar_h);
        lv_obj_set_scrollable(c, false);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);

        lv_obj_t *head = lv_obj_create(c);
        lv_obj_remove_style_all(head);
        lv_obj_set_width(head, lv_pct(100));
        lv_obj_set_height(head, LV_SIZE_CONTENT);
        lv_obj_set_scrollable(head, false);
        lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(head, CFG.gap, 0);
        lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_t *mark = lv_obj_create(head);
        lv_obj_remove_style_all(mark);
        lv_obj_set_size(mark, CFG.gap_sm, lv_font_get_line_height(CFG.font_title) * 2 / 3);
        lv_obj_set_style_bg_color(mark, CFG.accent, 0);
        lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(mark, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_clickable(mark, false);
        lv_obj_set_scrollable(mark, false);
        lv_obj_t *title = ui_label(head, p->title ? p->title : "", CFG.font_title, CFG.text);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_flex_grow(title, 1);
        lv_obj_t *sub = ui_label(head, p->subtitle ? p->subtitle : "", CFG.font_small,
                                 CFG.text_dim);
        lv_obj_set_style_max_width(sub, lv_pct(45), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_RIGHT, 0);

        lv_obj_t *body = lv_obj_create(c);
        lv_obj_remove_style_all(body);
        lv_obj_set_width(body, lv_pct(100));
        lv_obj_set_flex_grow(body, 1);
        lv_obj_set_style_pad_row(body, CFG.gap, 0);
        lv_obj_set_scrollable(body, false);
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

        if (p->build) {
            p->build(body, p->ctx);
        } else if (p->image && *p->image && fs_exists(p->image)) {
            char lvpath[520];
            fs_lv_path(p->image, lvpath, sizeof(lvpath));
            lv_obj_t *pic = lv_image_create(body);
            lv_obj_set_size(pic, lv_pct(100), lv_pct(100));
            lv_image_set_src(pic, lvpath);
            lv_image_set_inner_align(pic, LV_IMAGE_ALIGN_CONTAIN);
        } else {
            ui_label(body, "缺少卡片图片:", CFG.font_small, CFG.text_dim);
            ui_label(body, p->image ? p->image : "(none)", CFG.font_small, CFG.text_dim);
        }
        cards[i] = c;
    }

    /* page strip: hidden until a drag starts */
    strip = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(strip);
    lv_obj_set_size(strip, CFG.strip_w, CFG.strip_h);
    lv_obj_set_pos(strip, CFG.strip_x, CFG.strip_y);
    lv_obj_set_style_bg_color(strip, CFG.text, 0);
    lv_obj_set_style_bg_opa(strip, CFG.btn_opa_subtle, 0);
    lv_obj_set_style_radius(strip, CFG.strip_h / 2, 0);
    lv_obj_set_scrollable(strip, false);
    lv_obj_set_clickable(strip, false);

    thumb = lv_obj_create(strip);
    lv_obj_remove_style_all(thumb);
    int tw = CFG.strip_w / (count * UI_STRIP_THUMB_DIV);
    if (tw < UI_STRIP_THUMB_MIN) tw = UI_STRIP_THUMB_MIN;
    if (tw > CFG.strip_w) tw = CFG.strip_w;
    lv_obj_set_size(thumb, tw, CFG.strip_h);
    lv_obj_set_style_bg_color(thumb, CFG.accent, 0);
    lv_obj_set_style_bg_opa(thumb, CFG.btn_opa_filled, 0);
    lv_obj_set_style_radius(thumb, CFG.strip_h, 0);
    lv_obj_set_scrollable(thumb, false);
    lv_obj_set_clickable(thumb, false);

    pos = 0;
    zoom = 0;
    anim_val = 0;
    zoom_val = 0;
    layout();
}
