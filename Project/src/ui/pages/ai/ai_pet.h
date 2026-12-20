#ifndef PAGE_AI_PET_H
#define PAGE_AI_PET_H

#include "lvgl.h"
#include "ai/ai_state.h"

/* Pixel pet artwork. Each path is an optional LVGL filesystem path
 * ("A:.../pet.png"); NULL means "not configured". A missing per-state picture
 * falls back to idle, and with no idle picture the vector pet is used. */
typedef struct {
    const char *idle;
    const char *blink;
    const char *greet;
    const char *listening;
    const char *thinking;
    const char *speaking;
} ai_pet_art_t;

void ai_pet_build(lv_obj_t *parent, lv_event_cb_t on_tap, void *user_data,
                  const ai_pet_art_t *art);
void ai_pet_set_state(ai_state_t st);
/* Brief thumbs-up reaction while a tap also wakes the voice pipeline. */
void ai_pet_greet(void);
void ai_pet_deinit(void);

#endif
