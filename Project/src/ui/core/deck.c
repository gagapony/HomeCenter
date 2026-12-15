/* Page deck.
 *
 * At rest the focused page fills the whole screen and the bottom strip is
 * hidden. As soon as a swipe starts the page shrinks into a card, neighbours
 * slide in (scaled down, partly covered by the middle card) and the strip
 * fades in. When the snap animation finishes everything grows back to
 * fullscreen. The bottom band scrubs across all pages the same way. */
#include "ui/core/deck.h"

#include "hal/fs.h"
#include "ui/core/glass.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define MAX_PAGES 12

static lv_obj_t *cards[MAX_PAGES];
/* One glass plate per page lives in the screen layer (not transformed), so the
 * frosted backdrop blur works in the deck view too. The card above it holds
 * the scaled content with a transparent background. */
static lv_obj_t *plates[MAX_PAGES];
static int count;
static lv_indev_t *indev;

static lv_obj_t *strip, *thumb;

static float pos;       /* fractional page index */
static int32_t anim_val;
static float zoom;      /* 0 = focused page fullscreen, 1 = deck view */
static int32_t zoom_val;

static bool press_active, dragging, blocked, scrub;
static lv_point_t start;
static float base;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void layout(void)
{
    int cx = CFG.w / 2;
    float ad[MAX_PAGES];
    float deck = (float)CFG.deck_scale / 256.0f;
    float side = (float)CFG.side_scale / 256.0f;

    for (int i = 0; i < count; i++) {
        float d = (float)i - pos;
        ad[i] = fabsf(d);
        float k = ad[i] > 1.0f ? 1.0f : ad[i];

        /* the page(s) nearest the finger grow/shrink between full screen and
         * deck size; the ones further out just sit in the deck and fade */
        float z = k <= 0.5f ? zoom : 1.0f;
        float deck_ratio = deck * (1.0f - (1.0f - side) * k);
        float scale = 1.0f + z * (deck_ratio - 1.0f);
        int center_x = cx + (int)lroundf(z * d * (float)CFG.step);
        lv_obj_set_pos(cards[i], center_x - CFG.w / 2, CFG.bar_h);
        lv_obj_set_style_transform_scale(cards[i], (int32_t)lroundf(scale * 256.0f), 0);

        /* the page(s) being swiped between stay opaque, the ones more than half
         * a page away fade back and also fade with the deck, so at zoom 0 only
         * the focused page is left */
        float f = (k - 0.5f) * 2.0f;
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        float deck_opa = 255.0f - (255.0f - (float)CFG.side_opa) * f;
        /* far pages drop out fast while the deck collapses back to full screen */
        float opa = k <= 0.5f ? deck_opa : deck_opa * zoom * zoom;
        bool hidden = ad[i] > 1.75f || (zoom < 0.05f && ad[i] > 0.01f);

        /* glass plate: axis aligned and merely resized with the deck scale, so
         * lvgl can blur the real backdrop (wallpaper + lower cards) at any zoom */
        int cw = (int)lroundf((float)CFG.w * scale);
        int ch = (int)lroundf((float)(CFG.h - CFG.bar_h) * scale);
        lv_obj_set_size(plates[i], cw, ch);
        lv_obj_set_pos(plates[i], center_x - cw / 2, CFG.bar_h + (CFG.h - CFG.bar_h - ch) / 2);
        lv_obj_set_style_radius(plates[i], (int)(CFG.radius * zoom), 0);
        ui_glass_shadow(plates[i], (int)(CFG.card_shadow_w * zoom));
        lv_obj_set_style_opa(plates[i], (lv_opa_t)opa, 0);
        lv_obj_set_hidden(plates[i], hidden);

        lv_obj_set_style_opa(cards[i], (lv_opa_t)opa, 0);
        lv_obj_set_hidden(cards[i], hidden);
    }

    /* strip: only while the deck is out */
    if (strip) {
        lv_obj_set_hidden(strip, zoom < 0.02f);
        lv_obj_set_style_opa(strip, (lv_opa_t)(255.0f * zoom), 0);
        if (thumb) {
            int tw = lv_obj_get_width(thumb);
            float t = count > 1 ? pos / (float)(count - 1) : 0.0f;
            lv_obj_set_pos(thumb, (int)lroundf(t * (float)(CFG.strip_w - tw)), -CFG.strip_h / 2);
        }
    }
}

static void pos_cb(void *var, int32_t v)
{
    int32_t *p = var;
    *p = v;
    pos = (float)v / 1000.0f;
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
    lv_anim_set_var(&a, &anim_val);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, CFG.anim_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, pos_cb);
    lv_anim_start(&a);

    /* grow back to fullscreen right at release, in step with the snap: the
     * page slides home while it grows, instead of after it has arrived */
    zoom_anim_to(0.0f, CFG.zoom_out_ms);
}

void ui_deck_go(int idx) { go_pos((float)idx); }
int ui_deck_focus(void) { return (int)lroundf(pos); }
float ui_deck_zoom(void) { return zoom; }
int ui_deck_count(void) { return count; }

void ui_deck_set_indev(lv_indev_t *i) { indev = i; }

void ui_deck_tick(void)
{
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
    if (!indev) return;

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
                dragging = true;
                lv_anim_delete(&anim_val, pos_cb);
                zoom_anim_to(1.0f, CFG.zoom_ms);
            }
            if (dragging) {
                float np = scrub ? base + dx / (float)CFG.w * (float)(count - 1)
                                 : base - dx / (float)CFG.drag_px;
                pos = clampf(np, 0.0f, (float)(count - 1));
                anim_val = (int32_t)lroundf(pos * 1000.0f);
                layout();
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
    pos = 0;
    zoom = 0;
    anim_val = 0;
    zoom_val = 0;
    press_active = dragging = blocked = scrub = false;
}

void ui_deck_init(const ui_page_t *const *pages, int n_pages)
{
    deck_teardown();
    count = n_pages < MAX_PAGES ? n_pages : MAX_PAGES;
    if (count <= 0) return; /* transient call while pages are being reloaded */

    for (int i = 0; i < count; i++) {
        const ui_page_t *p = pages[i];

        /* glass plate first, card content on top of it: page i+1's plate is
         * drawn above page i's card, and higher pages stay on top forever */
        lv_obj_t *plate = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(plate);
        ui_glass_surface(plate, UI_GLASS_DISPLAY, 0);
        ui_glass_shadow(plate, 0);
        lv_obj_set_scrollable(plate, false);
        lv_obj_set_clickable(plate, false);
        plates[i] = plate;

        /* one page = one card filling the area below the status bar, scaled
         * down only while dragging (transparent: the plate is the glass) */
        lv_obj_t *c = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, CFG.w, CFG.h - CFG.bar_h);
        lv_obj_set_style_pad_all(c, CFG.pad, 0);
        lv_obj_set_style_pad_row(c, CFG.gap, 0);
        lv_obj_set_style_transform_pivot_x(c, CFG.w / 2, 0);
        lv_obj_set_style_transform_pivot_y(c, (CFG.h - CFG.bar_h) / 2, 0);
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
        lv_obj_t *title = ui_label(head, p->title ? p->title : "", CFG.font_title, CFG.text);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_flex_grow(title, 1);
        lv_obj_t *sub = ui_label(head, p->subtitle ? p->subtitle : "", CFG.font_small,
                                 CFG.text_dim);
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
    lv_obj_set_size(thumb, tw, CFG.strip_h * UI_STRIP_THUMB_DIV);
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
