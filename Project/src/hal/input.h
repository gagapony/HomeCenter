#ifndef PORT_INPUT_H
#define PORT_INPUT_H

#include <stdbool.h>

#include "lvgl.h"

/* Pointer/touch events come from the browser (or the selftest), in logical UI
 * coordinates.  input_push maps them to the panel's native orientation for
 * the GPU/DRM display before handing them to LVGL. */
void input_push(int x, int y, bool pressed);

/* Drop all pointer events (used while a deterministic benchmark owns the UI). */
void input_set_ignore(bool ignore);
/* Discard queued events and release the current pointer state. */
void input_reset(void);
/* UI thread only. Process a bounded batch before painting, exposing each
 * edge to the gesture recognizer. Idle waits end early on incoming input. */
bool input_dispatch(void (*after_sample)(void));
void input_wait(unsigned timeout_us);

/* Registers the lvgl pointer indev on the display. */
lv_indev_t *input_init(lv_display_t *disp);

#endif
