#ifndef UI_CORE_WIDGETS_H
#define UI_CORE_WIDGETS_H

#include <stdbool.h>

#include "lvgl.h"
#include "ui/core/theme.h"

/* Shared widgets. Everything a page needs to draw its body lives here; none of
 * it knows about pages, pages of each other. */
/* Small helpers shared by page builders. */
lv_obj_t *ui_panel(lv_obj_t *parent);
/* Card sitting on a page: elevated background + padding. */
lv_obj_t *ui_card(lv_obj_t *parent, int pad);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color);
lv_obj_t *ui_slider(lv_obj_t *parent, int value, lv_event_cb_t cb, void *user_data);
lv_obj_t *ui_switch(lv_obj_t *parent, bool on, lv_event_cb_t cb, void *user_data);

/* Layout helpers: transparent flex row / column with a gap. */
lv_obj_t *ui_row(lv_obj_t *parent, int gap);
lv_obj_t *ui_col(lv_obj_t *parent, int gap);

typedef enum {
    UI_BTN_FILLED = 0, /* accent background */
    UI_BTN_OUTLINE,    /* transparent + border */
    UI_BTN_SUBTLE,     /* raised card background */
    UI_BTN_DANGER,     /* red background */
} ui_btn_style_t;

/* Width shorthands for ui_button_ex. */
#define UI_BTN_GROW 0  /* grow to fill the row */
#define UI_BTN_FIT (-1) /* fit the text */
#define UI_BTN_FULL (-2) /* 100% of the parent (column layouts) */

lv_obj_t *ui_button_ex(lv_obj_t *parent, const char *text, ui_btn_style_t style, int w, int h,
                       lv_event_cb_t cb, void *user_data);
void ui_button_set_style(lv_obj_t *btn, ui_btn_style_t style);

/* Rounded card button with a symbol on top and a caption below (shortcut row). */
lv_obj_t *ui_icon_button(lv_obj_t *parent, const char *icon, const char *caption,
                         lv_event_cb_t cb, void *user_data);

lv_obj_t *ui_bar(lv_obj_t *parent, int value);
lv_obj_t *ui_dot(lv_obj_t *parent, lv_color_t color, int size);


/* True while the current touch started on a button/slider/switch: the deck
 * must not steal that gesture for page swiping or the bottom scrub band. */
bool ui_input_claimed(void);

#endif
