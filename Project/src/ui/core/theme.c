#include "ui/core/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hal/fs.h"
#include "ui/core/ui_params.h"

ui_cfg_t CFG;

/* ---------------------------------------------------------------- fonts --- */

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

static int ratio_px(float ratio, int dim, int min_px)
{
    int v = (int)(ratio * (float)dim);
    return v < min_px ? min_px : v;
}

/* --------------------------------------------------------------- tokens --- */

static void tokens_init(int w, int h)
{
    memset(&CFG, 0, sizeof(CFG));
    CFG.w = w;
    CFG.h = h;
    CFG.m = w < h ? w : h;
    int m = CFG.m;

    /* status bar */
    CFG.bar_h = ratio_px(UI_BAR_HEIGHT_RATIO, h, UI_BAR_HEIGHT_MIN);

    /* spacing scale */
    CFG.pad = ratio_px(UI_PAD_RATIO, m, 4);
    CFG.pad_sm = (int)(CFG.pad * UI_PAD_SM_FACTOR);
    CFG.pad_xs = (int)(CFG.pad * UI_PAD_XS_FACTOR);
    CFG.gap = ratio_px(UI_GAP_RATIO, m, 2);
    CFG.gap_sm = (int)(CFG.gap * UI_GAP_SM_FACTOR);
    CFG.gap_xs = (int)(CFG.gap * UI_GAP_XS_FACTOR);
    CFG.radius = ratio_px(UI_RADIUS_RATIO, m, 4);
    CFG.radius_sm = (int)(CFG.radius * UI_RADIUS_SM_FACTOR);
    CFG.radius_xs = (int)(CFG.radius * UI_RADIUS_XS_FACTOR);

    /* deck */
    bool portrait = w < h;
    CFG.deck_scale = (int)(256.0f * (portrait ? UI_DECK_SCALE_PORTRAIT : UI_DECK_SCALE_LANDSCAPE));
    CFG.step = (int)((float)(CFG.deck_scale * w) / 256.0f * UI_DECK_STEP_FACTOR);
    CFG.side_scale = UI_DECK_SIDE_SCALE_SCR;
    CFG.side_opa = UI_DECK_SIDE_OPA;
    CFG.zoom_ms = UI_DECK_ZOOM_IN_MS;
    CFG.anim_ms = UI_DECK_SNAP_MS;
    CFG.zoom_out_ms = CFG.anim_ms;
    CFG.strip_h = ratio_px(UI_STRIP_H_RATIO, h, UI_STRIP_MIN_H);
    CFG.strip_w = (int)(w * UI_STRIP_W_RATIO);
    CFG.strip_x = (w - CFG.strip_w) / 2;
    CFG.strip_y = h - CFG.strip_h - (int)(m * UI_STRIP_BOTTOM_RATIO);
    CFG.strip_touch_h = (int)(h * UI_STRIP_TOUCH_RATIO);
    CFG.swipe_px = (int)(w * UI_SWIPE_RATIO);
    CFG.drag_px = (int)((float)(CFG.deck_scale * w) / 256.0f * UI_DRAG_PAGE_FACTOR);
    CFG.gear_sz = ratio_px(UI_GEAR_SIZE_RATIO, h, UI_GEAR_MIN_SIZE);

    /* widgets */
    CFG.btn_h = ratio_px(UI_BTN_H_RATIO, h, 24);
    CFG.slider_h = ratio_px(UI_SLIDER_H_RATIO, h, 6);
    int bh = (int)(CFG.gap * UI_RADIUS_SM_FACTOR);
    CFG.bar_thickness = bh < UI_PROGRESS_MIN_H ? UI_PROGRESS_MIN_H : bh;
    CFG.dot = ratio_px(UI_DOT_RATIO, m, UI_DOT_MIN);

    /* glass */
    CFG.wallpaper_dim = UI_WALLPAPER_DIM_OPA;
    CFG.opa_display = UI_DISPLAY_OPA;
    CFG.opa_widget = UI_WIDGET_OPA;
    CFG.opa_border = UI_DISPLAY_BORDER_OPA;
    CFG.blur_display = UI_DISPLAY_BLUR;
    CFG.blur_widget = UI_WIDGET_BLUR;
    CFG.btn_opa_filled = UI_BTN_OPA_FILLED;
    CFG.btn_opa_subtle = UI_BTN_OPA_SUBTLE;
    CFG.btn_opa_outline = UI_BTN_OPA_OUTLINE;
    CFG.btn_opa_danger = UI_BTN_OPA_DANGER;
    CFG.btn_opa_pressed = UI_BTN_OPA_PRESSED;
    CFG.btn_border_opa = UI_BTN_BORDER_OPA;
    CFG.bar_bg_opa = UI_BAR_BG_OPA;
    CFG.card_shadow_w = (int)(m * UI_CARD_SHADOW_RATIO);
    CFG.card_shadow_y = (int)(m * UI_CARD_SHADOW_Y_RATIO);
    CFG.card_shadow_opa = UI_CARD_SHADOW_OPA;
    CFG.sheet_w_pct = UI_SHEET_W_PCT;
    CFG.sheet_h_pct = UI_SHEET_H_PCT;
    CFG.sheet_close = ratio_px(UI_SHEET_CLOSE_RATIO, h, 24);
    CFG.sheet_scrim = UI_SHEET_SCRIM_OPA;
    CFG.upload_max_bytes = UI_UPLOAD_MAX_BYTES;

    /* printer page */
    CFG.pr_device_w_pct = UI_PRINTER_DEVICE_W_PCT;
    CFG.pr_thumb = (int)(m * UI_PRINTER_THUMB_RATIO);
    CFG.pr_temp_row_h = (int)(h * UI_PRINTER_TEMP_ROW_RATIO);
    CFG.pr_shortcut_row_h = (int)(h * UI_PRINTER_SHORTCUT_ROW_RATIO);
    CFG.pr_btn_sm = (int)(h * UI_PRINTER_BTN_SM_RATIO);
    CFG.pr_btn_xs = (int)(h * UI_PRINTER_BTN_XS_RATIO);
    CFG.pr_control_btn_h = (int)(h * UI_PRINTER_CONTROL_BTN_RATIO);
    CFG.pr_device_dot = ratio_px(UI_PRINTER_DEVICE_DOT_RATIO, m, UI_DOT_MIN);

    /* ai page */
    CFG.ai_pet_col_pct = UI_AI_PET_COL_PCT;
    CFG.ai_voice_bar_h = (int)(h * UI_AI_VOICE_BAR_RATIO);
    CFG.ai_state_dot = ratio_px(UI_AI_STATE_DOT_RATIO, h, UI_DOT_MIN);
    CFG.pet_head = (int)(m * UI_AI_PET_HEAD_RATIO);
    CFG.pet_eye_w = CFG.pet_head / UI_AI_PET_EYE_W_DIV;
    CFG.pet_eye_h = CFG.pet_head / UI_AI_PET_EYE_H_DIV;
    CFG.pet_eye_dx = CFG.pet_head / UI_AI_PET_EYE_OFFSET_DIV;
    CFG.pet_eye_dy = CFG.pet_head / UI_AI_PET_EYE_Y_DIV;
    CFG.pet_mouth_w = CFG.pet_head / UI_AI_PET_MOUTH_W_DIV;
    CFG.pet_mouth_y = CFG.pet_eye_dy + UI_AI_PET_MOUTH_Y_EXTRA;
    CFG.pet_ant_w = UI_AI_PET_ANT_W;
    CFG.pet_ant_len = CFG.pet_head / UI_AI_PET_ANT_LEN_DIV;
    CFG.pet_ant_dot = CFG.pet_head / UI_AI_PET_ANT_DOT_DIV;
    CFG.pet_box = (int)((float)CFG.pet_head * UI_AI_PET_BOX_SCALE);

    /* palette */
    CFG.bg = lv_color_hex(UI_COLOR_BG);
    CFG.card_bg = lv_color_hex(UI_COLOR_CARD);
    CFG.panel_bg = lv_color_hex(UI_COLOR_PANEL);
    CFG.card_hi = lv_color_hex(UI_COLOR_CARD_HI);
    CFG.track = lv_color_hex(UI_COLOR_TRACK);
    CFG.accent = lv_color_hex(UI_COLOR_ACCENT);
    CFG.accent2 = lv_color_hex(UI_COLOR_ACCENT2);
    CFG.text = lv_color_hex(UI_COLOR_TEXT);
    CFG.text_dim = lv_color_hex(UI_COLOR_TEXT_DIM);
    CFG.danger = lv_color_hex(UI_COLOR_DANGER);
    CFG.warning = lv_color_hex(UI_COLOR_WARNING);
    CFG.glass_display = lv_color_hex(UI_COLOR_GLASS_DISPLAY);
    CFG.glass_widget = lv_color_hex(UI_COLOR_GLASS_WIDGET);
    CFG.glass_border = lv_color_hex(UI_COLOR_GLASS_BORDER);

    /* fonts */
    int px_body = ratio_px(UI_FONT_BODY_RATIO, m, UI_FONT_BODY_MIN_PX);
    int px_title = ratio_px(UI_FONT_TITLE_RATIO, m, px_body + UI_FONT_BODY_BOLD_PX);
    int px_small = ratio_px(UI_FONT_SMALL_RATIO, m, UI_FONT_MIN_PX);
    int px_num = ratio_px(UI_FONT_NUM_RATIO, m, px_body + UI_FONT_NUM_MIN_EXTRA);
    int px_big = ratio_px(UI_FONT_BIG_RATIO, m, px_num + UI_FONT_NUM_MIN_EXTRA);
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
    tokens_init(w, h);

    lv_display_t *disp = lv_display_get_default();
    lv_theme_t *th = lv_theme_default_init(disp, CFG.accent, CFG.accent2, true, CFG.font);
    lv_display_set_theme(disp, th);

    /* the screen itself stays transparent so the wallpaper on the bottom
     * layer shows through; a solid colour only lives there as a fallback */
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_opa(scr, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollable(scr, false);
}
