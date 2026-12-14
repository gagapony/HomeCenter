#include "ui/core/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hal/fs.h"

ui_cfg_t CFG;

/* --- fonts --- */

/* Any CJK ttf works; sizes follow the screen, not a fixed px value. */
static const char *const font_candidates[] = {
    NULL, /* HOMECTL_FONT */
    "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
    "assets/font.ttf",
    "font.ttf",
};

/* DroidSansFallback is CJK only: latin and digits come from montserrat. */
static const lv_font_t *latin_fallback(int px)
{
    static const int sizes[] = {14, 16, 20, 24, 28, 32};
    static const lv_font_t *const fonts[] = {
        &lv_font_montserrat_14, &lv_font_montserrat_16, &lv_font_montserrat_20,
        &lv_font_montserrat_24, &lv_font_montserrat_28, &lv_font_montserrat_32,
    };
    int best = 0;
    for (unsigned i = 1; i < sizeof(sizes) / sizeof(sizes[0]); i++)
        if (labs(sizes[i] - px) < labs(sizes[best] - px)) best = (int)i;
    return fonts[best];
}

static lv_font_t *load_font(int px)
{
    const char *env = fs_font_path();
    char lvpath[512];
    for (unsigned i = 0; i < sizeof(font_candidates) / sizeof(font_candidates[0]); i++) {
        const char *path = i == 0 ? env : font_candidates[i];
        if (!path || !*path) continue;
        if (!fs_exists(path)) continue;
        fs_lv_path(path, lvpath, sizeof(lvpath));
        lv_font_t *f = lv_tiny_ttf_create_file(lvpath, px);
        if (f) {
            f->fallback = latin_fallback(px);
            return f;
        }
    }
    return NULL;
}

/* --- geometry: ratios only, so any panel size works --- */

void ui_cfg_init(int w, int h)
{
    memset(&CFG, 0, sizeof(CFG));
    CFG.w = w;
    CFG.h = h;
    int m = w < h ? w : h;
    CFG.bar_h = (int)(h * 0.055f);
    if (CFG.bar_h < 18) CFG.bar_h = 18;

    /* At rest a page fills the whole screen; while dragging it shrinks to
     * deck_scale and neighbours slide in. Portrait panels use bigger cards. */
    bool portrait = w < h;
    CFG.deck_scale = (int)(256 * (portrait ? 0.80f : 0.62f));
    CFG.step = (int)((float)(CFG.deck_scale * w) / 256.0f * 0.78f);
    CFG.zoom_ms = 140;
    CFG.anim_ms = 300;
    CFG.zoom_out_ms = CFG.anim_ms; /* grow back while snapping home */
    CFG.radius = (int)(m * 0.035f);
    CFG.pad = (int)(m * 0.035f);
    CFG.gap = (int)(m * 0.02f);
    CFG.side_scale = 220; /* 86% */
    CFG.side_opa = 190;

    CFG.strip_h = (int)(h * 0.012f);
    if (CFG.strip_h < 4) CFG.strip_h = 4;
    CFG.strip_w = (int)(w * 0.55f);
    CFG.strip_x = (w - CFG.strip_w) / 2;
    CFG.strip_y = h - CFG.strip_h - (int)(m * 0.03f);
    CFG.strip_touch_h = (int)(h * 0.15f);

    CFG.swipe_px = (int)(w * 0.055f);
    CFG.drag_px = (int)((float)(CFG.deck_scale * w) / 256.0f * 0.9f);
    CFG.bg = lv_color_hex(0x0E1116);
    CFG.card_bg = lv_color_hex(0x1A2029);
    CFG.panel_bg = lv_color_hex(0x232B36);
    CFG.accent = lv_color_hex(0x3B82F6);
    CFG.accent2 = lv_color_hex(0x22C55E);
    CFG.text = lv_color_hex(0xE6EDF3);
    CFG.text_dim = lv_color_hex(0x8B98A9);
    CFG.card_hi = lv_color_hex(0x232C39);
    CFG.track = lv_color_hex(0x2C3644);
    CFG.danger = lv_color_hex(0xE54B4B);
    CFG.warning = lv_color_hex(0xF09A17);

    int px_body = (int)(m * 0.034f);
    int px_title = (int)(m * 0.050f);
    int px_small = (int)(m * 0.029f);
    int px_num = (int)(m * 0.0625f);
    int px_big = (int)(m * 0.095f);
    if (px_body < 12) px_body = 12;
    if (px_title < px_body + 2) px_title = px_body + 2;
    if (px_small < 10) px_small = 10;
    if (px_num < px_body + 4) px_num = px_body + 4;
    if (px_big < px_num + 4) px_big = px_num + 4;

    lv_font_t *body = load_font(px_body);
    lv_font_t *title = load_font(px_title);
    lv_font_t *small = load_font(px_small);
    lv_font_t *num = load_font(px_num);
    lv_font_t *big = load_font(px_big);
    CFG.font = body ? body : &lv_font_source_han_sans_sc_16_cjk;
    CFG.font_title = title ? title : &lv_font_source_han_sans_sc_16_cjk;
    CFG.font_small = small ? small : &lv_font_source_han_sans_sc_14_cjk;
    CFG.font_num = num ? num : &lv_font_montserrat_28;
    CFG.font_big = big ? big : &lv_font_montserrat_32;
    printf("[ui] font: %s (title %d px, body %d px)\n", title ? "truetype" : "built-in CJK subset",
           px_title, px_body);
}


void theme_init(int w, int h)
{
    ui_cfg_init(w, h);

    lv_display_t *disp = lv_display_get_default();
    lv_theme_t *th = lv_theme_default_init(disp, CFG.accent, CFG.accent2, true, CFG.font);
    lv_display_set_theme(disp, th);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, CFG.bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);
}
