#ifndef PAGE_AI_WEATHER_H
#define PAGE_AI_WEATHER_H

#include "lvgl.h"

/* Weather card + big clock card for the AI page.
 * Demo values until the bridge feeds real weather. */
void ai_weather_build(lv_obj_t *parent, int gap, int pad);
void ai_clock_build(lv_obj_t *parent, int gap, int pad);
void ai_weather_deinit(void);

#endif
