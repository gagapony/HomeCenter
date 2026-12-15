#include "ui/pages/ai/ai_pet.h"

#include "ui/core/ui.h"
#include "ui/core/ui_params.h"

#include <string.h>

static struct {
    lv_obj_t *box;
    lv_obj_t *eyes[2];
    lv_obj_t *mouth;
    lv_obj_t *img;
    lv_timer_t *timer;
    int tick;
    ai_state_t state;
    int eye_w, eye_h;
    bool use_image;
} pet;

static void pet_apply_image(void)
{
    int dy = 0;
    switch (pet.state) {
    case AI_LISTENING:
        dy = -UI_AI_PET_IMG_LIFT_PX;
        break;
    case AI_THINKING:
        dy = UI_AI_PET_IMG_DROOP_PX;
        break;
    case AI_SPEAKING: {
        int step = pet.tick % (UI_AI_PET_MOUTH_STEPS * 2);
        if (step > UI_AI_PET_MOUTH_STEPS) step = UI_AI_PET_MOUTH_STEPS * 2 - step;
        dy = -step * UI_AI_PET_IMG_BOUNCE_PX / UI_AI_PET_MOUTH_STEPS;
        break;
    }
    case AI_IDLE:
    default:
        dy = 0;
        break;
    }
    lv_obj_set_style_translate_y(pet.img, dy, 0);
}

static void pet_tick(lv_timer_t *t)
{
    (void)t;
    pet.tick++;
    if (pet.use_image) {
        pet_apply_image();
        return;
    }
    int blink = (pet.state == AI_IDLE) &&
                (pet.tick % UI_AI_PET_BLINK_TICKS == 0 || pet.tick % UI_AI_PET_BLINK_TICKS == 1);
    int eye_h = pet.eye_h;
    int mouth_h = UI_AI_PET_FACE_H_MIN;

    switch (pet.state) {
    case AI_LISTENING: /* ears/eyes wide, small "o" mouth */
        eye_h = pet.eye_h + UI_AI_PET_EYE_GROW_PX;
        mouth_h = UI_AI_PET_FACE_H_MIN + 3;
        break;
    case AI_THINKING: /* eyes narrowed, mouth a short line */
        eye_h = pet.eye_h > UI_AI_PET_EYE_SHRINK_PX ? pet.eye_h - UI_AI_PET_EYE_SHRINK_PX : 2;
        mouth_h = UI_AI_PET_FACE_H_MIN - 1;
        break;
    case AI_SPEAKING: /* mouth opens and closes */
        mouth_h = UI_AI_PET_FACE_H_MIN + (pet.tick % UI_AI_PET_MOUTH_STEPS) * UI_AI_PET_MOUTH_STEP_PX;
        break;
    case AI_IDLE:
    default:
        if (blink) eye_h = UI_AI_PET_EYE_BLINK_PX;
        break;
    }
    for (int i = 0; i < 2; i++) {
        lv_obj_set_height(pet.eyes[i], eye_h);
        lv_obj_align(pet.eyes[i], LV_ALIGN_CENTER, i == 0 ? -CFG.pet_eye_dx : CFG.pet_eye_dx,
                     -CFG.pet_eye_dy);
    }
    lv_obj_set_height(pet.mouth, mouth_h);
    lv_obj_align(pet.mouth, LV_ALIGN_CENTER, 0, CFG.pet_mouth_y);
}

void ai_pet_set_state(ai_state_t st)
{
    pet.state = st;
    pet.tick = 1; /* apply right away on the next tick */
    if (pet.timer) pet_tick(pet.timer);
}

