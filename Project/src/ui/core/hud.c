#include "ui/core/hud.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "hal/input.h"
#include "hal/screen.h"
#if HOMECTL_GPU
#include "hal/drm_pace.h"
#endif
#include "ui/core/deck.h"
#include "ui/core/sheet.h"
#include "ui/core/theme.h"
#include "ui/core/ui_params.h"

#define SELFTEST_FILE "/tmp/homectl.selftest"

static uint32_t visible_frames(void)
{
#if HOMECTL_GPU
    if (screen_uses_gpu()) return drm_present_count();
#endif
    return screen_frame_count();
}

static lv_obj_t *hud_box;
static lv_obj_t *hud_label;
static bool hud_active;
static bool hud_ready;
static uint32_t fps_last_ms;
static uint32_t fps_last_frames;
static uint32_t fps_warm_until_ms;

static void hud_build(void)
{
    hud_box = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(hud_box);
    int w = (int)((float)CFG.w * UI_HUD_W_RATIO);
    int h = (int)((float)CFG.h * UI_HUD_H_RATIO);
    if (w < UI_HUD_W_MIN) w = UI_HUD_W_MIN;
    if (h < UI_HUD_H_MIN) h = UI_HUD_H_MIN;
    lv_obj_set_size(hud_box, w, h);
    lv_obj_align(hud_box, LV_ALIGN_TOP_RIGHT, -CFG.pad, CFG.bar_h + CFG.gap_xs);
    lv_obj_set_style_bg_color(hud_box, CFG.bg, 0);
    lv_obj_set_style_bg_opa(hud_box, UI_HUD_BG_OPA, 0);
    lv_obj_set_style_border_color(hud_box, CFG.accent, 0);
    lv_obj_set_style_border_width(hud_box, 1, 0);
    lv_obj_set_style_border_opa(hud_box, UI_HUD_BORDER_OPA, 0);
    lv_obj_set_style_radius(hud_box, CFG.radius_xs, 0);
    lv_obj_set_style_pad_all(hud_box, 0, 0);
    lv_obj_set_scrollable(hud_box, false);
    lv_obj_set_clickable(hud_box, false);

    hud_label = lv_label_create(hud_box);
    lv_obj_set_style_text_font(hud_label, CFG.font_small, 0);
    lv_obj_set_style_text_color(hud_label, CFG.text, 0);
    lv_label_set_text(hud_label, "FPS --");
    lv_obj_center(hud_label);
    lv_obj_set_hidden(hud_box, true);
}

static void hud_set_active(bool active)
{
    if (active == hud_active) return;

    if (active) {
        if (ui_deck_count() <= 0) {
            fprintf(stderr, "[selftest] no pages\n");
            fflush(stderr);
            return;
        }
        ui_sheet_close();
        input_set_ignore(true);
        input_reset();
        ui_deck_benchmark_set(true);
        if (!ui_deck_benchmark_active()) {
            input_set_ignore(false);
            return;
        }
        hud_active = true;
        fps_last_ms = lv_tick_get();
        fps_last_frames = visible_frames();
        /* Let the sweep settle before sampling. */
        fps_warm_until_ms = lv_tick_get() + (uint32_t)UI_HUD_UPDATE_MS;
        lv_label_set_text(hud_label, "FPS --");
        lv_obj_set_hidden(hud_box, false);
        lv_obj_move_to_index(hud_box, -1);
        fprintf(stderr, "[selftest] on\n");
        fflush(stderr);
        return;
    }

    hud_active = false;
    fps_warm_until_ms = 0;
    lv_obj_set_hidden(hud_box, true);
    ui_deck_benchmark_set(false);
    input_set_ignore(false);
    input_reset();
    fprintf(stderr, "[selftest] off\n");
    fflush(stderr);
}

