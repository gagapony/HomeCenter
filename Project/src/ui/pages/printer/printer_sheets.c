/* Printer sheets: job details, connection info and the direct LAN controls.
 * MQTT/TLS, FTPS and the access code belong to the bridge; the UI queues
 * commands via printer_client and renders the bridge snapshot. */
#include "ui/pages/printer/printer_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ai/printer_client.h"
#include "ui/core/ui.h"

static const float step_mm[] = {0.1f, 1.0f, 10.0f};

typedef struct {
    bool open;
    int step_idx;
    int fan_count;
    int temp_count;
    lv_obj_t *status;
    lv_obj_t *last;
    lv_obj_t *hint;
    lv_obj_t *nozzle_val;
    lv_obj_t *bed_val;
    lv_obj_t *pause, *stop, *home, *calib;
    lv_obj_t *speed[4];
    lv_obj_t *step[3];
    lv_obj_t *move[6];
    lv_obj_t *extrude[2];
    lv_obj_t *temp[16];
    lv_obj_t *fan_val[3];
    lv_obj_t *fan[15];
    lv_obj_t *light;
    bool light_pending;
    bool light_target;
    uint32_t light_at;
} control_ui_t;

static control_ui_t C;

static void kv_row(lv_obj_t *parent, const char *key, const char *value)
{
    lv_obj_t *r = ui_row(parent, CFG.gap);
    ui_label(r, key, CFG.font_small, CFG.text_dim);
    lv_obj_t *v = ui_label(r, value && *value ? value : "—", CFG.font, CFG.text);
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
}

static void set_label(lv_obj_t *label, const char *text)
{
    if (label) lv_label_set_text(label, text);
}

static void set_enabled(lv_obj_t *obj, bool enabled)
{
    if (!obj) return;
    if (enabled) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else lv_obj_add_state(obj, LV_STATE_DISABLED);
}

static void set_button_text(lv_obj_t *button, const char *text)
{
    if (!button) return;
    lv_obj_t *label = lv_obj_get_child(button, 0);
    if (label) lv_label_set_text(label, text);
}

static lv_obj_t *ctl_button(lv_obj_t *parent, const char *text, ui_btn_style_t style,
                            lv_event_cb_t cb, void *user, int width)
{
    lv_obj_t *b = ui_button_ex(parent, text, style, width, CFG.pr_btn_sm, cb, user);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    return b;
}

static void send_cmd(const char *json)
{
    if (!C.open) return;
    bool ok = printer_client_command(json);
    set_label(C.last, ok ? "已发送" : "发送失败");
}

static const char *result_text(const char *result)
{
    if (!result || !*result) return "—";
    if (!strcmp(result, "pending")) return "等待确认";
    if (!strcmp(result, "success")) return "成功";
    if (!strcmp(result, "timeout")) return "超时";
    if (!strcmp(result, "fail") || !strcmp(result, "failed")) return "失败";
    if (!strcmp(result, "not_sent")) return "未发送";
    return result;
}

static const char *speed_text(int level)
{
    switch (level) {
    case 1: return "静音";
    case 2: return "标准";
    case 3: return "运动";
    case 4: return "狂暴";
    default: return "—";
    }
}

static bool model_has_chamber(const char *model)
{
    if (!model) return false;
    return !strcasecmp(model, "X1C") || !strcasecmp(model, "X1E") ||
           !strncasecmp(model, "H2", 2);
}

static void update_step_styles(void)
{
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = C.step[i];
        if (!b) continue;
        bool selected = i == C.step_idx;
        lv_obj_t *label = lv_obj_get_child(b, 0);
        lv_obj_set_style_radius(b, CFG.radius_xs - CFG.gap_xs, 0);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_bg_color(b, selected
                                      ? lv_color_mix(CFG.accent, CFG.glass_widget, 96)
                                      : CFG.glass_widget,
                                  0);
        lv_obj_set_style_bg_opa(b, selected ? CFG.card_active_opa : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        if (label)
            lv_obj_set_style_text_color(label, selected ? CFG.text : CFG.text_dim, 0);
    }
}

/* ------------------------------------------------------------------ job --- */

