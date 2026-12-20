#ifndef UI_CORE_THEME_H
#define UI_CORE_THEME_H

#include <stdbool.h>

#include "lvgl.h"

/* Runtime tokens: every pixel value, opacity, blur radius and colour the UI
 * uses, derived from the ratios in ui_params.h for the current screen size.
 * Code reads CFG.* and never invents its own numbers. */
typedef struct {
    int w, h, m; /* screen size and m = min(w, h) */

    /* chrome */
    int bar_h;

    /* spacing scale */
    int pad, pad_sm, pad_xs;
    int gap, gap_sm, gap_xs;
    int radius, radius_sm, radius_xs;

    /* deck */
    int deck_scale; /* 1/256 */
    int step;
    int side_scale; /* 1/256 */
    lv_opa_t side_opa;
    int zoom_ms, anim_ms, zoom_out_ms;
    int strip_w, strip_h, strip_x, strip_y, strip_touch_h;
    int swipe_px, drag_px;

    /* widgets */
    int btn_h, slider_h, bar_thickness, dot;

    /* glass: layers 2 (display) and 3 (control) */
    lv_opa_t opa_display, opa_widget, opa_border;
    int blur_display, blur_widget;
    lv_opa_t wallpaper_dim;
    lv_opa_t btn_opa_filled, btn_opa_subtle, btn_opa_outline, btn_opa_danger;
    lv_opa_t btn_opa_pressed, btn_border_opa;
    lv_opa_t bar_bg_opa;
    int card_shadow_w, card_shadow_y;
    lv_opa_t card_shadow_opa;
    int sheet_w_pct, sheet_h_pct, sheet_close;
    lv_opa_t sheet_scrim;
    int upload_max_bytes;

    /* page tokens */
    int pr_device_w_pct, pr_thumb, pr_temp_row_h, pr_shortcut_row_h;
    int pr_camera_w, pr_camera_h;
    int pr_btn_sm, pr_btn_xs, pr_control_btn_h, pr_device_dot;
    int ai_pet_col_pct, ai_voice_bar_h, ai_state_dot;
    int pet_head, pet_eye_w, pet_eye_h, pet_eye_dx, pet_eye_dy, pet_mouth_w, pet_mouth_y;
    int pet_ant_w, pet_ant_len, pet_ant_dot, pet_box;

    /* home device grid */
    int home_tile_w_pct, home_tile_h, home_switch_w, home_switch_h;

    /* colours */
    lv_color_t bg, card_bg, panel_bg, card_hi, track;
    lv_color_t accent, accent2, text, text_dim, danger, warning;
    lv_color_t glass_display, glass_widget, glass_border;

    /* fonts */
    const lv_font_t *font, *font_title, *font_small, *font_num, *font_big;

    /* appended after the original ABI fields so old native plugins still line
     * up; new light-card tokens live here. */
    int home_light_w_pct, home_light_h, home_light_slider_h;
    int home_light_value_w;
    lv_opa_t home_light_on_border_opa;
    int glow_w;             /* accent glow radius for primary controls */
    lv_opa_t glow_opa;      /* accent glow opacity */

    /* card-style controls (appended to keep the plugin ABI stable) */
    int home_orb, icon_well;
    int pr_dpad_size, pr_dpad_btn;
    lv_opa_t card_active_opa, card_active_border_opa;
} ui_cfg_t;

extern ui_cfg_t CFG;

/* Fills CFG from (w, h) using ui_params.h and installs the lvgl theme. */
void theme_init(int w, int h);

#endif