static void hud_poll_cb(lv_timer_t *timer)
{
    (void)timer;

    /* A page/config reload tears down the deck and silently ends the sweep. */
    if (hud_active && !ui_deck_benchmark_active()) {
        hud_active = false;
        lv_obj_set_hidden(hud_box, true);
        input_set_ignore(false);
        input_reset();
        fprintf(stderr, "[selftest] stopped (deck reloaded)\n");
        fflush(stderr);
    }

    FILE *f = fopen(SELFTEST_FILE, "r");
    if (!f) return;

    char cmd[32] = {0};
    if (fgets(cmd, sizeof(cmd), f) == NULL) cmd[0] = 0;
    fclose(f);
    unlink(SELFTEST_FILE);

    char *p = cmd;
    while (*p && isspace((unsigned char)*p)) p++;
    char *end = p + strlen(p);
    while (end > p && isspace((unsigned char)end[-1])) end--;
    *end = 0;
#if HOMECTL_GPU
    if (screen_uses_gpu() && (!strcmp(p, "smooth") || !strcmp(p, "fast") || !strcmp(p, "raw"))) {
        drm_pace_set(!strcmp(p, "smooth") ? 2 : !strcmp(p, "fast") ? 1 : 0);
        return;
    }
#endif

    /* Manual navigation ends the sweep. Use one-based page numbers so
     * the existing bare 1/0 commands still toggle the benchmark. */
    int count = ui_deck_count();
    int target = -1;
    if (count > 0 && !strcasecmp(p, "next"))
        target = (ui_deck_focus() + 1) % count;
    else if (count > 0 && !strcasecmp(p, "prev"))
        target = (ui_deck_focus() + count - 1) % count;
    else if (!strncasecmp(p, "page ", 5)) {
        char *tail;
        long page = strtol(p + 5, &tail, 10);
        if (!*tail && page >= 1 && page <= count) target = (int)page - 1;
    }
    if (target >= 0) {
        if (hud_active) hud_set_active(false);
        ui_sheet_close();
        ui_deck_go(target);
        fprintf(stderr, "[selftest] page %d/%d\n", target + 1, count);
        return;
    }

    bool want = hud_active;
    if (*p == 0 || !strcasecmp(p, "toggle")) {
        want = !hud_active;
    } else if (!strcasecmp(p, "on") || !strcasecmp(p, "start") || !strcmp(p, "1")) {
        want = true;
    } else if (!strcasecmp(p, "off") || !strcasecmp(p, "stop") || !strcmp(p, "0")) {
        want = false;
    } else {
        fprintf(stderr, "[selftest] unknown command '%s'\n", p);
        fflush(stderr);
        return;
    }
    hud_set_active(want);
}

static void hud_fps_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!hud_active) return;

    uint32_t now = lv_tick_get();
    if (fps_warm_until_ms) {
        fps_last_ms = now;
        fps_last_frames = visible_frames();
        if ((int32_t)(now - fps_warm_until_ms) < 0) return;
        fps_warm_until_ms = 0;
        return;
    }
    uint32_t dt = now - fps_last_ms;
    if (dt < (uint32_t)UI_HUD_UPDATE_MS) return;

    uint32_t frames = visible_frames();
#if HOMECTL_GPU
    if (screen_uses_gpu()) drm_pace_report();
#endif
    float fps = (float)(frames - fps_last_frames) * 1000.0f / (float)dt;
    char text[32];
    snprintf(text, sizeof(text), "FPS %.1f", fps);
    lv_label_set_text(hud_label, text);
    fps_last_frames = frames;
    fps_last_ms = now;
    fprintf(stderr, "[selftest] fps=%.1f\n", fps);
    fflush(stderr);
}

void ui_hud_init(void)
{
    if (hud_ready) return;
    hud_ready = true;
    hud_build();
    lv_timer_create(hud_poll_cb, UI_SELFTEST_POLL_MS, NULL);
    lv_timer_create(hud_fps_cb, UI_HUD_TICK_MS, NULL);
}
