#ifndef PAGE_AI_PET_H
#define PAGE_AI_PET_H

#include "lvgl.h"
#include "ai/ai_state.h"

/* Pet avatar: if image_path is non-empty the uploaded picture is shown
 * (cover-fit inside the pet box, reacts to state with small offsets);
 * otherwise a vector pet drawn with plain lvgl objects is used. */
void ai_pet_build(lv_obj_t *parent, lv_event_cb_t on_tap, void *user_data,
                  const char *image_path);
void ai_pet_set_state(ai_state_t st);
void ai_pet_deinit(void);

#endif
