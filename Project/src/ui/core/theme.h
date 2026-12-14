#ifndef UI_CORE_THEME_H
#define UI_CORE_THEME_H

#include <stdbool.h>

#include "lvgl.h"

/* Design tokens + geometry for one screen size. Every size the ui uses is
 * derived from CFG.w / CFG.h here; pages never hardcode pixels. */
typedef struct {
    int w, h;
    int bar_h; /* phone style status bar at the top */

    /* Page deck, only visible while dragging: at rest the focused page fills
     * the screen. */
    int deck_scale;   /* 256 = 100%: page size in the deck view */
    int step;         /* horizontal distance between neighbouring pages */
    int radius;
    int pad;
    int gap;
    int side_scale;   /* 256 = 100%: neighbour size relative to the deck page */
    lv_opa_t side_opa;
    int zoom_ms;      /* shrink into the deck view / grow back to fullscreen */
    int zoom_out_ms;

    /* Page strip at the bottom of the screen. */
    int strip_w, strip_h, strip_x, strip_y;
    int strip_touch_h; /* bottom band of the screen that scrubs all pages */

    /* Interaction. */
    int swipe_px; /* horizontal travel that flips one page */
    int drag_px;  /* drag travel that equals one page of movement */
    int anim_ms;

    lv_color_t bg, card_bg, panel_bg, card_hi, accent, accent2, text, text_dim;
    lv_color_t danger, warning, track;
    const lv_font_t *font, *font_title, *font_small, *font_num, *font_big;
} ui_cfg_t;

extern ui_cfg_t CFG;

/* Fills CFG from (w, h) and installs the lvgl default theme. */
void theme_init(int w, int h);

#endif
