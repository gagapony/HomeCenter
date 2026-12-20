#include "ui/core/widgets.h"

#include <stdint.h>

#include "ui/core/glass.h"
#include "ui/core/ui_params.h"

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

/* --- containers --- */

static lv_obj_t *flex_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o); /* first: it would wipe sizes set before it */
    lv_obj_set_size(o, w, h);
    lv_obj_set_overflow_visible(o, true);
    lv_obj_set_scrollable(o, false);
    return o;
}

lv_obj_t *ui_panel(lv_obj_t *parent)
{
    lv_obj_t *o = flex_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(o, CFG.pad, 0);
    return o;
}

lv_obj_t *ui_card(lv_obj_t *parent, int pad)
{
    lv_obj_t *o = flex_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    ui_glass_surface(o, UI_GLASS_WIDGET, CFG.radius_sm);
    lv_obj_set_style_pad_all(o, pad, 0);
    /* Same idea as a CSS :checked rule: set this state from the page and the
     * card gets a matte accent/glass blend and a quiet accent rim. */
    lv_obj_set_style_bg_color(o, lv_color_mix(CFG.accent, CFG.glass_widget, 64),
                              LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(o, CFG.card_active_opa, LV_STATE_CHECKED);
    lv_obj_set_style_border_color(o, CFG.accent, LV_STATE_CHECKED);
    lv_obj_set_style_border_opa(o, CFG.card_active_border_opa, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(o, lv_color_mix(CFG.accent, CFG.glass_widget, 92),
                              LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(o, CFG.card_active_opa, LV_STATE_PRESSED);
    lv_obj_set_style_border_opa(o, CFG.card_active_border_opa, LV_STATE_PRESSED);
    return o;
}

void ui_card_set_active(lv_obj_t *card, bool active)
{
    if (!card) return;
    if (active) lv_obj_add_state(card, LV_STATE_CHECKED);
    else lv_obj_remove_state(card, LV_STATE_CHECKED);
}

lv_obj_t *ui_row(lv_obj_t *parent, int gap)
{
    lv_obj_t *o = flex_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_column(o, gap, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return o;
}

lv_obj_t *ui_col(lv_obj_t *parent, int gap)
{
    lv_obj_t *o = flex_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(o, gap, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    return o;
}

/* --- leaf widgets --- */

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font ? font : CFG.font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *ui_dot(lv_obj_t *parent, lv_color_t color, int size)
{
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, size, size);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d, color, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_clickable(d, false);
    return d;
}

lv_obj_t *ui_bar(lv_obj_t *parent, int value)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_width(b, lv_pct(100));
    lv_obj_set_height(b, CFG.bar_thickness);
    lv_bar_set_range(b, 0, 100);
    lv_bar_set_value(b, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(b, CFG.track, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, CFG.bar_bg_opa, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, CFG.accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(b, CFG.btn_opa_filled, LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    return b;
}

/* --- buttons --- */

static void button_width(lv_obj_t *b, int w)
{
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
}

static void button_style(lv_obj_t *b, ui_btn_style_t style)
{
    bool primary = style == UI_BTN_FILLED || style == UI_BTN_DANGER;
    lv_color_t fill = style == UI_BTN_DANGER ? CFG.danger : CFG.accent;
    lv_opa_t opa = CFG.btn_opa_outline;
    switch (style) {
    case UI_BTN_OUTLINE: fill = CFG.glass_widget; opa = CFG.btn_opa_outline; break;
    case UI_BTN_SUBTLE: fill = CFG.glass_widget; opa = CFG.btn_opa_subtle; break;
    case UI_BTN_DANGER: opa = CFG.btn_opa_danger; break;
    case UI_BTN_FILLED:
    default: opa = CFG.btn_opa_filled; break;
    }
    if (primary) fill = lv_color_darken(fill, 12);
    ui_glass_fill(b, fill, opa, CFG.radius_xs);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_opa(b, CFG.btn_border_opa, 0);
    lv_obj_set_style_pad_hor(b, CFG.pad_sm, 0);
    lv_obj_set_style_pad_ver(b, 0, 0);
    lv_obj_set_style_bg_opa(b, CFG.btn_opa_pressed, LV_STATE_PRESSED);
}

lv_obj_t *ui_button_ex(lv_obj_t *parent, const char *text, ui_btn_style_t style, int w, int h,
                       lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_button_create(parent);
    button_width(b, w);
    lv_obj_set_height(b, h);
    button_style(b, style);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, CFG.font, 0);
    lv_obj_set_style_text_color(l, CFG.text, 0);
    lv_obj_set_style_text_color(l, CFG.text, LV_STATE_PRESSED);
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
    ui_glass_surface(b, UI_GLASS_WIDGET, (int)(CFG.radius * UI_ICON_BTN_RADIUS_FACTOR));
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_bg_opa(b, CFG.btn_opa_outline, 0);
    lv_obj_set_style_pad_all(b, (int)(CFG.pad * UI_ICON_BTN_PAD_FACTOR), 0);
    lv_obj_set_style_pad_row(b, (int)(CFG.gap * UI_ICON_BTN_PAD_ROW_FACTOR), 0);
    lv_obj_set_style_bg_opa(b, CFG.btn_opa_pressed, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *well = lv_obj_create(b);
    lv_obj_remove_style_all(well);
    lv_obj_set_size(well, CFG.icon_well, CFG.icon_well);
    lv_obj_set_style_radius(well, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(well, CFG.accent, 0);
    lv_obj_set_style_bg_opa(well, CFG.btn_opa_outline, 0);
    lv_obj_set_clickable(well, false);
    lv_obj_set_scrollable(well, false);
    lv_obj_t *ic = ui_label(well, icon, CFG.font, CFG.text);
    lv_obj_set_clickable(ic, false);
    lv_obj_center(ic);
    lv_obj_t *lb = ui_label(b, caption, CFG.font_small, CFG.text);
    lv_obj_set_width(lb, lv_pct(100));
    lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lb, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_max_lines(lb, 1);

    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    claim(b);
    return b;
}

/* --- inputs --- */

lv_obj_t *ui_slider(lv_obj_t *parent, int value, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *s = lv_slider_create(parent);
    lv_obj_set_width(s, lv_pct(100));
    lv_obj_set_height(s, CFG.slider_h);
    lv_slider_set_range(s, 0, 100);
    lv_slider_set_value(s, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(s, CFG.bar_bg_opa, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, CFG.track, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, CFG.accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, CFG.accent, LV_PART_KNOB);
    /* slightly oversized knob + soft accent glow while dragging */
    lv_obj_set_style_pad_all(s, CFG.gap_xs + 2, LV_PART_KNOB);
    lv_obj_set_style_shadow_color(s, CFG.accent, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, 0, LV_PART_KNOB);
    lv_obj_set_style_shadow_opa(s, 0, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, CFG.glow_w / 2, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_set_style_shadow_opa(s, CFG.glow_opa, LV_PART_KNOB | LV_STATE_PRESSED);
    if (cb) lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, user_data);
    claim(s);
    return s;
}

lv_obj_t *ui_switch(lv_obj_t *parent, bool on, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *s = lv_switch_create(parent);
    if (on) lv_obj_add_state(s, LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(s, CFG.btn_opa_outline, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, CFG.btn_opa_filled, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_shadow_color(s, CFG.accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_shadow_width(s, CFG.glow_w, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_shadow_opa(s, CFG.glow_opa, LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (cb) lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, user_data);
    claim(s);
    return s;
}
