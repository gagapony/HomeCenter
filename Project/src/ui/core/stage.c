/* Navigation shell: glass sidebar with one button per page, glass stage card
 * showing the selected page (header title/subtitle + page body). */
#include "ui/core/stage.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "hal/fs.h"
#include "ui/core/glass.h"
#include "ui/core/theme.h"
#include "ui/core/ui_params.h"
#include "ui/core/widgets.h"

static lv_obj_t *sidebar, *stage_card, *stage_title, *stage_sub, *page_wrap;
static lv_obj_t *nav_items[UI_STAGE_MAX_PAGES];
static lv_obj_t *page_bodies[UI_STAGE_MAX_PAGES];
static const ui_page_t *page_defs[UI_STAGE_MAX_PAGES];
static int count;
static int current;

/* active/inactive look of a sidebar entry */
static void nav_style_item(lv_obj_t *item, bool active)
{
    if (active)
        ui_glass_fill(item, CFG.accent, CFG.btn_opa_filled, CFG.radius_sm);
    else
        lv_obj_set_style_bg_opa(item, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(item, CFG.btn_opa_pressed, LV_STATE_PRESSED);
}

static void on_nav_click(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ui_stage_select(idx);
}

/* first UTF-8 codepoint of `s`, for the letter badge of entries without icon */
static void first_glyph(const char *s, char out[8])
{
    out[0] = '\0';
    if (!s || !*s) return;
    int n = 1;
    unsigned char c = (unsigned char)s[0];
    if ((c & 0xE0) == 0xC0) n = 2;
    else if ((c & 0xF0) == 0xE0) n = 3;
    else if ((c & 0xF8) == 0xF0) n = 4;
    for (int i = 0; i < n && s[i]; i++) out[i] = s[i];
    out[n] = '\0';
}

static lv_obj_t *make_nav_icon(lv_obj_t *item, const ui_page_t *p)
{
    int sz = CFG.nav_icon;
    if (p->icon && *p->icon && fs_exists(p->icon)) {
        char lvpath[520];
        fs_lv_path(p->icon, lvpath, sizeof(lvpath));
        lv_obj_t *img = lv_image_create(item);
        lv_obj_set_size(img, sz, sz);
        lv_image_set_src(img, lvpath);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
        lv_obj_set_style_radius(img, CFG.radius_xs, 0);
        lv_obj_set_clickable(img, false);
        return img;
    }
    /* letter badge: first character of the page title */
    lv_obj_t *badge = lv_obj_create(item);
    lv_obj_remove_style_all(badge);
    lv_obj_set_size(badge, sz, sz);
    lv_obj_set_style_radius(badge, CFG.radius_xs, 0);
    lv_obj_set_style_bg_color(badge, CFG.card_hi, 0);
    lv_obj_set_style_bg_opa(badge, CFG.btn_opa_subtle, 0);
    lv_obj_set_style_border_color(badge, CFG.glass_border, 0);
    lv_obj_set_style_border_opa(badge, CFG.btn_border_opa, 0);
    lv_obj_set_style_border_width(badge, UI_GLASS_BORDER_W, 0);
    lv_obj_set_clickable(badge, false);
    char g[8];
    first_glyph(p->title ? p->title : "?", g);
    lv_obj_t *l = ui_label(badge, g, CFG.font, CFG.accent);
    lv_obj_center(l);
    return badge;
}

void ui_stage_teardown(void)
{
    if (sidebar) {
        lv_obj_delete(sidebar);
        sidebar = NULL;
    }
    if (stage_card) {
        lv_obj_delete(stage_card);
        stage_card = NULL;
    }
    for (int i = 0; i < UI_STAGE_MAX_PAGES; i++) {
        nav_items[i] = NULL;
        page_bodies[i] = NULL;
        page_defs[i] = NULL;
    }
    stage_title = stage_sub = page_wrap = NULL;
    count = 0;
    current = 0;
}

static void build_page_body(int i)
{
    const ui_page_t *p = page_defs[i];
    lv_obj_t *pw = lv_obj_create(page_wrap);
    lv_obj_remove_style_all(pw);
    lv_obj_set_size(pw, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_row(pw, CFG.gap, 0);
    lv_obj_set_scrollable(pw, false);
    lv_obj_set_flex_flow(pw, LV_FLEX_FLOW_COLUMN);
    page_bodies[i] = pw;

    bool ok = false;
    if (p->build) {
        ok = p->build(pw, p->ctx);
    } else if (p->image && *p->image && fs_exists(p->image)) {
        char lvpath[520];
        fs_lv_path(p->image, lvpath, sizeof(lvpath));
        lv_obj_t *pic = lv_image_create(pw);
        lv_obj_set_size(pic, lv_pct(100), lv_pct(100));
        lv_image_set_src(pic, lvpath);
        lv_image_set_inner_align(pic, LV_IMAGE_ALIGN_CONTAIN);
        ok = true;
    }
    if (!ok) {
        ui_label(pw, "这个页面加载失败", CFG.font, CFG.text_dim);
        if (p->image) ui_label(pw, p->image, CFG.font_small, CFG.text_dim);
    }
    lv_obj_set_hidden(pw, i != current);
}

void ui_stage_select(int idx)
{
    if (idx < 0 || idx >= count) return;
    current = idx;
    const ui_page_t *p = page_defs[idx];
    lv_label_set_text(stage_title, p->title ? p->title : "");
    lv_label_set_text(stage_sub, p->subtitle ? p->subtitle : "");
    for (int i = 0; i < count; i++) {
        if (page_bodies[i]) lv_obj_set_hidden(page_bodies[i], i != idx);
        if (nav_items[i]) nav_style_item(nav_items[i], i == idx);
    }
}

int ui_stage_current(void) { return current; }
int ui_stage_count(void) { return count; }

void ui_stage_item_center(int idx, int *x, int *y)
{
    int list_x = CFG.nav_x + CFG.nav_pad;
    int list_y = CFG.nav_y + CFG.nav_pad;
    int step = CFG.nav_item_h + CFG.nav_item_gap;
    *x = list_x + (CFG.nav_w - 2 * CFG.nav_pad) / 2;
    *y = list_y + idx * step + CFG.nav_item_h / 2;
}

void ui_stage_init(const ui_page_t *const *pages, int n_pages)
{
    ui_stage_teardown();
    count = n_pages < UI_STAGE_MAX_PAGES ? n_pages : UI_STAGE_MAX_PAGES;
    for (int i = 0; i < count; i++) page_defs[i] = pages[i];
    current = 0;

    /* ---- sidebar ---- */
    sidebar = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(sidebar);
    lv_obj_set_pos(sidebar, CFG.nav_x, CFG.nav_y);
    lv_obj_set_size(sidebar, CFG.nav_w, CFG.nav_h);
    ui_glass_surface(sidebar, UI_GLASS_DISPLAY, CFG.radius);
    ui_glass_shadow(sidebar, CFG.card_shadow_w);
    lv_obj_set_style_pad_all(sidebar, CFG.nav_pad, 0);
    lv_obj_set_style_pad_row(sidebar, CFG.nav_item_gap, 0);
    lv_obj_set_flex_flow(sidebar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(sidebar, true);
    lv_obj_set_scroll_dir(sidebar, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sidebar, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < count; i++) {
        const ui_page_t *p = page_defs[i];
        lv_obj_t *item = lv_button_create(sidebar);
        lv_obj_set_width(item, lv_pct(100));
        lv_obj_set_height(item, CFG.nav_item_h);
        lv_obj_set_flex_grow(item, 0);
        lv_obj_set_style_radius(item, CFG.radius_sm, 0);
        lv_obj_set_style_border_width(item, 0, 0);
        lv_obj_set_style_shadow_width(item, 0, 0);
        lv_obj_set_style_pad_hor(item, CFG.pad_xs, 0);
        lv_obj_set_style_pad_ver(item, 0, 0);
        lv_obj_set_style_pad_column(item, CFG.gap_sm, 0);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        make_nav_icon(item, p);
        lv_obj_t *lbl = ui_label(item, p->title ? p->title : "", CFG.font, CFG.text);
        lv_obj_set_flex_grow(lbl, 1);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_add_event_cb(item, on_nav_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        nav_items[i] = item;
    }

    /* ---- stage card ---- */
    stage_card = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(stage_card);
    lv_obj_set_pos(stage_card, CFG.page_x, CFG.page_y);
    lv_obj_set_size(stage_card, CFG.page_w, CFG.page_h);
    ui_glass_surface(stage_card, UI_GLASS_DISPLAY, CFG.radius);
    ui_glass_shadow(stage_card, CFG.card_shadow_w);
    lv_obj_set_style_pad_all(stage_card, CFG.pad, 0);
    lv_obj_set_style_pad_row(stage_card, CFG.gap, 0);
    lv_obj_set_scrollable(stage_card, false);
    lv_obj_set_flex_flow(stage_card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *head = lv_obj_create(stage_card);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_scrollable(head, false);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(head, CFG.gap, 0);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    stage_title = ui_label(head, "", CFG.font_title, CFG.text);
    lv_obj_set_flex_grow(stage_title, 1);
    lv_label_set_long_mode(stage_title, LV_LABEL_LONG_MODE_DOTS);
    stage_sub = ui_label(head, "", CFG.font_small, CFG.text_dim);
    lv_label_set_long_mode(stage_sub, LV_LABEL_LONG_MODE_DOTS);

    page_wrap = lv_obj_create(stage_card);
    lv_obj_remove_style_all(page_wrap);
    lv_obj_set_width(page_wrap, lv_pct(100));
    lv_obj_set_flex_grow(page_wrap, 1);
    lv_obj_set_style_pad_all(page_wrap, 0, 0);
    lv_obj_set_scrollable(page_wrap, false);

    for (int i = 0; i < count; i++) build_page_body(i);

    /* sidebar on top of nothing else; keep the page body clipped inside card */
    if (count > 0) ui_stage_select(0);
}
