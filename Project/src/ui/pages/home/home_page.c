/* Smart-home page: a compact grid of Home Assistant devices from the bridge.
 * Only the configured device domains are shown; records for devices that own
 * a different card (for example the printer) can be hidden with exclude_prefix. */
#include "ui/pages/home/home_page.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ai/ha_client.h"
#include "ui/core/ui.h"
#include "ui/core/ui_params.h"

#define HOME_MAX_ITEMS 96
#define HOME_DEFAULT_DOMAINS "light,climate,media_player,cover,fan,lock,switch"

static const char *const DOMAIN_ORDER[] = {
    "light", "climate", "cover", "fan", "lock", "media_player", "switch",
};

typedef struct {
    char entity_id[96];
    char domain[24];
    char name[128];
    lv_obj_t *tile;      /* the whole card acts as the toggle button */
    lv_obj_t *orb;       /* decorative power orb; clicks fall through to tile */
    lv_obj_t *name_lbl;
    lv_obj_t *state;
    lv_obj_t *bright_slider;
    lv_obj_t *bright_lbl;
    lv_obj_t *temp_slider;
    lv_obj_t *temp_lbl;
    bool supports_brightness;
    bool supports_color_temp;
    int min_kelvin, max_kelvin;
    bool pending;      /* optimistic toggle awaiting HA confirmation */
    bool pending_on;
    uint32_t pending_until;
    bool pending_bright;
    bool pending_temp;
    bool bright_dirty;
    bool temp_dirty;
    int pending_bright_value;
    int pending_temp_value;
    uint32_t pending_bright_until;
    uint32_t pending_temp_until;
    lv_point_t press_pt;
    bool press_ok;       /* still a tap, not a page-deck swipe */
} home_item_t;

static struct {
    lv_obj_t *parent;
    lv_obj_t *root;
    lv_obj_t *list;
    lv_obj_t *status;
    lv_obj_t *count;
    home_item_t items[HOME_MAX_ITEMS];
    int n_items;
    uint32_t built_rev;
    uint32_t last_tick;
    bool built;
    char domains[160];
    char exclude[160];
} H;

static bool list_has(const char *list, const char *word)
{
    if (!list || !word) return false;
    size_t wl = strlen(word);
    const char *p = list;
    while (*p) {
        while (*p == ',' || *p == ' ' || *p == '\t') p++;
        const char *q = p;
        while (*q && *q != ',') q++;
        size_t n = (size_t)(q - p);
        while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        if (n == wl && !strncasecmp(p, word, n)) return true;
        if (!*q) break;
        p = q + 1;
    }
    return false;
}

static bool excluded(const char *entity_id)
{
    if (!H.exclude[0]) return false;
    const char *p = H.exclude;
    while (*p) {
        while (*p == ',' || *p == ' ' || *p == '\t') p++;
        const char *q = p;
        while (*q && *q != ',') q++;
        size_t n = (size_t)(q - p);
        while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        if (n) {
            char pat[96];
            if (n >= sizeof(pat)) n = sizeof(pat) - 1;
            memcpy(pat, p, n);
            pat[n] = '\0';
            if (strstr(entity_id, pat)) return true;
        }
        if (!*q) break;
        p = q + 1;
    }
    return false;
}

static int domain_rank(const char *domain)
{
    for (unsigned i = 0; i < sizeof(DOMAIN_ORDER) / sizeof(DOMAIN_ORDER[0]); i++)
        if (!strcasecmp(domain, DOMAIN_ORDER[i])) return (int)i;
    return 99;
}

static const char *domain_label(const char *domain)
{
    if (!strcasecmp(domain, "light")) return "灯光";
    if (!strcasecmp(domain, "climate")) return "空调";
    if (!strcasecmp(domain, "media_player")) return "音箱 / 播放器";
    if (!strcasecmp(domain, "switch")) return "开关";
    if (!strcasecmp(domain, "cover")) return "窗帘";
    if (!strcasecmp(domain, "fan")) return "风扇";
    if (!strcasecmp(domain, "lock")) return "门锁";
    return domain;
}