static void make_scrollable(lv_obj_t *parent)
{
    lv_obj_set_scrollable(parent, true);
    lv_obj_set_scroll_dir(parent, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_AUTO);
}

static void job_build(lv_obj_t *parent)
{
    make_scrollable(parent);
    printer_state_t st;
    bool have = printer_client_snapshot(&st);
    if (!have) {
        kv_row(parent, "状态", "连接中");
        return;
    }
    kv_row(parent, "状态", st.online ? printer_status_text(st.state) : "离线");
    kv_row(parent, "文件", st.job);
    char buf[64];
    snprintf(buf, sizeof(buf), "%d%%", st.progress);
    kv_row(parent, "进度", buf);
    if (st.remaining >= 60)
        snprintf(buf, sizeof(buf), "%d 小时 %d 分钟", st.remaining / 60, st.remaining % 60);
    else if (st.remaining >= 0)
        snprintf(buf, sizeof(buf), "%d 分钟", st.remaining);
    else
        snprintf(buf, sizeof(buf), "—");
    kv_row(parent, "剩余", buf);
    snprintf(buf, sizeof(buf), "%d / %d", st.layer, st.layers);
    kv_row(parent, "层", buf);
    snprintf(buf, sizeof(buf), "%d", st.plate);
    kv_row(parent, "打印盘", st.plate > 0 ? buf : "—");
    kv_row(parent, "耗材", st.filament);
    kv_row(parent, "速度", speed_text(st.speed));
    snprintf(buf, sizeof(buf), "%d°C / %d°C", st.nozzle, st.nozzle_target);
    kv_row(parent, "喷头", buf);
    snprintf(buf, sizeof(buf), "%d°C / %d°C", st.bed, st.bed_target);
    kv_row(parent, "热床", buf);
    snprintf(buf, sizeof(buf), "%d°C", st.ams_temp);
    kv_row(parent, "AMS", st.ams_temp > 0 ? buf : "—");
    kv_row(parent, "错误码", st.print_error ? "有" : "无");
}

static void settings_build(lv_obj_t *parent)
{
    make_scrollable(parent);
    printer_state_t st;
    bool have = printer_client_snapshot(&st);
    const char *ip = have && st.ip[0] ? st.ip : PR.ip;
    const char *serial = have && st.serial[0] ? st.serial : PR.serial;
    const char *model = have && st.model[0] ? st.model : PR.model;
    kv_row(parent, "连接方式", "局域网直连");
    kv_row(parent, "局域网地址", ip);
    kv_row(parent, "序列号", serial);
    kv_row(parent, "机型", model);
    kv_row(parent, "状态", printer_client_online() ? "在线" : "离线");
    kv_row(parent, "访问码", "保存在本地 config/printer.json（不进入 Git）");
    kv_row(parent, "控制前提", "打印机需开启 LAN Only + 开发者模式");
    kv_row(parent, "状态来源", "MQTT/TLS 8883");
    kv_row(parent, "3D 预览", "FTPS 990 / Metadata/plate_N.png");
    kv_row(parent, "相机", "TLS 6000");
}

/* --------------------------------------------------------------- control --- */

static void control_closed(void *user_data)
{
    (void)user_data;
    memset(&C, 0, sizeof(C));
}

static void on_pause(lv_event_t *e)
{
    (void)e;
    printer_state_t st;
    if (!printer_client_snapshot(&st) || !st.online) return;
    if (st.can_resume) send_cmd("{\"action\":\"resume\"}");
    else if (st.can_pause) send_cmd("{\"action\":\"pause\"}");
}

static void on_stop(lv_event_t *e)
{
    (void)e;
    send_cmd("{\"action\":\"stop\"}");
}

static void on_home(lv_event_t *e)
{
    (void)e;
    send_cmd("{\"action\":\"home\"}");
}

static void on_calibrate(lv_event_t *e)
{
    (void)e;
    send_cmd("{\"action\":\"calibrate\"}");
}

static void on_speed(lv_event_t *e)
{
    int level = (int)(intptr_t)lv_event_get_user_data(e);
    char json[96];
    snprintf(json, sizeof(json), "{\"action\":\"speed\",\"value\":%d}", level);
    send_cmd(json);
}

