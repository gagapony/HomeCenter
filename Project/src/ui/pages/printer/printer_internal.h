#ifndef PAGE_PRINTER_INTERNAL_H
#define PAGE_PRINTER_INTERNAL_H

#include "lvgl.h"

#include "ai/printer_client.h"

/* State shared between the printer page (printer_page.c) and its sheets
 * (printer_sheets.c). Nothing outside this folder sees it. */
typedef struct {
    char ip[64];      /* direct LAN address, displayed in the card */
    char model[48];
    char serial[80];

    lv_obj_t *lbl_name;
    lv_obj_t *dot;
    lv_obj_t *lbl_online;
    lv_obj_t *lbl_state;
    lv_obj_t *lbl_serial;
    lv_obj_t *lbl_ip;
    lv_obj_t *lbl_file;
    lv_obj_t *lbl_pct;
    lv_obj_t *lbl_remain;
    lv_obj_t *lbl_layer;
    lv_obj_t *bar;
    lv_obj_t *lbl_nozzle_val;
    lv_obj_t *lbl_nozzle_tgt;
    lv_obj_t *lbl_bed_val;
    lv_obj_t *lbl_bed_tgt;
    lv_obj_t *lbl_ams_val;
} printer_ui_t;

extern printer_ui_t PR;

/* Helpers shared with the sheets. */
const char *printer_status_text(const char *state);

void printer_sheets_tick(void);
void printer_sheet_control_open(void);
void printer_sheet_job_open(void);
void printer_sheet_settings_open(void);

#endif
