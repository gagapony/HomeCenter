#include "ui/core/status_bar.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ui/core/glass.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"

static lv_obj_t *bar, *lbl_time, *lbl_wifi, *lbl_charge, *lbl_batt, *lbl_pct;

static lv_obj_t *mini_row(lv_obj_t *parent, int gap)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_set_size(r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_set_style_pad_column(r, gap, 0);
    lv_obj_set_scrollable(r, false);
    lv_obj_set_clickable(r, false);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return r;
}

static void clock_tick(lv_timer_t *t)
{
    (void)t;
    time_t now = time(NULL);
    struct tm tm_;
    localtime_r(&now, &tm_);
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", tm_.tm_hour, tm_.tm_min);
    const char *cur = lv_label_get_text(lbl_time);
    if (!cur || strcmp(cur, buf)) lv_label_set_text(lbl_time, buf);
}

static const char *battery_icon(int pct)
{
    if (pct >= 90) return LV_SYMBOL_BATTERY_FULL;
    if (pct >= 70) return LV_SYMBOL_BATTERY_3;
    if (pct >= 45) return LV_SYMBOL_BATTERY_2;
    if (pct >= 20) return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}

void status_bar_set_battery(int pct, bool charging)
{
    if (!lbl_batt) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    lv_label_set_text(lbl_batt, battery_icon(pct));
    lv_obj_set_style_text_color(lbl_batt, pct <= 20 && !charging ? CFG.danger : CFG.text, 0);
    lv_label_set_text_fmt(lbl_pct, "%d%%", pct);
    lv_obj_set_hidden(lbl_charge, !charging);
}

void status_bar_set_wifi(bool connected)
{
    if (!lbl_wifi) return;
    lv_obj_set_style_text_color(lbl_wifi, connected ? CFG.text : CFG.text_dim, 0);
}

void status_bar_build(void)
{
    bar = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, CFG.w, CFG.bar_h);
    lv_obj_set_pos(bar, 0, 0);
    ui_glass_surface(bar, UI_GLASS_DISPLAY, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(bar, UI_BAR_BORDER_W, 0);
    lv_obj_set_style_pad_hor(bar, CFG.pad, 0);
    lv_obj_set_style_pad_ver(bar, 0, 0);
    lv_obj_set_scrollable(bar, false);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lbl_time = ui_label(bar, "--:--", CFG.font_small, CFG.text);

    lv_obj_t *right = mini_row(bar, CFG.gap_sm);
    lbl_wifi = ui_label(right, LV_SYMBOL_WIFI, CFG.font_small, CFG.text);
    lbl_charge = ui_label(right, LV_SYMBOL_CHARGE, CFG.font_small, CFG.warning);
    lbl_batt = ui_label(right, LV_SYMBOL_BATTERY_3, CFG.font_small, CFG.text);
    lbl_pct = ui_label(right, "78%", CFG.font_small, CFG.text_dim);

    lv_timer_create(clock_tick, 1000, NULL);
    clock_tick(NULL);

    status_bar_set_battery(78, false);
    status_bar_set_wifi(true);
}

lv_obj_t *status_bar_obj(void)
{
    return bar;
}

void status_bar_set_visible(bool visible)
{
    if (bar) lv_obj_set_hidden(bar, !visible);
}
