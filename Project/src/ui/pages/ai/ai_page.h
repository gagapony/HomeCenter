#ifndef PAGE_AI_H
#define PAGE_AI_H

#include "lvgl.h"

/* AI assistant page: weather + clock + pet + wake-word bar.
 * Loaded as the native plugin @gagapony/ai-assistant. */
void ai_page_build(lv_obj_t *parent);
void ai_page_destroy(void);

#endif
