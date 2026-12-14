#ifndef PORT_INPUT_H
#define PORT_INPUT_H

#include <stdbool.h>

#include "lvgl.h"

/* Pointer/touch events come from the browser (or the selftest). */
void input_push(int x, int y, bool pressed);

/* Registers the lvgl pointer indev on the display. */
lv_indev_t *input_init(lv_display_t *disp);

#endif
