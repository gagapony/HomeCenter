/* 3D printer page (widget drawn).
 *
 * Layout ported from the KSDIY-F101 Bambu panel (Pages/Home/HomeView.c
 * landscape layout + Pages/Print + Pages/Control sheets), Apache-2.0,
 * https://github.com/Kevincoooool/KSDIY-F101
 *
 *   ┌ device card ┐ ┌ 当前打印 .............. [实时监控] ┐
 *   │ name        │ │ [thumb] file / 42% / remain       │
 *   │ ● 在线 打印中│ │         [=========------] layer   │
 *   │  printer    │ ├ 喷头 ────┬ 热床 ────┬ 腔体 ────┤
 *   │  picture    │ └ 相机 存储 控制 耗材 ─────────────┘
 *   │ SN / link   │
 *   └─────────────┘
 *
 * Everything is sized from CFG; values are demo data until a backend exists.
 * Page settings live behind the header gear (printer_sheets.c). */
#include "ui/pages/printer/printer_page.h"

#include "ui/core/ui.h"
#include "ui/pages/printer/printer_internal.h"

printer_ui_t PR = {.speed = 1};

static int min_dim(void) { return CFG.w < CFG.h ? CFG.w : CFG.h; }

static lv_obj_t *sub_card(lv_obj_t *parent, int pad)
{
    lv_obj_t *c = ui_panel(parent);
    lv_obj_set_style_bg_color(c, CFG.panel_bg, 0);
    lv_obj_set_style_pad_all(c, pad, 0);
    return c;
}

static void on_control(lv_event_t *e)
{
    (void)e;
    printer_sheet_control_open();
}

static void on_job(lv_event_t *e)
{
    (void)e;
    printer_sheet_job_open();
}

static void on_settings(lv_event_t *e)
{
    (void)e;
    printer_sheet_settings_open();
}

static void on_todo(lv_event_t *e) { (void)e; }

static lv_obj_t *temp_tile(lv_obj_t *parent, const char *caption, const char *value,
                           const char *target)
{
    lv_obj_t *tile = sub_card(parent, CFG.pad / 2);
    lv_obj_set_width(tile, 0);
    lv_obj_set_flex_grow(tile, 1);
    lv_obj_set_height(tile, lv_pct(100));
    lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tile, 0, 0);

    ui_label(tile, caption, CFG.font_small, CFG.text_dim);
    lv_obj_t *r = ui_row(tile, CFG.gap / 2);
    ui_label(r, value, CFG.font_num, CFG.text);
    lv_obj_t *t = ui_label(r, target, CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(t, 1);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    return tile;
}