void ai_pet_build(lv_obj_t *parent, lv_event_cb_t on_tap, void *user_data,
                  const char *image_path)
{
    int size = CFG.pet_head;
    pet.eye_w = CFG.pet_eye_w;
    pet.eye_h = CFG.pet_eye_h;
    pet.state = AI_IDLE;
    pet.use_image = image_path && *image_path;

    lv_obj_t *box = lv_obj_create(parent);
    pet.box = box;
    lv_obj_set_size(box, CFG.pet_box, CFG.pet_box);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_clickable(box, true);
    if (on_tap) lv_obj_add_event_cb(box, on_tap, LV_EVENT_CLICKED, user_data);

    if (pet.use_image) {
        pet.img = lv_image_create(box);
        lv_obj_set_size(pet.img, CFG.pet_box, CFG.pet_box);
        lv_obj_center(pet.img);
        lv_image_set_src(pet.img, image_path);
        lv_image_set_inner_align(pet.img, LV_IMAGE_ALIGN_CONTAIN);
        lv_obj_set_clickable(pet.img, false);
        lv_obj_set_scrollable(pet.img, false);
        pet.timer = lv_timer_create(pet_tick, UI_AI_PET_TICK_MS, NULL);
        return;
    }

    /* head */
    lv_obj_t *head = lv_obj_create(box);
    lv_obj_set_size(head, size, size);
    lv_obj_set_style_radius(head, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(head, CFG.panel_bg, 0);
    lv_obj_set_style_bg_opa(head, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(head, CFG.accent, 0);
    lv_obj_set_style_border_width(head, 2, 0);
    lv_obj_set_style_pad_all(head, 0, 0);
    lv_obj_set_scrollable(head, false);
    lv_obj_set_clickable(head, false);
    lv_obj_align(head, LV_ALIGN_CENTER, 0, size / UI_AI_PET_HEAD_Y_DIV);

    /* antenna */
    lv_obj_t *ant = lv_obj_create(box);
    lv_obj_set_size(ant, CFG.pet_ant_w, CFG.pet_ant_len);
    lv_obj_set_style_bg_color(ant, CFG.accent, 0);
    lv_obj_set_style_bg_opa(ant, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ant, 0, 0);
    lv_obj_set_style_radius(ant, 1, 0);
    lv_obj_set_style_pad_all(ant, 0, 0);
    lv_obj_set_clickable(ant, false);
    lv_obj_align(ant, LV_ALIGN_CENTER, 0, -size / 2 + CFG.pet_ant_len);
    lv_obj_t *ant_dot = lv_obj_create(box);
    lv_obj_set_size(ant_dot, CFG.pet_ant_dot, CFG.pet_ant_dot);
    lv_obj_set_style_radius(ant_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ant_dot, CFG.accent2, 0);
    lv_obj_set_style_bg_opa(ant_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ant_dot, 0, 0);
    lv_obj_set_style_pad_all(ant_dot, 0, 0);
    lv_obj_set_clickable(ant_dot, false);
    lv_obj_align(ant_dot, LV_ALIGN_CENTER, 0, -size / 2);

    /* eyes (children of the head, so they stay inside the face) */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *eye = lv_obj_create(head);
        lv_obj_set_size(eye, pet.eye_w, pet.eye_h);
        lv_obj_set_style_bg_color(eye, CFG.text, 0);
        lv_obj_set_style_bg_opa(eye, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(eye, 0, 0);
        lv_obj_set_style_radius(eye, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(eye, 0, 0);
        lv_obj_set_clickable(eye, false);
        lv_obj_align(eye, LV_ALIGN_CENTER, i == 0 ? -CFG.pet_eye_dx : CFG.pet_eye_dx,
                     -CFG.pet_eye_dy);
        pet.eyes[i] = eye;
    }

    /* mouth */
    pet.mouth = lv_obj_create(head);
    lv_obj_set_size(pet.mouth, CFG.pet_mouth_w, UI_AI_PET_FACE_H_MIN);
    lv_obj_set_style_bg_color(pet.mouth, CFG.text, 0);
    lv_obj_set_style_bg_opa(pet.mouth, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pet.mouth, 0, 0);
    lv_obj_set_style_radius(pet.mouth, 4, 0);
    lv_obj_set_style_pad_all(pet.mouth, 0, 0);
    lv_obj_set_clickable(pet.mouth, false);
    lv_obj_align(pet.mouth, LV_ALIGN_CENTER, 0, CFG.pet_mouth_y);

    pet.timer = lv_timer_create(pet_tick, UI_AI_PET_TICK_MS, NULL);
}

void ai_pet_deinit(void)
{
    if (pet.timer) lv_timer_delete(pet.timer);
    memset(&pet, 0, sizeof(pet));
}
