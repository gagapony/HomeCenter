#ifndef PAGE_AI_H
#define PAGE_AI_H

#include "lvgl.h"
#include "ui/pages/ai/ai_pet.h"

/* AI assistant page: weather + clock + pet + wake-word bar.
 * Loaded as the native plugin @gagapony/ai-assistant. */
/* pet_art: optional per-state pixel art paths; NULL/empty uses the vector pet. */
void ai_page_build(lv_obj_t *parent, const ai_pet_art_t *pet_art);
void ai_page_destroy(void);

#endif