static void build(lv_obj_t *parent)
{
    const int m = min_dim();
    const int pad = CFG.pad * 2 / 3;
    const int gap = CFG.gap;

    lv_obj_t *row = ui_row(parent, gap);
    lv_obj_set_flex_grow(row, 1);

    /* left: device card */
    lv_obj_t *dev = sub_card(row, pad);
    lv_obj_set_width(dev, lv_pct(29));
    lv_obj_set_height(dev, lv_pct(100));
    lv_obj_set_flex_flow(dev, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(dev, gap / 2, 0);

    lv_obj_t *name = ui_label(dev, "X1 Carbon", CFG.font_title, CFG.text);
    lv_obj_set_width(name, lv_pct(100));
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *state = ui_row(dev, CFG.gap / 2);
    ui_dot(state, CFG.accent2, m * 13 / 480 > 6 ? m * 13 / 480 : 6);
    ui_label(state, "在线", CFG.font_small, CFG.accent2);
    PR.lbl_state = ui_label(state, "打印中", CFG.font_small, CFG.text_dim);

    lv_obj_t *pic = lv_obj_create(dev);
    lv_obj_set_width(pic, lv_pct(100));
    lv_obj_set_flex_grow(pic, 1);
    lv_obj_set_style_bg_color(pic, CFG.card_hi, 0);
    lv_obj_set_style_bg_opa(pic, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pic, 0, 0);
    lv_obj_set_style_radius(pic, CFG.radius * 2 / 3, 0);
    lv_obj_set_scrollable(pic, false);
    lv_obj_set_style_pad_all(pic, 0, 0);
    lv_obj_center(ui_label(pic, LV_SYMBOL_HOME, CFG.font_title, CFG.text_dim));

    lv_obj_t *sn = ui_label(dev, "01P00A1234567890", CFG.font_small, CFG.text_dim);
    lv_obj_set_width(sn, lv_pct(100));
    lv_label_set_long_mode(sn, LV_LABEL_LONG_MODE_DOTS);

    ui_button_ex(dev, "局域网 / mqtts", UI_BTN_SUBTLE, UI_BTN_FULL, CFG.h * 8 / 100, on_settings,
                 NULL);

    /* right: workspace */
    lv_obj_t *ws = ui_col(row, gap);
    lv_obj_set_width(ws, 0);
    lv_obj_set_flex_grow(ws, 1);
    lv_obj_set_height(ws, lv_pct(100));

    lv_obj_t *job = sub_card(ws, pad);
    lv_obj_set_width(job, lv_pct(100));
    lv_obj_set_flex_grow(job, 1);
    lv_obj_set_flex_flow(job, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(job, gap / 2, 0);

    lv_obj_t *jh = ui_row(job, gap);
    lv_obj_t *jt = ui_label(jh, "当前打印", CFG.font, CFG.text);
    lv_obj_set_flex_grow(jt, 1);
    ui_button_ex(jh, LV_SYMBOL_VIDEO " 实时监控", UI_BTN_SUBTLE, UI_BTN_FIT, CFG.h * 7 / 100,
                 on_job, NULL);

    lv_obj_t *jb = ui_row(job, gap);
    lv_obj_set_flex_grow(jb, 1);

    int pv = m * 21 / 100;
    lv_obj_t *thumb = lv_obj_create(jb);
    lv_obj_set_size(thumb, pv, pv);
    lv_obj_set_style_bg_color(thumb, CFG.card_hi, 0);
    lv_obj_set_style_bg_opa(thumb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(thumb, 0, 0);
    lv_obj_set_style_radius(thumb, CFG.radius * 2 / 3, 0);
    lv_obj_set_style_pad_all(thumb, 0, 0);
    lv_obj_set_scrollable(thumb, false);
    lv_obj_center(ui_label(thumb, LV_SYMBOL_FILE, CFG.font_title, CFG.text_dim));
    lv_obj_set_clickable(thumb, true);
    lv_obj_add_event_cb(thumb, on_job, LV_EVENT_CLICKED, NULL);

    lv_obj_t *det = ui_col(jb, gap / 2);
    lv_obj_set_width(det, 0);
    lv_obj_set_flex_grow(det, 1);

    lv_obj_t *file = ui_label(det, "benchy_v2.3mf", CFG.font, CFG.text);
    lv_obj_set_width(file, lv_pct(100));
    lv_label_set_long_mode(file, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *pr = ui_row(det, CFG.gap / 2);
    PR.lbl_pct = ui_label(pr, "42%", CFG.font_num, CFG.accent);
    PR.lbl_remain = ui_label(pr, "剩余 3h 12m", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(PR.lbl_remain, 1);
    lv_obj_set_style_text_align(PR.lbl_remain, LV_TEXT_ALIGN_RIGHT, 0);

    ui_bar(det, 42);

    PR.lbl_layer = ui_label(det, "第 84 / 210 层 / PLA 灰", CFG.font_small, CFG.text_dim);
    lv_obj_set_width(PR.lbl_layer, lv_pct(100));
    lv_label_set_long_mode(PR.lbl_layer, LV_LABEL_LONG_MODE_DOTS);

    /* temperatures */
    lv_obj_t *temps = ui_row(ws, gap);
    lv_obj_set_height(temps, CFG.h * 17 / 100);
    temp_tile(temps, "喷头", "210°C", "目标 210");
    temp_tile(temps, "热床", "60°C", "目标 60");
    temp_tile(temps, "腔体", "35°C", "");

    /* page shortcuts (settings lives behind the header gear) */
    lv_obj_t *acts = ui_row(ws, gap);
    lv_obj_set_height(acts, CFG.h * 12 / 100);
    ui_icon_button(acts, LV_SYMBOL_VIDEO, "相机", on_todo, NULL);
    ui_icon_button(acts, LV_SYMBOL_FILE, "设备存储", on_todo, NULL);
    ui_icon_button(acts, LV_SYMBOL_BARS, "控制", on_control, NULL);
    ui_icon_button(acts, LV_SYMBOL_DRIVE, "耗材", on_todo, NULL);
}

static void settings(const ui_page_t *page)
{
    (void)page;
    printer_sheet_settings_open();
}

const ui_page_t page_printer = {
    .title = "3D 打印机",
    .subtitle = "X1 Carbon / 局域网",
    .image = NULL,
    .build = build,
    .settings = settings,
};