static void on_step(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    C.step_idx = idx;
    update_step_styles();
    set_label(C.last, "移动步长已切换");
}

static void on_move(lv_event_t *e)
{
    int packed = (int)(intptr_t)lv_event_get_user_data(e);
    static const char axes[] = "XYZ";
    int axis = packed >> 4;
    if (axis < 0 || axis > 2) return;
    int dir = (packed & 1) ? 1 : -1;
    float value = step_mm[C.step_idx] * (float)dir;
    char json[128];
    snprintf(json, sizeof(json), "{\"action\":\"move\",\"axis\":\"%c\",\"value\":%.1f}",
             axes[axis], value);
    send_cmd(json);
}

static void on_extrude(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    char json[96];
    snprintf(json, sizeof(json), "{\"action\":\"extrude\",\"value\":%d}", dir * 10);
    send_cmd(json);
}

static void on_temp_preset(lv_event_t *e)
{
    int packed = (int)(intptr_t)lv_event_get_user_data(e);
    int target = (packed >> 16) & 1;
    int value = packed & 0xffff;
    char json[128];
    snprintf(json, sizeof(json),
             "{\"action\":\"temp\",\"target\":\"%s\",\"value\":%d}",
             target ? "bed" : "nozzle", value);
    send_cmd(json);
}

static void on_temp_adj(lv_event_t *e)
{
    int packed = (int)(intptr_t)lv_event_get_user_data(e);
    int target = (packed >> 4) & 1;
    int dir = (packed & 1) ? 1 : -1;
    printer_state_t st;
    if (!printer_client_snapshot(&st) || !st.online) return;
    int value = (target ? st.bed_target : st.nozzle_target) + dir * 5;
    int max = target ? (model_has_chamber(PR.model) ? 120 : 100) : 300;
    if (value < 0) value = 0;
    if (value > max) value = max;
    char json[128];
    snprintf(json, sizeof(json),
             "{\"action\":\"temp\",\"target\":\"%s\",\"value\":%d}",
             target ? "bed" : "nozzle", value);
    send_cmd(json);
}

static void on_fan(lv_event_t *e)
{
    int packed = (int)(intptr_t)lv_event_get_user_data(e);
    int fan = (packed >> 8) & 0xff;
    int pct = packed & 0xff;
    char json[128];
    snprintf(json, sizeof(json),
             "{\"action\":\"fan\",\"id\":%d,\"value\":%d}", fan, pct);
    send_cmd(json);
}

static void on_light(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    C.light_pending = true;
    C.light_target = on;
    C.light_at = lv_tick_get();
    send_cmd(on ? "{\"action\":\"light\",\"value\":true}"
                : "{\"action\":\"light\",\"value\":false}");
}

/* One key of the wheel. Direction keys are glyph-only at rest so the face
 * reads as one surface; only a press brings up a faint neutral disc. */
static lv_obj_t *dpad_key(lv_obj_t *parent, const char *text, bool home,
                          lv_event_cb_t cb, void *user)
{
    int side = CFG.pr_dpad_btn + (home ? CFG.gap_sm : 0);
    lv_obj_t *b = ui_button_ex(parent, text, home ? UI_BTN_FILLED : UI_BTN_SUBTLE,
                               side, side, cb, user);
    lv_obj_t *label = lv_obj_get_child(b, 0);

    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(b, 0, 0);
    lv_obj_set_style_pad_ver(b, 0, 0);
    lv_obj_set_style_outline_width(b, 0, 0);
    lv_obj_set_style_shadow_spread(b, 0, 0);
    lv_obj_set_style_shadow_offset_x(b, 0, 0);
    if (label) {
        lv_obj_set_style_text_font(label, CFG.font, 0);
        lv_obj_set_style_text_color(label, CFG.text, 0);
        lv_obj_set_style_text_color(label, CFG.text, LV_STATE_PRESSED);
        lv_obj_center(label);
    }

    if (!home) {
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_blur_backdrop(b, false, 0);
        lv_obj_set_style_blur_radius(b, 0, 0);

        lv_obj_set_style_bg_color(b, CFG.text, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, CFG.btn_border_opa, LV_STATE_PRESSED);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_NONE, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(b, 0, LV_STATE_PRESSED);
        lv_obj_set_style_shadow_width(b, 0, LV_STATE_PRESSED);
    }
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    return b;
}

