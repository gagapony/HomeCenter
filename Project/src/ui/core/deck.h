#ifndef UI_CORE_DECK_H
#define UI_CORE_DECK_H

#include "lvgl.h"
#include "ui/core/page.h"

/* The card deck: full screen page at rest, card view only while dragging,
 * bottom band scrubs through all pages. Owned by the ui core, not by a page. */
void ui_deck_init(const ui_page_t *const *pages, int n_pages);
void ui_deck_set_indev(lv_indev_t *indev);

/* Gesture state machine + layout, once per main loop after lv_timer_handler. */
void ui_deck_tick(void);

int ui_deck_focus(void);
int ui_deck_count(void);
void ui_deck_go(int idx);

/* 0 = focused page fullscreen, 1 = card deck view (only while dragging). */
float ui_deck_zoom(void);

#endif
