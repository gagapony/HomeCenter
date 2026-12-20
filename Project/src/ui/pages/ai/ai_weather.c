#include "ui/pages/ai/ai_weather.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ai/ai_client.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"

static lv_obj_t *lbl_desc, *lbl_temp, *lbl_place, *lbl_tomorrow, *lbl_humi;
static lv_obj_t *lbl_clock, *lbl_date, *lbl_greet;
static lv_timer_t *clock_timer, *weather_timer;
static int weather_countdown = 0; /* seconds until the next fetch */
static bool weather_pending;

static void set_label(lv_obj_t *label, const char *text)
{
    if (!label || !text) return;
    const char *cur = lv_label_get_text(label);
    if (!cur || strcmp(cur, text)) lv_label_set_text(label, text);
}

static void on_weather(bool ok, const char *body, const char *text)
{
    (void)text;
    weather_pending = false;
    char desc[32], temp[16], place[96], tomorrow[48], humidity[16];
    if (!ok || !ai_json_string(body, "desc", desc, sizeof(desc))) {
        weather_countdown = UI_AI_WEATHER_RETRY_SEC;
        return;
    }
    if (ai_json_string(body, "temp", temp, sizeof(temp))) set_label(lbl_temp, temp);
    if (ai_json_string(body, "place", place, sizeof(place))) set_label(lbl_place, place);
    if (ai_json_string(body, "tomorrow", tomorrow, sizeof(tomorrow))) set_label(lbl_tomorrow, tomorrow);
    if (ai_json_string(body, "humidity", humidity, sizeof(humidity))) set_label(lbl_humi, humidity);
    set_label(lbl_desc, desc);
    weather_countdown = UI_AI_WEATHER_REFRESH_SEC;
}

static void weather_tick(lv_timer_t *t)
{
    (void)t;
    if (weather_pending) return;
    if (weather_countdown > 0) {
        weather_countdown--;
        return;
    }
    weather_countdown = UI_AI_WEATHER_RETRY_SEC;
    if (ai_client_weather(on_weather)) weather_pending = true;
}

static void clock_tick(lv_timer_t *t)
{
    (void)t;
    time_t now = time(NULL);
    struct tm tm_;
    localtime_r(&now, &tm_);
    char hm[8];
    snprintf(hm, sizeof(hm), "%02d:%02d", tm_.tm_hour, tm_.tm_min);
    set_label(lbl_clock, hm);
    if (lbl_date) {
        static const char *wd[] = {"日", "一", "二", "三", "四", "五", "六"};
        char date[32];
        snprintf(date, sizeof(date), "%d月%d日 周%s", tm_.tm_mon + 1, tm_.tm_mday,
                 wd[tm_.tm_wday % 7]);
        set_label(lbl_date, date);
    }
    if (lbl_greet) {
        int h = tm_.tm_hour;
        const char *g = h < 5 ? "夜深了" : h < 11 ? "早上好" : h < 13 ? "中午好" : h < 18 ? "下午好"
                        : h < 23 ? "晚上好" : "夜深了";
        set_label(lbl_greet, g);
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
    lbl_desc = ui_label(r1, "--", CFG.font_title, CFG.warning);
    lbl_temp = ui_label(r1, "--°C", CFG.font_num, CFG.text);
    lv_obj_t *sp = ui_label(r1, "", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(sp, 1);
    lbl_place = ui_label(r1, "获取天气...", CFG.font_small, CFG.text_dim);
    lv_label_set_long_mode(lbl_place, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *r2 = ui_row(card, CFG.gap_sm);
    lbl_tomorrow = ui_label(r2, "--° / --°", CFG.font_small, CFG.text_dim);
    lv_obj_t *sp2 = ui_label(r2, "", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(sp2, 1);
    lbl_humi = ui_label(r2, "湿度 --%", CFG.font_small, CFG.text_dim);

    weather_countdown = 0;
    weather_pending = false;
    weather_timer = lv_timer_create(weather_tick, 1000, NULL);
    weather_tick(NULL);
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
    ai_client_cancel_weather();
    if (clock_timer) lv_timer_delete(clock_timer);
    if (weather_timer) lv_timer_delete(weather_timer);
    clock_timer = NULL;
    weather_timer = NULL;
    weather_pending = false;
    lbl_clock = lbl_date = lbl_greet = NULL;
    lbl_desc = lbl_temp = lbl_place = lbl_tomorrow = lbl_humi = NULL;
}