/* A centered row inside the round base. ui_row is start-aligned by default,
 * and the three-key middle row has to stay inside CFG.pr_dpad_size. */
static lv_obj_t *dpad_row(lv_obj_t *pad)
{
    lv_obj_t *row = ui_row(pad, CFG.gap_xs);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return row;
}

/* Column card with the standard internal rhythm and an optional heading. */
static lv_obj_t *card_section(lv_obj_t *parent, const char *title)
{
    lv_obj_t *card = ui_card(parent, CFG.pad_sm);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, CFG.gap_sm, 0);
    if (title) ui_label(card, title, CFG.font, CFG.text);
    return card;
}

static lv_obj_t *temp_row(lv_obj_t *parent, const char *name, int target)
{
    lv_obj_t *row = ui_row(parent, CFG.gap_sm);
    ui_label(row, name, CFG.font, CFG.text);
    lv_obj_t *value = ui_label(row, "—", CFG.font_num, CFG.text);
    lv_obj_set_flex_grow(value, 1);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *minus = ctl_button(row, "-", UI_BTN_OUTLINE, on_temp_adj,
                                 (void *)(intptr_t)((target << 4) | 0), CFG.pr_btn_sm);
    lv_obj_t *plus = ctl_button(row, "+", UI_BTN_OUTLINE, on_temp_adj,
                                (void *)(intptr_t)((target << 4) | 1), CFG.pr_btn_sm);
    C.temp[C.temp_count++] = minus;
    C.temp[C.temp_count++] = plus;
    return value;
}

static void temp_presets(lv_obj_t *parent, int target, const int *values, int count)
{
    lv_obj_t *row = ui_row(parent, CFG.gap_sm);
    for (int i = 0; i < count; i++) {
        char label[16];
        snprintf(label, sizeof(label), "%d", values[i]);
        lv_obj_t *b = ctl_button(row, label, UI_BTN_SUBTLE, on_temp_preset,
                                 (void *)(intptr_t)((target << 16) | values[i]), UI_BTN_GROW);
        C.temp[C.temp_count++] = b;
    }
}

