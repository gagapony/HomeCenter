#include "ui/core/sheet.h"

#include "ui/core/widgets.h"

/* --- modal sheet --- */

static lv_obj_t *sheet;

bool ui_sheet_visible(void) { return sheet != NULL; }

void ui_sheet_close(void)
{
    if (!sheet) return;
    lv_obj_delete(sheet);
    sheet = NULL;
}

static void sheet_close_cb(lv_event_t *e) { ui_sheet_close(); }

bool ui_sheet_open(const char *title, void (*build)(lv_obj_t *parent))
{
    if (sheet) return false;

    lv_obj_t *back = lv_obj_create(lv_layer_top());
    lv_obj_set_size(back, CFG.w, CFG.h);
    lv_obj_set_pos(back, 0, 0);
    lv_obj_set_style_radius(back, 0, 0);
    lv_obj_set_style_bg_color(back, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_60, 0);
    lv_obj_set_style_border_width(back, 0, 0);
    lv_obj_set_clickable(back, true); /* swallow taps on the deck */

    lv_obj_t *panel = lv_obj_create(back);
    lv_obj_set_size(panel, lv_pct(82), lv_pct(78));
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, CFG.panel_bg, 0);
    lv_obj_set_style_radius(panel, CFG.radius, 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, CFG.pad, 0);
    lv_obj_set_scrollable(panel, false);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, CFG.gap, 0);

    lv_obj_t *head = lv_obj_create(panel);
    lv_obj_set_width(head, lv_pct(100));
    lv_obj_set_height(head, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(head, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(head, 0, 0);
    lv_obj_set_style_pad_all(head, 0, 0);
    lv_obj_set_scrollable(head, false);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    ui_label(head, title, CFG.font_title, CFG.text);
    lv_obj_t *close = lv_button_create(head);
    lv_obj_set_size(close, (int)(CFG.h * 0.08f), (int)(CFG.h * 0.08f));
    lv_obj_set_style_radius(close, CFG.radius / 2, 0);
    lv_obj_set_style_bg_color(close, CFG.card_bg, 0);
    lv_obj_add_event_cb(close, sheet_close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *x = lv_label_create(close);
    lv_label_set_text(x, LV_SYMBOL_CLOSE);
    lv_obj_center(x);

    lv_obj_t *body = lv_obj_create(panel);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_scrollable(body, false);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, CFG.gap, 0);

    if (build) build(body);
    sheet = back;
    return true;
}

