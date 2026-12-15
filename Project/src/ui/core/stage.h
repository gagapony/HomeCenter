#ifndef UI_CORE_STAGE_H
#define UI_CORE_STAGE_H

#define UI_STAGE_MAX_PAGES 16

#include "lvgl.h"
#include "ui/core/page.h"

/* Left navigation sidebar + one page area on the right. Replaces the old
 * swipe deck: picking a page is an explicit tap in the sidebar, the chosen
 * page fills the glass stage card below the status bar. */
void ui_stage_init(const ui_page_t *const *pages, int n_pages);
void ui_stage_teardown(void);

void ui_stage_select(int idx);
int ui_stage_current(void);
int ui_stage_count(void);

/* Screen coordinates of a sidebar item's centre (used by the selftest to tap
 * it like a user would). */
void ui_stage_item_center(int idx, int *x, int *y);

#endif