static void fan_controls(lv_obj_t *parent, int fan, const char *name)
{
    lv_obj_t *head = ui_row(parent, CFG.gap);
    ui_label(head, name, CFG.font, CFG.text);
    C.fan_val[fan] = ui_label(head, "—", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(C.fan_val[fan], 1);
    lv_obj_set_style_text_align(C.fan_val[fan], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *row = ui_row(parent, CFG.gap_sm);
    static const int pcts[] = {0, 25, 50, 75, 100};
    for (int i = 0; i < 5; i++) {
        char label[16];
        snprintf(label, sizeof(label), "%d%%", pcts[i]);
        C.fan[fan * 5 + i] = ctl_button(row, label, UI_BTN_SUBTLE, on_fan,
                                        (void *)(intptr_t)(((fan + 1) << 8) | pcts[i]),
                                        UI_BTN_GROW);
    }
}

/* The main gesture surface: a round glass wheel with four direction keys,
 * a central OK (home) key, the step selector and the Z / extrude controls. */
static void remote_card_build(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card(parent, CFG.pad_sm);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, CFG.gap_sm, 0);

    lv_obj_t *head = ui_row(card, CFG.gap_sm);
    lv_obj_t *title = ui_label(head, "移动遥控器", CFG.font, CFG.text);
    lv_obj_set_flex_grow(title, 1);
    ui_label(head, "步长点动", CFG.font_small, CFG.text_dim);

    lv_obj_t *body = ui_row(card, CFG.gap);
    lv_obj_t *dcol = ui_col(body, CFG.gap_xs);
    lv_obj_set_width(dcol, CFG.pr_dpad_size);
    lv_obj_set_flex_align(dcol, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *pad = ui_card(dcol, CFG.gap_xs);
    lv_obj_set_size(pad, CFG.pr_dpad_size, CFG.pr_dpad_size);
    lv_obj_set_style_radius(pad, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_flex_flow(pad, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pad, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(pad, CFG.gap_xs, 0);
    lv_obj_set_clickable(pad, false);
    lv_obj_set_style_bg_color(pad, CFG.glass_widget, 0);
    lv_obj_set_style_bg_grad_dir(pad, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_opa(pad, CFG.btn_opa_filled, 0);
    lv_obj_set_style_border_color(pad, CFG.glass_border, 0);
    lv_obj_set_style_border_width(pad, 1, 0);
    lv_obj_set_style_border_opa(pad, CFG.btn_border_opa, 0);
    lv_obj_set_style_shadow_color(pad, CFG.bg, 0);
    lv_obj_set_style_shadow_width(pad, CFG.glow_w, 0);
    lv_obj_set_style_shadow_opa(pad, CFG.card_shadow_opa / 3, 0);
    lv_obj_set_style_shadow_spread(pad, 0, 0);
    lv_obj_set_style_shadow_offset_x(pad, 0, 0);
    lv_obj_set_style_shadow_offset_y(pad, CFG.gap_xs / 2, 0);

    /* Fixed C.move order: [X-, X+, Y-, Y+, Z-, Z+]. */
    lv_obj_t *row = dpad_row(pad);
    C.move[3] = dpad_key(row, LV_SYMBOL_UP, false, on_move,
                         (void *)(intptr_t)((1 << 4) | 1));
    row = dpad_row(pad);
    C.move[0] = dpad_key(row, LV_SYMBOL_LEFT, false, on_move,
                         (void *)(intptr_t)((0 << 4) | 0));
    C.home = dpad_key(row, "OK", true, on_home, NULL);
    C.move[1] = dpad_key(row, LV_SYMBOL_RIGHT, false, on_move,
                         (void *)(intptr_t)((0 << 4) | 1));
    row = dpad_row(pad);
    C.move[2] = dpad_key(row, LV_SYMBOL_DOWN, false, on_move,
                         (void *)(intptr_t)((1 << 4) | 0));

    lv_obj_t *ok_hint = ui_label(dcol, "OK 回零", CFG.font_small, CFG.text_dim);
    lv_obj_set_width(ok_hint, lv_pct(100));
    lv_obj_set_style_text_align(ok_hint, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *side = ui_col(body, CFG.gap_sm);
    lv_obj_set_width(side, 0);
    lv_obj_set_flex_grow(side, 1);

    lv_obj_t *groups = ui_row(side, CFG.gap_sm);

    lv_obj_t *step_col = ui_col(groups, CFG.gap_xs);
    lv_obj_set_width(step_col, 0);
    lv_obj_set_flex_grow(step_col, 2);
    ui_label(step_col, "步长", CFG.font_small, CFG.text_dim);
    lv_obj_t *seg = lv_obj_create(step_col);
    lv_obj_remove_style_all(seg);
    lv_obj_set_width(seg, lv_pct(100));
    lv_obj_set_height(seg, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(seg, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(seg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(seg, CFG.gap_xs, 0);
    lv_obj_set_style_pad_column(seg, CFG.gap_xs, 0);
    lv_obj_set_style_radius(seg, CFG.radius_xs, 0);
    lv_obj_set_style_bg_color(seg, CFG.bg, 0);
    lv_obj_set_style_bg_opa(seg, CFG.btn_opa_outline, 0);
    lv_obj_set_style_border_color(seg, CFG.glass_border, 0);
    lv_obj_set_style_border_width(seg, 1, 0);
    lv_obj_set_style_border_opa(seg, CFG.btn_border_opa, 0);
    lv_obj_set_scrollable(seg, false);
    lv_obj_set_clickable(seg, false);
    row = seg;
    for (int i = 0; i < 3; i++) {
        char label[16];
        snprintf(label, sizeof(label), "%.1f mm", step_mm[i]);
        C.step[i] = ctl_button(row, label, UI_BTN_OUTLINE, on_step,
                               (void *)(intptr_t)i, UI_BTN_GROW);
    }

    lv_obj_t *z_col = ui_col(groups, CFG.gap_xs);
    lv_obj_set_width(z_col, 0);
    lv_obj_set_flex_grow(z_col, 1);
    ui_label(z_col, "Z 轴", CFG.font_small, CFG.text_dim);
    row = ui_row(z_col, CFG.gap_xs);
    C.move[4] = ctl_button(row, "Z-", UI_BTN_OUTLINE, on_move,
                           (void *)(intptr_t)((2 << 4) | 0), UI_BTN_GROW);
    C.move[5] = ctl_button(row, "Z+", UI_BTN_OUTLINE, on_move,
                           (void *)(intptr_t)((2 << 4) | 1), UI_BTN_GROW);

    ui_label(side, "挤出", CFG.font_small, CFG.text_dim);
    row = ui_row(side, CFG.gap_sm);
    C.extrude[0] = ctl_button(row, "退料 10 mm", UI_BTN_OUTLINE, on_extrude,
                              (void *)(intptr_t)-1, UI_BTN_GROW);
    C.extrude[1] = ctl_button(row, "进料 10 mm", UI_BTN_SUBTLE, on_extrude,
                              (void *)(intptr_t)1, UI_BTN_GROW);
}

static void quick_card_build(lv_obj_t *parent)
{
    lv_obj_t *card = card_section(parent, "快速操作");
    lv_obj_t *row = ui_row(card, CFG.gap_sm);
    C.pause = ctl_button(row, "暂停", UI_BTN_SUBTLE, on_pause, NULL, UI_BTN_GROW);
    C.stop = ctl_button(row, "停止", UI_BTN_DANGER, on_stop, NULL, UI_BTN_GROW);
    C.calib = ctl_button(row, "自动调平", UI_BTN_OUTLINE, on_calibrate, NULL, UI_BTN_GROW);

    row = ui_row(card, CFG.gap_sm);
    lv_obj_t *light_name = ui_label(row, "打印仓灯", CFG.font, CFG.text);
    lv_obj_set_flex_grow(light_name, 1);
    C.light = ui_switch(row, false, on_light, NULL);
    lv_obj_set_size(C.light, CFG.home_switch_w, CFG.home_switch_h);
    lv_obj_set_style_opa(C.light, LV_OPA_40, LV_STATE_DISABLED);

    ui_label(card, "打印速度", CFG.font_small, CFG.text_dim);
    row = ui_row(card, CFG.gap_sm);
    static const char *speed_names[] = {"静音", "标准", "运动", "狂暴"};
    for (int i = 0; i < 4; i++)
        C.speed[i] = ctl_button(row, speed_names[i], UI_BTN_SUBTLE, on_speed,
                                (void *)(intptr_t)(i + 1), UI_BTN_GROW);
}

static void temp_card_build(lv_obj_t *parent)
{
    lv_obj_t *card = card_section(parent, "温度");
    ui_label(card, "当前 / 目标（°C）", CFG.font_small, CFG.text_dim);
    C.nozzle_val = temp_row(card, "喷头", 0);
    static const int nozzle_presets[] = {180, 200, 220, 240};
    temp_presets(card, 0, nozzle_presets, 4);
    C.bed_val = temp_row(card, "热床", 1);
    static const int bed_presets[] = {40, 60, 80, 100};
    temp_presets(card, 1, bed_presets, 4);
}

static void fan_card_build(lv_obj_t *parent)
{
    lv_obj_t *card = card_section(parent, "风扇");
    static const char *fan_names[] = {"模型风扇", "辅助风扇", "机箱风扇"};
    for (int i = 0; i < C.fan_count; i++) fan_controls(card, i, fan_names[i]);
}

static void control_build(lv_obj_t *parent)
{
    memset(&C, 0, sizeof(C));
    C.open = true;
    C.step_idx = 0;
    C.fan_count = model_has_chamber(PR.model) ? 3 : 1;
    ui_sheet_set_close_cb(control_closed, NULL);
    make_scrollable(parent);

    lv_obj_t *row = ui_row(parent, CFG.gap);
    ui_label(row, "当前状态", CFG.font_small, CFG.text_dim);
    C.status = ui_label(row, "—", CFG.font, CFG.text);
    lv_obj_set_flex_grow(C.status, 1);
    lv_obj_set_style_text_align(C.status, LV_TEXT_ALIGN_RIGHT, 0);

    C.hint = ui_label(parent,
                      "暂停、移动、温度等控制需要打印机开启 LAN Only + 开发者模式。",
                      CFG.font_small, CFG.danger);
    lv_obj_set_width(C.hint, lv_pct(100));
    lv_label_set_long_mode(C.hint, LV_LABEL_LONG_MODE_WRAP);

    remote_card_build(parent);
    quick_card_build(parent);
    temp_card_build(parent);
    fan_card_build(parent);

    row = ui_row(parent, CFG.gap);
    ui_label(row, "指令反馈", CFG.font_small, CFG.text_dim);
    C.last = ui_label(row, "—", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(C.last, 1);
    lv_obj_set_style_text_align(C.last, LV_TEXT_ALIGN_RIGHT, 0);

    update_step_styles();
    printer_sheets_tick();
}

void printer_sheets_tick(void)
{
    if (!C.open) return;
    printer_state_t st;
    bool have = printer_client_snapshot(&st);
    bool configured = printer_client_configured();
    bool online = have && st.online;

    const char *status = "连接中";
    if (have) {
        if (!configured) status = "未配置";
        else if (!online) status = "离线";
        else status = printer_status_text(st.state);
    }
    set_label(C.status, status);
    set_label(C.last, have ? result_text(st.last_result) : "—");
    if (C.hint) {
        if (have && st.last_error[0]) set_label(C.hint, st.last_error);
        else if (have && st.needs_developer_mode)
            set_label(C.hint, "打印机拒绝了控制命令：请开启 LAN Only + 开发者模式。");
        else
            set_label(C.hint, "暂停、移动、温度等控制需要打印机开启 LAN Only + 开发者模式。");
    }

    set_enabled(C.pause, online && (st.can_pause || st.can_resume));
    set_button_text(C.pause, (online && st.can_resume) ? "继续" : "暂停");
    set_enabled(C.stop, online && st.can_stop);
    set_enabled(C.home, online && st.can_move);
    set_enabled(C.calib, online && st.can_calibrate);
    for (int i = 0; i < 3; i++) set_enabled(C.step[i], online && st.can_move);
    for (int i = 0; i < 6; i++) set_enabled(C.move[i], online && st.can_move);
    for (int i = 0; i < 2; i++) set_enabled(C.extrude[i], online && st.can_extrude);
    for (int i = 0; i < 4; i++) set_enabled(C.speed[i], online && st.can_speed);
    for (int i = 0; i < C.temp_count; i++) set_enabled(C.temp[i], online && st.can_temp);
    for (int i = 0; i < C.fan_count; i++)
        for (int j = 0; j < 5; j++) set_enabled(C.fan[i * 5 + j], online && st.can_fan);

    if (C.light_pending) {
        if ((have && st.light == C.light_target) || lv_tick_get() - C.light_at > 6000)
            C.light_pending = false;
    }
    if (C.light) {
        set_enabled(C.light, online && st.can_light);
        if (!C.light_pending) {
            if (online && st.light) lv_obj_add_state(C.light, LV_STATE_CHECKED);
            else lv_obj_remove_state(C.light, LV_STATE_CHECKED);
        }
    }

    if (have) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%d / %d°C", st.nozzle, st.nozzle_target);
        set_label(C.nozzle_val, buf);
        snprintf(buf, sizeof(buf), "%d / %d°C", st.bed, st.bed_target);
        set_label(C.bed_val, buf);
        int fans[] = {st.fan_part, st.fan_aux, st.fan_chamber};
        for (int i = 0; i < C.fan_count; i++) {
            snprintf(buf, sizeof(buf), "%d%%", fans[i]);
            set_label(C.fan_val[i], buf);
        }
    } else {
        set_label(C.nozzle_val, "—");
        set_label(C.bed_val, "—");
        for (int i = 0; i < C.fan_count; i++) set_label(C.fan_val[i], "—");
    }
    update_step_styles();
}

void printer_sheet_control_open(void) { ui_sheet_open("打印机控制", control_build); }
void printer_sheet_job_open(void) { ui_sheet_open("打印参数", job_build); }
void printer_sheet_settings_open(void) { ui_sheet_open("打印机设置", settings_build); }