static int item_cmp(const void *a, const void *b)
{
    const home_item_t *x = a, *y = b;
    int rx = domain_rank(x->domain), ry = domain_rank(y->domain);
    if (rx != ry) return rx < ry ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static bool state_is_on(const char *s)
{
    return !strcasecmp(s, "on") || !strcasecmp(s, "playing") || !strcasecmp(s, "paused") ||
           !strcasecmp(s, "idle") || !strcasecmp(s, "cool") || !strcasecmp(s, "heat") ||
           !strcasecmp(s, "dry") || !strcasecmp(s, "fan_only") || !strcasecmp(s, "auto") ||
           !strcasecmp(s, "heat_cool");
}

static bool label_set_if_changed(lv_obj_t *label, const char *text)
{
    if (!label || !text) return false;
    const char *cur = lv_label_get_text(label);
    if (cur && !strcmp(cur, text)) return false;
    lv_label_set_text(label, text);
    return true;
}

static const char *state_label(const char *s)
{
    if (!s || !*s) return "—";
    if (!strcasecmp(s, "on")) return "开启";
    if (!strcasecmp(s, "off")) return "关闭";
    if (!strcasecmp(s, "unavailable")) return "不可用";
    if (!strcasecmp(s, "unknown")) return "未知";
    if (!strcasecmp(s, "idle")) return "待机";
    if (!strcasecmp(s, "playing")) return "播放中";
    if (!strcasecmp(s, "paused")) return "已暂停";
    if (!strcasecmp(s, "cool")) return "制冷";
    if (!strcasecmp(s, "heat")) return "制热";
    if (!strcasecmp(s, "dry")) return "除湿";
    if (!strcasecmp(s, "fan_only")) return "送风";
    if (!strcasecmp(s, "auto")) return "自动";
    return s;
}

static lv_color_t meta_dim(void)
{
    return lv_color_mix(CFG.text_dim, CFG.glass_widget, 150);
}

static void set_state_label(home_item_t *it, const char *text, lv_color_t color)
{
    if (!it || !it->state) return;
    label_set_if_changed(it->state, text ? text : "—");
    if (!lv_color_eq(lv_obj_get_style_text_color(it->state, LV_PART_MAIN), color))
        lv_obj_set_style_text_color(it->state, color, 0);
}

static void update_power_orb(home_item_t *it)
{
    lv_obj_t *orb = it ? it->orb : NULL;
    if (!orb) return;
    bool on = it->tile && lv_obj_has_state(it->tile, LV_STATE_CHECKED);
    lv_obj_t *icon = lv_obj_get_child(orb, 0);
    lv_obj_set_style_bg_grad_dir(orb, LV_GRAD_DIR_NONE, 0);
    if (on) {
        lv_obj_set_style_bg_color(orb, lv_color_darken(CFG.accent, 10), 0);
        lv_obj_set_style_bg_opa(orb, CFG.btn_opa_filled, 0);
        lv_obj_set_style_border_color(orb, CFG.glass_border, 0);
        lv_obj_set_style_border_opa(orb, CFG.btn_border_opa, 0);
    } else {
        lv_obj_set_style_bg_color(orb, CFG.card_hi, 0);
        lv_obj_set_style_bg_opa(orb, CFG.btn_opa_filled, 0);
        lv_obj_set_style_border_color(orb, CFG.glass_border, 0);
        lv_obj_set_style_border_opa(orb, CFG.btn_border_opa, 0);
    }
    lv_obj_set_style_shadow_width(orb, 0, 0);
    if (icon) lv_obj_set_style_text_color(icon, on ? CFG.text : CFG.text_dim, 0);
}

static void style_light_sliders(home_item_t *it, bool on)
{
    lv_color_t c = on ? CFG.accent
                      : lv_color_mix(CFG.text_dim, CFG.track, 110);
    lv_obj_t *sliders[2] = {it->bright_slider, it->temp_slider};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *s = sliders[i];
        if (!s) continue;
        lv_obj_set_style_bg_color(s, c, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(s, c, LV_PART_KNOB);
        lv_obj_set_style_shadow_color(s, c, LV_PART_KNOB);
    }
}

static void toggle_item(home_item_t *it, bool on)
{
    if (!it || !it->tile) return;
    if (lv_obj_has_state(it->tile, LV_STATE_DISABLED)) return;
    if (on) lv_obj_add_state(it->tile, LV_STATE_CHECKED);
    else lv_obj_remove_state(it->tile, LV_STATE_CHECKED);
    /* Show the optimistic position at once. HA confirmation (or the pending
     * timeout) re-syncs the caption, orb and card in update_item(). */
    set_state_label(it, state_label(on ? "on" : "off"), on ? CFG.text : CFG.text_dim);
    update_power_orb(it);
    style_light_sliders(it, on);
    it->pending = true;
    it->pending_on = on;
    it->pending_until = lv_tick_get() + 5000;
    ha_client_execute(it->entity_id, on ? "on" : "off", NULL);
}

/* The whole card is the button.  We deliberately do not claim the gesture:
 * a horizontal drag must still reach the page deck.  Remember whether the
 * pointer stayed inside tap slop and drop the click once the deck starts. */
static void card_click_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    home_item_t *it = lv_event_get_user_data(e);
    if (!it || !it->tile) return;
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_event_get_indev(e);
        it->press_ok = indev && !lv_obj_has_state(it->tile, LV_STATE_DISABLED);
        if (it->press_ok) lv_indev_get_point(indev, &it->press_pt);
    } else if (code == LV_EVENT_PRESSING) {
        if (!it->press_ok) return;
        lv_indev_t *indev = lv_event_get_indev(e);
        lv_point_t p;
        if (!indev) return;
        lv_indev_get_point(indev, &p);
        int slop = CFG.swipe_px / 2;
        if (abs(p.x - it->press_pt.x) > slop || abs(p.y - it->press_pt.y) > slop)
            it->press_ok = false;
    } else if (code == LV_EVENT_PRESS_LOST) {
        it->press_ok = false;
    } else if (code == LV_EVENT_CLICKED) {
        if (!it->press_ok) return;
        it->press_ok = false;
        lv_indev_t *indev = lv_event_get_indev(e);
        if (indev) {
            lv_point_t p;
            lv_indev_get_point(indev, &p);
            int slop = CFG.swipe_px / 2;
            if (lv_indev_get_press_moved(indev) ||
                abs(p.x - it->press_pt.x) > slop || abs(p.y - it->press_pt.y) > slop)
                return;
        }
        toggle_item(it, !lv_obj_has_state(it->tile, LV_STATE_CHECKED));
    }
}

