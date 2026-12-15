/* AI assistant page: weather + clock on the left, pet on the right, wake-word
 * voice bar at the bottom. The page only draws ai_state; the demo driver below
 * simulates wake word -> VAD end -> bridge /ask -> reply -> TTS end so the
 * whole flow can be exercised without audio hardware. */
#include "ui/pages/ai/ai_page.h"

#include <stdio.h>
#include <string.h>

#include "ai/ai_client.h"
#include "ai/ai_state.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"
#include "ui/pages/ai/ai_pet.h"
#include "ui/pages/ai/ai_weather.h"

static lv_obj_t *lbl_status, *lbl_bubble, *dot;

static const char *const SAMPLES[] = {
    "小禾小禾，还有多久打印完",
    "小禾小禾，帮我关掉客厅的灯",
    "小禾小禾，关掉打印机的灯",
};
static int sample_idx;

enum { PH_LISTEN = 1, PH_WAIT, PH_SPEAK };
static struct {
    int phase;
    int ticks;
    int speak_ticks;
    const char *q;
} F;

static void start_flow(void)
{
    if (ai_get_state() != AI_IDLE) return;
    F.q = SAMPLES[sample_idx++ % 3];
    F.phase = PH_LISTEN;
    F.ticks = 0;
    ai_wake();
}

static void on_pet_tap(lv_event_t *e)
{
    (void)e;
    start_flow(); /* dev: tap the pet instead of saying the wake word */
}

static void on_state(const ai_snapshot_t *s)
{
    ai_pet_set_state(s->state);
    if (!lbl_status) return;

    switch (s->state) {
    case AI_LISTENING:
        lv_obj_set_style_bg_color(dot, CFG.accent, 0);
        lv_label_set_text(lbl_status, "正在听... 说完自动停");
        lv_label_set_text(lbl_bubble, "...");
        break;
    case AI_THINKING:
        lv_obj_set_style_bg_color(dot, CFG.warning, 0);
        lv_label_set_text(lbl_status, s->transcript[0] ? s->transcript : "正在想...");
        lv_label_set_text(lbl_bubble, "...");
        break;
    case AI_SPEAKING:
        lv_obj_set_style_bg_color(dot, CFG.accent2, 0);
        lv_label_set_text(lbl_status, "正在回答...");
        lv_label_set_text(lbl_bubble, s->reply[0] ? s->reply : "...");
        break;
    case AI_IDLE:
    default:
        lv_obj_set_style_bg_color(dot, CFG.accent2, 0);
        lv_label_set_text(lbl_status, "说「小禾小禾」叫我");
        lv_label_set_text(lbl_bubble, s->reply[0] ? s->reply : "点我试试");
        break;
    }
}

static void on_bridge(bool ok, const char *reply)
{
    if (F.phase != PH_WAIT) return;
    F.phase = PH_SPEAK;
    F.ticks = 0;
    const char *text = (ok && reply && *reply)
                           ? reply
                           : "（桥接未连接）示例：已完成 42%，还需 3 小时 12 分钟。";
    ai_reply(text);
    F.speak_ticks = UI_AI_SPEAK_BASE_TICKS + (int)strlen(text) / UI_AI_SPEAK_PER_CHAR;
    if (F.speak_ticks > UI_AI_SPEAK_MAX_TICKS) F.speak_ticks = UI_AI_SPEAK_MAX_TICKS;
}

static void flow_tick(lv_timer_t *t)
{
    (void)t;
    ai_client_poll();
    F.ticks++;
    if (F.phase == PH_LISTEN && F.ticks >= UI_AI_LISTEN_TICKS) { /* simulated VAD: 1.2s of speech */
        ai_set_transcript(F.q);
        ai_listen_end();
        F.phase = PH_WAIT;
        F.ticks = 0;
        ai_client_ask(F.q, on_bridge);
    } else if (F.phase == PH_WAIT && F.ticks >= UI_AI_WAIT_TICKS) { /* safety net if the http call hangs */
        on_bridge(false, "");
    } else if (F.phase == PH_SPEAK && F.ticks >= F.speak_ticks) {
        ai_speak_end();
        F.phase = 0;
        F.ticks = 0;
    }
}

