#ifndef PAGE_AI_H
#define PAGE_AI_H

#include "lvgl.h"

/* AI assistant page: weather + clock + pet + wake-word bar.
 * Loaded as the native plugin @gagapony/ai-assistant. */
/* pet_image: lvgl path ("A:.../pet.png") of the uploaded avatar, or NULL. */
void ai_page_build(lv_obj_t *parent, const char *pet_image);
void ai_page_destroy(void);

#endif
