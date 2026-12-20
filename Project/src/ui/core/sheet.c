#include "ui/core/sheet.h"

#include "ui/core/glass.h"
#include "ui/core/theme.h"
#include "ui/core/ui_params.h"
#include "ui/core/widgets.h"

static lv_obj_t *sheet;
static ui_sheet_close_cb_t close_cb;
static void *close_user;

bool ui_sheet_visible(void) { return sheet != NULL; }

void ui_sheet_set_close_cb(ui_sheet_close_cb_t cb, void *user_data)
{
    close_cb = cb;
    close_user = user_data;
}

void ui_sheet_close(void)
{
    if (!sheet) return;
    ui_sheet_close_cb_t cb = close_cb;
    void *user = close_user;
    close_cb = NULL;
    close_user = NULL;
    lv_obj_delete(sheet);
    sheet = NULL;
    if (cb) cb(user);
}

static void sheet_close_cb(lv_event_t *e) { ui_sheet_close(); }

bool ui_sheet_open(const char *title, void (*build)(lv_obj_t *parent))
{
    if (sheet) return false;
    close_cb = NULL;
    close_user = NULL;

    lv_obj_t *back = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(back);
    lv_obj_set_size(back, CFG.w, CFG.h);
    lv_obj_set_pos(back, 0, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(UI_COLOR_SHADOW), 0);
    lv_obj_set_style_bg_opa(back, CFG.sheet_scrim, 0);
    lv_obj_set_clickable(back, true); /* swallow taps on the deck */

    lv_obj_t *panel = lv_obj_create(back);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, lv_pct(CFG.sheet_w_pct), lv_pct(CFG.sheet_h_pct));
    lv_obj_center(panel);
    ui_glass_surface(panel, UI_GLASS_DISPLAY, CFG.radius);
    lv_obj_set_style_bg_opa(panel, UI_SHEET_OPA, 0);
    ui_glass_shadow(panel, CFG.card_shadow_w);
    lv_obj_set_style_pad_all(panel, CFG.pad, 0);
    lv_obj_set_scrollable(panel, false);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, CFG.gap, 0);

    lv_obj_t *head = lv_obj_create(panel);
    lv_obj_remove_style_all(head);
    lv_obj_set_width(head, lv_pct(100));
    lv_obj_set_height(head, LV_SIZE_CONTENT);
    lv_obj_set_scrollable(head, false);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    ui_label(head, title, CFG.font_title, CFG.text);
    lv_obj_t *close = lv_button_create(head);
    lv_obj_set_size(close, CFG.sheet_close, CFG.sheet_close);
    ui_glass_fill(close, CFG.glass_widget, CFG.btn_opa_subtle, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(close, CFG.btn_opa_pressed, LV_STATE_PRESSED);
    lv_obj_add_event_cb(close, sheet_close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *x = lv_label_create(close);
    lv_label_set_text(x, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(x, CFG.text, 0);
    lv_obj_center(x);

    lv_obj_t *body = lv_obj_create(panel);
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_scrollable(body, false);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, CFG.gap, 0);

    if (build) build(body);
    sheet = back;
    return true;
}
