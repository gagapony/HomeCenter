#ifndef PAGE_PRINTER_INTERNAL_H
#define PAGE_PRINTER_INTERNAL_H

#include "lvgl.h"

/* State shared between the printer page (printer_page.c) and its sheets
 * (printer_sheets.c). Nothing outside this folder sees it. */
typedef struct {
    lv_obj_t *lbl_state;    /* 打印中 / 已暂停 / 已取消 */
    lv_obj_t *lbl_pct;
    lv_obj_t *lbl_remain;
    lv_obj_t *lbl_layer;
    lv_obj_t *sheet_status; /* status line inside the control sheet */
    lv_obj_t *spd_btn[4];
    int speed;
} printer_ui_t;

extern printer_ui_t PR;

void printer_sheet_control_open(void);
void printer_sheet_job_open(void);
void printer_sheet_settings_open(void);

#endif