static void make_card_clickable(home_item_t *it)
{
    if (!it || !it->tile) return;
    lv_obj_set_clickable(it->tile, true);
    lv_obj_add_event_cb(it->tile, card_click_cb, LV_EVENT_ALL, it);
}

static lv_obj_t *make_power_orb(lv_obj_t *parent)
{
    lv_obj_t *orb = lv_obj_create(parent);
    lv_obj_remove_style_all(orb);
    lv_obj_set_size(orb, CFG.home_orb, CFG.home_orb);
    lv_obj_set_style_radius(orb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(orb, CFG.btn_opa_filled, 0);
    lv_obj_set_style_bg_grad_dir(orb, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_border_width(orb, 1, 0);
    lv_obj_set_style_shadow_width(orb, 0, 0);
    lv_obj_set_clickable(orb, false);
    lv_obj_set_scrollable(orb, false);
    lv_obj_t *icon = ui_label(orb, LV_SYMBOL_POWER, CFG.font_title, CFG.text_dim);
    lv_obj_set_clickable(icon, false);
    lv_obj_center(icon);
    return orb;
}

static int brightness_pct(int brightness)
{
    if (brightness < 0) return -1;
    return (brightness * 100 + 127) / 255;
}

static int light_temp_to_kelvin(const home_item_t *it, int pct)
{
    int min_k = it->min_kelvin > 0 ? it->min_kelvin : 2700;
    int max_k = it->max_kelvin > min_k ? it->max_kelvin : 6500;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return min_k + (max_k - min_k) * pct / 100;
}

static int light_kelvin_to_pct(const home_item_t *it, int kelvin)
{
    int min_k = it->min_kelvin > 0 ? it->min_kelvin : 2700;
    int max_k = it->max_kelvin > min_k ? it->max_kelvin : 6500;
    if (kelvin <= min_k) return 0;
    if (kelvin >= max_k) return 100;
    return (int)lroundf((float)(kelvin - min_k) * 100.0f / (float)(max_k - min_k));
}

static void light_slider_changed_cb(lv_event_t *e)
{
    home_item_t *it = lv_event_get_user_data(e);
    lv_obj_t *s = lv_event_get_target(e);
    if (!it || !s) return;
    int pct = lv_slider_get_value(s);
    char buf[24];
    if (s == it->bright_slider) {
        it->pending_bright = true;
        it->bright_dirty = true;
        it->pending_bright_value = pct;
        it->pending_bright_until = lv_tick_get() + 3000;
        snprintf(buf, sizeof(buf), "%d%%", pct);
        label_set_if_changed(it->bright_lbl, buf);
    } else if (s == it->temp_slider) {
        int kelvin = light_temp_to_kelvin(it, pct);
        it->pending_temp = true;
        it->temp_dirty = true;
        it->pending_temp_value = kelvin;
        it->pending_temp_until = lv_tick_get() + 3000;
        snprintf(buf, sizeof(buf), "%dK", kelvin);
        label_set_if_changed(it->temp_lbl, buf);
    }
}

static void light_slider_released_cb(lv_event_t *e)
{
    home_item_t *it = lv_event_get_user_data(e);
    lv_obj_t *s = lv_event_get_target(e);
    if (!it || !s) return;
    uint32_t now = lv_tick_get();
    if (s == it->bright_slider && it->bright_dirty) {
        char value[16];
        it->bright_dirty = false;
        it->pending_bright_until = now + 3000;
        snprintf(value, sizeof(value), "%d", lv_slider_get_value(s));
        ha_client_execute(it->entity_id, "set_brightness", value);
    } else if (s == it->temp_slider && it->temp_dirty) {
        char value[16];
        it->temp_dirty = false;
        it->pending_temp_until = now + 3000;
        snprintf(value, sizeof(value), "%d",
                 light_temp_to_kelvin(it, lv_slider_get_value(s)));
        ha_client_execute(it->entity_id, "set_color_temp", value);
    }
}

static void update_item(home_item_t *it)
{
    ha_entity_t e;
    if (!it || !it->tile) return;
    if (!ha_client_get(it->entity_id, &e)) return;

    uint32_t now = lv_tick_get();
    bool unavailable = !strcasecmp(e.state, "unavailable") || !strcasecmp(e.state, "unknown");
    bool on_now = state_is_on(e.state);
    if (it->pending) {
        if (on_now == it->pending_on) {
            it->pending = false;
        } else if (!unavailable && (int32_t)(it->pending_until - now) > 0) {
            return; /* keep the optimistic switch position until HA confirms */
        } else {
            it->pending = false;
        }
    }
    bool want_checked = on_now && !unavailable;
    bool checked_changed = lv_obj_has_state(it->tile, LV_STATE_CHECKED) != want_checked;
    bool disabled_changed =
        lv_obj_has_state(it->tile, LV_STATE_DISABLED) != unavailable;
    if (checked_changed) {
        if (want_checked) lv_obj_add_state(it->tile, LV_STATE_CHECKED);
        else lv_obj_remove_state(it->tile, LV_STATE_CHECKED);
    }
    if (disabled_changed) {
        if (unavailable) lv_obj_add_state(it->tile, LV_STATE_DISABLED);
        else lv_obj_remove_state(it->tile, LV_STATE_DISABLED);
    }

    set_state_label(it, state_label(e.state),
                    unavailable ? CFG.text_dim : on_now ? CFG.text : CFG.text_dim);
    if (checked_changed || disabled_changed) {
        if (it->name_lbl)
            lv_obj_set_style_text_color(it->name_lbl, unavailable ? CFG.text_dim : CFG.text, 0);
        update_power_orb(it);
        style_light_sliders(it, want_checked);
    }

    if (it->bright_slider) {
        bool pending = false;
        if (it->pending_bright) {
            if ((int32_t)(it->pending_bright_until - now) > 0) pending = true;
            else it->pending_bright = false;
        }
        int cur = brightness_pct(e.brightness);
        if (pending && cur >= 0 && abs(cur - it->pending_bright_value) <= 1) {
            it->pending_bright = false;
            pending = false;
        }
        if (!pending && !lv_obj_has_state(it->bright_slider, LV_STATE_PRESSED)) {
            if (cur >= 0) {
                char buf[24];
                lv_slider_set_value(it->bright_slider, cur, LV_ANIM_OFF);
                snprintf(buf, sizeof(buf), "%d%%", cur);
                label_set_if_changed(it->bright_lbl, buf);
            } else {
                label_set_if_changed(it->bright_lbl, "--");
            }
        }
        bool dis = lv_obj_has_state(it->bright_slider, LV_STATE_DISABLED);
        if (dis != unavailable) {
            if (unavailable) lv_obj_add_state(it->bright_slider, LV_STATE_DISABLED);
            else lv_obj_remove_state(it->bright_slider, LV_STATE_DISABLED);
        }
    }

    if (it->temp_slider) {
        bool pending = false;
        if (it->pending_temp) {
            if ((int32_t)(it->pending_temp_until - now) > 0) pending = true;
            else it->pending_temp = false;
        }
        int cur = e.color_temp_kelvin;
        if (pending && cur > 0 && abs(cur - it->pending_temp_value) <= 150) {
            it->pending_temp = false;
            pending = false;
        }
        if (!pending && !lv_obj_has_state(it->temp_slider, LV_STATE_PRESSED)) {
            if (cur > 0) {
                char buf[24];
                int pct = light_kelvin_to_pct(it, cur);
                lv_slider_set_value(it->temp_slider, pct, LV_ANIM_OFF);
                snprintf(buf, sizeof(buf), "%dK", cur);
                label_set_if_changed(it->temp_lbl, buf);
            } else {
                label_set_if_changed(it->temp_lbl, "--");
            }
        }
        bool dis = lv_obj_has_state(it->temp_slider, LV_STATE_DISABLED);
        if (dis != unavailable) {
            if (unavailable) lv_obj_add_state(it->temp_slider, LV_STATE_DISABLED);
            else lv_obj_remove_state(it->temp_slider, LV_STATE_DISABLED);
        }
    }

}

static void clear_list(void)
{
    if (H.root) {
        lv_obj_delete(H.root);
        H.root = NULL;
    }
    H.list = NULL;
    H.status = H.count = NULL;
    H.n_items = 0;
}

static void add_group_header(lv_obj_t *list, const char *domain, int count)
{
    lv_obj_t *head = ui_row(list, CFG.gap_xs);
    lv_obj_t *title = ui_label(head, domain_label(domain), CFG.font, CFG.text);
    lv_obj_set_flex_grow(title, 1);
    char buf[24];
    snprintf(buf, sizeof(buf), "%d", count);
    lv_obj_t *num = ui_label(head, buf, CFG.font_small, meta_dim());
    lv_obj_set_style_text_align(num, LV_TEXT_ALIGN_RIGHT, 0);
}

static void add_switch_tile(lv_obj_t *row, home_item_t *it)
{
    lv_obj_t *tile = ui_card(row, CFG.pad_sm);
    it->tile = tile;
    it->press_ok = false;
    lv_obj_set_width(tile, lv_pct(CFG.home_tile_w_pct));
    lv_obj_set_height(tile, CFG.home_tile_h);
    lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(tile, CFG.gap_sm, 0);

    it->orb = make_power_orb(tile);

    lv_obj_t *info = ui_col(tile, 0);
    lv_obj_set_width(info, 0);
    lv_obj_set_flex_grow(info, 1);
    lv_obj_set_clickable(info, false);

    it->name_lbl = ui_label(info, it->name, CFG.font, CFG.text);
    lv_obj_set_width(it->name_lbl, lv_pct(100));
    lv_label_set_long_mode(it->name_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_max_lines(it->name_lbl, 1);
    lv_obj_set_height(it->name_lbl, lv_font_get_line_height(CFG.font));

    it->state = ui_label(info, "—", CFG.font_small, CFG.text_dim);
    lv_obj_set_width(it->state, lv_pct(100));
    lv_label_set_long_mode(it->state, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_max_lines(it->state, 1);
    lv_obj_set_height(it->state, lv_font_get_line_height(CFG.font_small));

    make_card_clickable(it);
    update_power_orb(it);
    style_light_sliders(it, false);
}

static void add_light_control(lv_obj_t *card, home_item_t *it, bool brightness)
{
    lv_obj_t *info = ui_row(card, CFG.gap_xs);
    lv_obj_set_clickable(info, false);
    int inset = CFG.pad_sm + CFG.gap_xs;
    lv_obj_set_style_pad_hor(info, inset, 0);
    lv_obj_t *name = ui_label(info, brightness ? "亮度" : "色温", CFG.font_small, CFG.text_dim);
    lv_obj_set_flex_grow(name, 1);
    lv_obj_t *value = ui_label(info, brightness ? "--%" : "--K", CFG.font_small, CFG.text);
    lv_obj_set_width(value, CFG.home_light_value_w);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *slider = ui_slider(card, 0, light_slider_changed_cb, it);
    lv_obj_set_height(slider, CFG.home_light_slider_h);
    /* lv_bar computes the track and knob positions from the MAIN padding.
     * Inset it by at least half a knob so 0% / 100% never clip at the card. */
    lv_obj_set_style_pad_hor(slider, inset, LV_PART_MAIN);
    lv_obj_add_event_cb(slider, light_slider_released_cb, LV_EVENT_RELEASED, it);
    if (brightness) {
        it->bright_slider = slider;
        it->bright_lbl = value;
    } else {
        it->temp_slider = slider;
        it->temp_lbl = value;
    }
}

static void add_light_card(lv_obj_t *row, home_item_t *it)
{
    /* The whole light card toggles power; the sliders keep their own input. */
    lv_obj_t *card = ui_card(row, CFG.pad_xs);
    it->tile = card;
    it->press_ok = false;
    lv_obj_set_width(card, lv_pct(CFG.home_light_w_pct));
    lv_obj_set_height(card, CFG.home_light_h);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, CFG.gap_xs, 0);

    lv_obj_t *head = ui_row(card, CFG.gap_sm);
    lv_obj_set_clickable(head, false);
    it->orb = make_power_orb(head);
    it->name_lbl = ui_label(head, it->name, CFG.font, CFG.text);
    lv_obj_set_width(it->name_lbl, 0);
    lv_obj_set_flex_grow(it->name_lbl, 1);
    lv_label_set_long_mode(it->name_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_max_lines(it->name_lbl, 1);
    lv_obj_set_height(it->name_lbl, lv_font_get_line_height(CFG.font));

    it->state = ui_label(head, "—", CFG.font_small, CFG.text_dim);
    lv_obj_set_style_max_width(it->state, lv_pct(30), 0);
    lv_label_set_long_mode(it->state, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_max_lines(it->state, 1);
    lv_obj_set_style_text_align(it->state, LV_TEXT_ALIGN_RIGHT, 0);

    if (it->supports_brightness) add_light_control(card, it, true);
    if (it->supports_color_temp) add_light_control(card, it, false);

    make_card_clickable(it);
    update_power_orb(it);
}

static bool light_uses_sliders(const home_item_t *it)
{
    if (it->supports_color_temp) return true;
    if (!it->supports_brightness) return false;
    /* Indicator LEDs report brightness in HA but are normally just on/off;
     * keep them as compact tiles so the usable lamps get the large card. */
    if (strstr(it->name, "指示灯") || strstr(it->name, "indicator")) return false;
    return true;
}

static void add_group(lv_obj_t *list, const char *domain, int from, int to)
{
    if (from >= to) return;
    add_group_header(list, domain, to - from);

    int i = from;
    while (i < to) {
        lv_obj_t *row = ui_row(list, CFG.gap_sm);
        for (int col = 0; col < 3 && i < to; col++, i++)
            add_switch_tile(row, &H.items[i]);
    }
}

static void add_light_group(lv_obj_t *list, const char *domain, int from, int to)
{
    if (from >= to) return;
    add_group_header(list, domain, to - from);

    int advanced[HOME_MAX_ITEMS], basic[HOME_MAX_ITEMS];
    int na = 0, nb = 0;
    for (int i = from; i < to; i++) {
        home_item_t *it = &H.items[i];
        if (light_uses_sliders(it))
            advanced[na++] = i;
        else
            basic[nb++] = i;
    }
    for (int i = 0; i < na; i += 2) {
        lv_obj_t *row = ui_row(list, CFG.gap_sm);
        for (int col = 0; col < 2 && i + col < na; col++)
            add_light_card(row, &H.items[advanced[i + col]]);
    }
    for (int i = 0; i < nb; i += 3) {
        lv_obj_t *row = ui_row(list, CFG.gap_sm);
        for (int col = 0; col < 3 && i + col < nb; col++)
            add_switch_tile(row, &H.items[basic[i + col]]);
    }
}

static void rebuild(void)
{
    clear_list();
    H.built_rev = ha_client_revision();
    H.built = true;

    H.root = lv_obj_create(H.parent);
    lv_obj_remove_style_all(H.root);
    lv_obj_set_width(H.root, lv_pct(100));
    lv_obj_set_height(H.root, 0);
    lv_obj_set_flex_grow(H.root, 1);
    lv_obj_set_style_min_height(H.root, 0, 0);
    lv_obj_set_flex_flow(H.root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(H.root, CFG.gap_sm, 0);
    lv_obj_set_scrollable(H.root, false);

    lv_obj_t *summary = ui_row(H.root, CFG.gap_sm);
    H.status = ui_label(summary, "", CFG.font_small, meta_dim());
    lv_obj_set_flex_grow(H.status, 1);
    H.count = ui_label(summary, "", CFG.font_small, meta_dim());
    lv_obj_set_style_text_align(H.count, LV_TEXT_ALIGN_RIGHT, 0);

    H.list = lv_obj_create(H.root);
    lv_obj_remove_style_all(H.list);
    lv_obj_set_width(H.list, lv_pct(100));
    lv_obj_set_height(H.list, 0);
    lv_obj_set_flex_grow(H.list, 1);
    lv_obj_set_style_min_height(H.list, 0, 0);
    lv_obj_set_flex_flow(H.list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(H.list, CFG.gap_sm, 0);
    lv_obj_set_scrollable(H.list, true);
    lv_obj_set_scroll_dir(H.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(H.list, LV_SCROLLBAR_MODE_AUTO);

    int n = 0;
    size_t total = ha_client_count();
    for (size_t i = 0; i < total && n < HOME_MAX_ITEMS; i++) {
        ha_entity_t e;
        if (!ha_client_at(i, &e)) continue;
        if (!list_has(H.domains, e.domain)) continue;
        if (excluded(e.entity_id)) continue;
        home_item_t *it = &H.items[n++];
        memset(it, 0, sizeof(*it));
        snprintf(it->entity_id, sizeof(it->entity_id), "%s", e.entity_id);
        snprintf(it->domain, sizeof(it->domain), "%s", e.domain);
        snprintf(it->name, sizeof(it->name), "%s", e.name[0] ? e.name : e.entity_id);
        it->supports_brightness = e.supports_brightness;
        it->supports_color_temp = e.supports_color_temp;
        it->min_kelvin = e.min_kelvin > 0 ? e.min_kelvin : 2700;
        it->max_kelvin = e.max_kelvin > it->min_kelvin ? e.max_kelvin : 6500;
    }
    H.n_items = n;
    qsort(H.items, (size_t)n, sizeof(H.items[0]), item_cmp);

    if (n == 0) {
        const char *msg = ha_client_online() ? "没有可显示的设备实体" : "正在连接 Home Assistant…";
        lv_obj_t *l = ui_label(H.list, msg, CFG.font, CFG.text_dim);
        lv_obj_set_width(l, lv_pct(100));
    } else {
        int i = 0;
        while (i < n) {
            int j = i + 1;
            while (j < n && !strcmp(H.items[j].domain, H.items[i].domain)) j++;
            if (!strcasecmp(H.items[i].domain, "light"))
                add_light_group(H.list, H.items[i].domain, i, j);
            else
                add_group(H.list, H.items[i].domain, i, j);
            i = j;
        }
    }

    for (int i = 0; i < n; i++) update_item(&H.items[i]);
    char buf[80];
    snprintf(buf, sizeof(buf), "%d 个设备实体", n);
    if (H.count) lv_label_set_text(H.count, buf);
    if (H.status) {
        bool up = ha_client_online();
        lv_label_set_text(H.status, up ? "Home Assistant" : "Home Assistant 离线");
        lv_obj_set_style_text_color(H.status, up ? meta_dim() : CFG.danger, 0);
    }
}

void home_page_build(lv_obj_t *parent, const hc_host_api_t *host)
{
    memset(&H, 0, sizeof(H));
    H.parent = parent;
    H.built_rev = (uint32_t)-1;
    const char *dom = host ? host->config_get("domains", "") : "";
    snprintf(H.domains, sizeof(H.domains), "%s", dom[0] ? dom : HOME_DEFAULT_DOMAINS);
    snprintf(H.exclude, sizeof(H.exclude), "%s",
             host ? host->config_get("exclude_prefix", "") : "");
    rebuild();
}

void home_page_tick(void)
{
    if (!H.parent) return;

    if (!H.built || H.built_rev != ha_client_revision()) {
        rebuild();
        return;
    }

    uint32_t now = lv_tick_get();
    if (H.last_tick && now - H.last_tick < 500) return;
    H.last_tick = now;

    bool up = ha_client_online();
    if (H.status) {
        if (label_set_if_changed(H.status, up ? "Home Assistant" : "Home Assistant 离线"))
            lv_obj_set_style_text_color(H.status, up ? meta_dim() : CFG.danger, 0);
    }
    for (int i = 0; i < H.n_items; i++) update_item(&H.items[i]);
}

void home_page_destroy(void)
{
    memset(&H, 0, sizeof(H));
}