static void kv(lv_obj_t *parent, const char *key, const char *value)
{
    lv_obj_t *r = ui_row(parent, CFG.gap);
    ui_label(r, key, CFG.font_small, CFG.text_dim);
    lv_obj_t *v = ui_label(r, value, CFG.font, CFG.text);
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
}

static void settings_build(lv_obj_t *parent)
{
    kv(parent, "唤醒词", "小禾小禾");
    kv(parent, "城市", "杭州");
    kv(parent, "语音服务", ai_client_url());

    lv_obj_t *hint = ui_label(parent, "天气与时钟为演示数据；语音链路：设备只跑唤醒词，"
                                      "唤醒词前 500ms + 唤醒后到静音 2s 的音频上传 bridge 转写。",
                              CFG.font_small, CFG.text_dim);
    lv_obj_set_width(hint, lv_pct(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
}

static void settings(const ui_page_t *page)
{
    (void)page;
    ui_sheet_open("助手设置", settings_build);
}

static void build(lv_obj_t *parent)
{
    const int gap = CFG.gap;
    const int pad = CFG.pad_sm;

    lv_obj_t *row = ui_row(parent, gap);
    lv_obj_set_flex_grow(row, 1);

    /* left: weather over clock */
    lv_obj_t *left = ui_col(row, gap);
    lv_obj_set_width(left, 0);
    lv_obj_set_flex_grow(left, 1);
    lv_obj_set_height(left, lv_pct(100));
    ai_weather_build(left, gap, pad);
    ai_clock_build(left, gap, pad);

    /* right: pet + speech bubble */
    lv_obj_t *right = ui_card(row, pad);
    lv_obj_set_width(right, lv_pct(CFG.ai_pet_col_pct));
    lv_obj_set_height(right, lv_pct(100));
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(right, CFG.gap_sm, 0);

    lv_obj_t *pet_slot = lv_obj_create(right);
    lv_obj_set_width(pet_slot, lv_pct(100));
    lv_obj_set_flex_grow(pet_slot, 1);
    lv_obj_set_style_bg_opa(pet_slot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pet_slot, 0, 0);
    lv_obj_set_style_pad_all(pet_slot, 0, 0);
    lv_obj_set_scrollable(pet_slot, false);
    lv_obj_set_flex_flow(pet_slot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pet_slot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    ai_pet_build(pet_slot, on_pet_tap, NULL);

    lbl_bubble = ui_label(right, "点我试试", CFG.font_small, CFG.text);
    lv_obj_set_width(lbl_bubble, lv_pct(100));
    lv_obj_set_style_text_align(lbl_bubble, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lbl_bubble, LV_LABEL_LONG_MODE_WRAP);

    /* bottom: wake-word bar */
    lv_obj_t *bar = ui_card(parent, CFG.pad_xs);
    lv_obj_set_width(bar, lv_pct(100));
    lv_obj_set_height(bar, CFG.ai_voice_bar_h);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, CFG.gap_sm, 0);

    dot = ui_dot(bar, CFG.accent2, CFG.ai_state_dot);
    lbl_status = ui_label(bar, "", CFG.font, CFG.text);
    lv_obj_set_flex_grow(lbl_status, 1);
    lv_label_set_long_mode(lbl_status, LV_LABEL_LONG_MODE_DOTS);

    ai_set_listener(on_state);
    lv_timer_create(flow_tick, 100, NULL);
}

const ui_page_t page_ai = {
    .title = "AI 助手",
    .subtitle = "小禾小禾",
    .image = NULL,
    .build = build,
    .settings = settings,
};
