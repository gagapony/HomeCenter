#include "ui/core/widgets.h"

#include <stdint.h>

/* --- gestures that belong to a widget, not to the page deck --- */

static bool claimed;

static void claim_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) claimed = true;
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) claimed = false;
}

static void claim(lv_obj_t *obj) { lv_obj_add_event_cb(obj, claim_cb, LV_EVENT_ALL, NULL); }

bool ui_input_claimed(void) { return claimed; }

/* --- widget helpers --- */

lv_obj_t *ui_panel(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_style_bg_color(o, CFG.card_bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, CFG.radius, 0);
    lv_obj_set_style_pad_all(o, CFG.pad, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

lv_obj_t *ui_card(lv_obj_t *parent, int pad)
{
    lv_obj_t *c = ui_panel(parent);
    lv_obj_set_style_bg_color(c, CFG.panel_bg, 0);
    lv_obj_set_style_pad_all(c, pad, 0);
    return c;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font ? font : CFG.font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *ui_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, (int)(CFG.h * 0.10f));
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, CFG.radius / 2, 0);
    lv_obj_set_style_bg_color(b, CFG.accent, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, CFG.font, 0);
    lv_obj_set_style_text_color(l, CFG.text, 0);
    lv_obj_center(l);

    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    claim(b);
    return b;
}

lv_obj_t *ui_slider(lv_obj_t *parent, int value, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *s = lv_slider_create(parent);
    lv_obj_set_width(s, lv_pct(100));
    lv_obj_set_height(s, (int)(CFG.h * 0.02f));
    lv_slider_set_range(s, 0, 100);
    lv_slider_set_value(s, value, LV_ANIM_OFF);
    if (cb) lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, user_data);
    claim(s);
    return s;
}

lv_obj_t *ui_switch(lv_obj_t *parent, bool on, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *s = lv_switch_create(parent);
    if (on) lv_obj_add_state(s, LV_STATE_CHECKED);
    if (cb) lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, user_data);
    claim(s);
    return s;
}

lv_obj_t *ui_row(lv_obj_t *parent, int gap)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_pad_column(o, gap, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return o;
}

lv_obj_t *ui_col(lv_obj_t *parent, int gap)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_pad_row(o, gap, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    return o;
}

static void button_style(lv_obj_t *b, ui_btn_style_t style)
{
    lv_color_t bg = CFG.accent;
    lv_opa_t bg_opa = LV_OPA_COVER;
    lv_color_t border = CFG.accent;
    int bw = 0;
    switch (style) {
    case UI_BTN_OUTLINE:
        bg = CFG.track;
        bg_opa = LV_OPA_TRANSP;
        border = CFG.track;
        bw = 1;
        break;
    case UI_BTN_SUBTLE:
        bg = CFG.card_hi;
        bg_opa = LV_OPA_COVER;
        break;
    case UI_BTN_DANGER:
        bg = CFG.danger;
        border = CFG.danger;
        break;
    case UI_BTN_FILLED:
    default:
        break;
    }
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, bg_opa, 0);
    lv_obj_set_style_border_color(b, border, 0);
    lv_obj_set_style_border_width(b, bw, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_radius(b, CFG.radius / 2, 0);
    lv_obj_set_style_pad_hor(b, CFG.pad / 2, 0);
    lv_obj_set_style_pad_ver(b, 0, 0);
}

lv_obj_t *ui_button_ex(lv_obj_t *parent, const char *text, ui_btn_style_t style, int w, int h,
                       lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_button_create(parent);
    if (w == UI_BTN_GROW) {
        lv_obj_set_width(b, 0);
        lv_obj_set_flex_grow(b, 1);
    } else if (w == UI_BTN_FIT) {
        lv_obj_set_width(b, LV_SIZE_CONTENT);
    } else if (w == UI_BTN_FULL) {
        lv_obj_set_width(b, lv_pct(100));
    } else {
        lv_obj_set_width(b, w);
    }
    lv_obj_set_height(b, h);
    button_style(b, style);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, CFG.font, 0);
    lv_obj_set_style_text_color(l, CFG.text, 0);
    lv_obj_center(l);

    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    claim(b);
    return b;
}

void ui_button_set_style(lv_obj_t *btn, ui_btn_style_t style) { button_style(btn, style); }

lv_obj_t *ui_icon_button(lv_obj_t *parent, const char *icon, const char *caption,
                         lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_width(b, 0);
    lv_obj_set_height(b, lv_pct(100));
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_bg_color(b, CFG.card_bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_radius(b, CFG.radius * 2 / 3, 0);
    lv_obj_set_style_pad_all(b, CFG.pad / 4, 0);
    lv_obj_set_style_pad_row(b, CFG.gap / 4, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic = ui_label(b, icon, CFG.font, CFG.accent);
    (void)ic;
    lv_obj_t *lb = ui_label(b, caption, CFG.font_small, CFG.text);
    lv_obj_set_width(lb, lv_pct(100));
    lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lb, LV_LABEL_LONG_MODE_DOTS);

    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    claim(b);
    return b;
}

lv_obj_t *ui_bar(lv_obj_t *parent, int value)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_width(b, lv_pct(100));
    lv_obj_set_height(b, CFG.gap * 2 / 3 > 4 ? CFG.gap * 2 / 3 : 4);
    lv_bar_set_range(b, 0, 100);
    lv_bar_set_value(b, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(b, CFG.track, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, CFG.accent, LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    return b;
}

lv_obj_t *ui_dot(lv_obj_t *parent, lv_color_t color, int size)
{
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_set_size(d, size, size);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d, color, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(d, 0, 0);
    lv_obj_set_clickable(d, false);
    return d;
}

