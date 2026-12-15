#include "ui/pages/ai/ai_weather.h"

#include <stdio.h>
#include <time.h>

#include "ui/core/ui.h"

static lv_obj_t *lbl_clock, *lbl_date, *lbl_greet;
static lv_timer_t *clock_timer;

static void clock_tick(lv_timer_t *t)
{
    (void)t;
    time_t now = time(NULL);
    struct tm tm_;
    localtime_r(&now, &tm_);
    if (lbl_clock) lv_label_set_text_fmt(lbl_clock, "%02d:%02d", tm_.tm_hour, tm_.tm_min);
    if (lbl_date) {
        static const char *wd[] = {"日", "一", "二", "三", "四", "五", "六"};
        lv_label_set_text_fmt(lbl_date, "%d月%d日 周%s", tm_.tm_mon + 1, tm_.tm_mday,
                              wd[tm_.tm_wday % 7]);
    }
    if (lbl_greet) {
        int h = tm_.tm_hour;
        const char *g = h < 5 ? "夜深了" : h < 11 ? "早上好" : h < 13 ? "中午好" : h < 18 ? "下午好"
                        : h < 23 ? "晚上好" : "夜深了";
        lv_label_set_text(lbl_greet, g);
    }
}

void ai_weather_build(lv_obj_t *parent, int gap, int pad)
{
    lv_obj_t *card = ui_card(parent, pad);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_flex_grow(card, 1);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, CFG.gap_sm, 0);

    lv_obj_t *r1 = ui_row(card, CFG.gap_sm);
    ui_label(r1, "晴", CFG.font_title, CFG.warning);
    ui_label(r1, "24°C", CFG.font_num, CFG.text);
    lv_obj_t *sp = ui_label(r1, "", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(sp, 1);
    lv_obj_t *place = ui_label(r1, "杭州 / 东南风 2 级", CFG.font_small, CFG.text_dim);
    lv_label_set_long_mode(place, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *r2 = ui_row(card, CFG.gap_sm);
    ui_label(r2, "明天 26° / 17°", CFG.font_small, CFG.text_dim);
    lv_obj_t *sp2 = ui_label(r2, "", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(sp2, 1);
    ui_label(r2, "湿度 48%", CFG.font_small, CFG.text_dim);
}

void ai_clock_build(lv_obj_t *parent, int gap, int pad)
{
    lv_obj_t *card = ui_card(parent, pad);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_flex_grow(card, 1);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, CFG.gap_xs, 0);

    lv_obj_t *r = ui_row(card, CFG.gap_sm);
    lbl_clock = ui_label(r, "--:--", CFG.font_big, CFG.text);
    lv_obj_t *sp = ui_label(r, "", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(sp, 1);
    lbl_date = ui_label(r, "", CFG.font_small, CFG.text_dim);
    lbl_greet = ui_label(card, "", CFG.font_small, CFG.text_dim);

    clock_timer = lv_timer_create(clock_tick, 1000, NULL);
    clock_tick(NULL);
}

void ai_weather_deinit(void)
{
    if (clock_timer) lv_timer_delete(clock_timer);
    clock_timer = NULL;
    lbl_clock = lbl_date = lbl_greet = NULL;
}
