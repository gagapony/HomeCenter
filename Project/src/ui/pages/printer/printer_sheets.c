/* Printer sheets: print control, job details, connection settings. */
#include "ui/pages/printer/printer_internal.h"

#include <stdint.h>

#include "ui/core/ui.h"

static const char *const SPEEDS[4] = {"静音", "标准", "运动", "狂暴"};

static void kv_row(lv_obj_t *parent, const char *key, const char *value)
{
    lv_obj_t *r = ui_row(parent, CFG.gap);
    ui_label(r, key, CFG.font_small, CFG.text_dim);
    lv_obj_t *v = ui_label(r, value, CFG.font, CFG.text);
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
}

static void refresh_sheet_status(void)
{
    if (PR.sheet_status)
        lv_label_set_text_fmt(PR.sheet_status, "状态：%s / 速度：%s",
                              lv_label_get_text(PR.lbl_state), SPEEDS[PR.speed]);
}

static void ctrl_cb(lv_event_t *e)
{
    lv_label_set_text(PR.lbl_state, lv_event_get_user_data(e));
    refresh_sheet_status();
}

static void speed_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx > 3) return;
    PR.speed = idx;
    for (int i = 0; i < 4; i++)
        if (PR.spd_btn[i])
            ui_button_set_style(PR.spd_btn[i], i == idx ? UI_BTN_FILLED : UI_BTN_OUTLINE);
    refresh_sheet_status();
}

static void control_build(lv_obj_t *parent)
{
    const int btn_h = CFG.pr_control_btn_h;
    PR.sheet_status = NULL;
    for (int i = 0; i < 4; i++) PR.spd_btn[i] = NULL;

    PR.sheet_status = ui_label(parent, "", CFG.font, CFG.text);
    refresh_sheet_status();

    lv_obj_t *r1 = ui_row(parent, CFG.gap);
    ui_button_ex(r1, "暂停", UI_BTN_OUTLINE, UI_BTN_GROW, btn_h, ctrl_cb, (void *)"已暂停");
    ui_button_ex(r1, "继续", UI_BTN_OUTLINE, UI_BTN_GROW, btn_h, ctrl_cb, (void *)"打印中");
    ui_button_ex(r1, "取消", UI_BTN_DANGER, UI_BTN_GROW, btn_h, ctrl_cb, (void *)"已取消");

    ui_label(parent, "打印速度", CFG.font_small, CFG.text_dim);
    lv_obj_t *r2 = ui_row(parent, CFG.gap);
    for (int i = 0; i < 4; i++)
        PR.spd_btn[i] = ui_button_ex(r2, SPEEDS[i],
                                     i == PR.speed ? UI_BTN_FILLED : UI_BTN_OUTLINE,
                                     UI_BTN_GROW, btn_h, speed_cb, (void *)(intptr_t)i);

    ui_label(parent, "XYZ 与温度控制、风扇、耗材在接入打印机后补齐。", CFG.font_small,
             CFG.text_dim);
}

static void job_build(lv_obj_t *parent)
{
    kv_row(parent, "文件", "benchy_v2.3mf");
    kv_row(parent, "进度", "42%");
    kv_row(parent, "剩余", "3h 12m");
    kv_row(parent, "层", "84 / 210");
    kv_row(parent, "耗材", "PLA 灰");
    kv_row(parent, "喷嘴 / 热床", "210 / 60 °C");
}

static void settings_build(lv_obj_t *parent)
{
    kv_row(parent, "局域网地址", "192.168.31.88:8883");
    kv_row(parent, "序列号", "01P00A1234567890");
    kv_row(parent, "机型", "X1 Carbon");
    kv_row(parent, "固件", "01.08.00.00");
}

void printer_sheet_control_open(void) { ui_sheet_open("打印控制", control_build); }
void printer_sheet_job_open(void) { ui_sheet_open("打印参数", job_build); }
void printer_sheet_settings_open(void) { ui_sheet_open("打印机设置", settings_build); }
