/* AI assistant page: weather + clock on the left, pet on the right, wake-word
 * voice bar at the bottom. The page only draws ai_state; the voice pipeline
 * lives in src/ai/ai_voice.c (wake word -> record/VAD -> bridge /listen). */
#include "ui/pages/ai/ai_page.h"

#include <string.h>

#include "ai/ai_state.h"
#include "ai/ai_voice.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"
#include "ui/pages/ai/ai_pet.h"
#include "ui/pages/ai/ai_weather.h"

static lv_obj_t *lbl_status, *lbl_bubble, *dot;

static void on_pet_tap(lv_event_t *e)
{
    (void)e;
    ai_pet_greet();     /* thumbs-up reaction while the tap wakes the mic */
    ai_voice_trigger(); /* tap = software wake word */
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

void ai_page_build(lv_obj_t *parent, const ai_pet_art_t *pet_art)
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
    ai_pet_build(pet_slot, on_pet_tap, NULL, pet_art);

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
}

void ai_page_destroy(void)
{
    ai_weather_deinit();
    ai_pet_deinit();
    ai_set_listener(NULL);
    lbl_status = lbl_bubble = dot = NULL;
}
