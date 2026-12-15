#ifndef UI_CORE_GLASS_H
#define UI_CORE_GLASS_H

#include "lvgl.h"

/* Frosted glass surfaces.
 *
 * Three visual layers, each drawn on its own:
 *   background  wallpaper image (see background.c)
 *   display     status bar + page cards      -> ui_glass_surface(UI_GLASS_DISPLAY)
 *   control     widgets inside cards         -> ui_glass_surface(UI_GLASS_WIDGET)
 *
 * Every surface blurs what is already painted behind it and tints it with a
 * translucent colour, so two overlapping glass surfaces compound naturally. */
typedef enum { UI_GLASS_DISPLAY = 0, UI_GLASS_WIDGET } ui_glass_layer_t;

void ui_glass_surface(lv_obj_t *obj, ui_glass_layer_t layer, int radius);

/* Soft drop shadow for display-layer cards (width follows the deck zoom). */
void ui_glass_shadow(lv_obj_t *obj, int width);

/* Translucent fill on the control layer (accent buttons, chips, ...). */
void ui_glass_fill(lv_obj_t *obj, lv_color_t color, lv_opa_t opa, int radius);

#endif
