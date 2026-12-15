#ifndef PAGE_AI_PET_H
#define PAGE_AI_PET_H

#include "lvgl.h"
#include "ai/ai_state.h"

/* Vector pet drawn with plain lvgl objects: no art assets needed, it reacts
 * to the assistant state (blink, ears up, thinking, talking). */
void ai_pet_build(lv_obj_t *parent, lv_event_cb_t on_tap, void *user_data);
void ai_pet_set_state(ai_state_t st);
void ai_pet_deinit(void);

#endif
