#include "ui/core/glass.h"

#include "ui/core/theme.h"
#include "ui/core/ui_params.h"

static void blur_setup(lv_obj_t *obj, int radius)
{
    if (radius > 0) {
        lv_obj_set_style_blur_backdrop(obj, true, 0);
        lv_obj_set_style_blur_radius(obj, radius, 0);
        lv_obj_set_style_blur_quality(obj, UI_GLASS_BLUR_QUALITY, 0);
    } else {
        lv_obj_set_style_blur_backdrop(obj, false, 0);
        lv_obj_set_style_blur_radius(obj, 0, 0);
    }
}

void ui_glass_surface(lv_obj_t *obj, ui_glass_layer_t layer, int radius)
{
    bool display = layer == UI_GLASS_DISPLAY;
    lv_obj_set_style_bg_color(obj, display ? CFG.glass_display : CFG.glass_widget, 0);
    lv_obj_set_style_bg_opa(obj, display ? CFG.opa_display : CFG.opa_widget, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_border_color(obj, CFG.glass_border, 0);
    lv_obj_set_style_border_opa(obj, display ? CFG.opa_border : UI_WIDGET_BORDER_OPA, 0);
    lv_obj_set_style_border_width(obj, UI_GLASS_BORDER_W, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    blur_setup(obj, display ? CFG.blur_display : CFG.blur_widget);
}

void ui_glass_shadow(lv_obj_t *obj, int width)
{
    lv_obj_set_style_shadow_color(obj, lv_color_hex(UI_COLOR_SHADOW), 0);
    lv_obj_set_style_shadow_opa(obj, CFG.card_shadow_opa, 0);
    lv_obj_set_style_shadow_width(obj, width, 0);
    lv_obj_set_style_shadow_offset_y(obj, width > 0 ? CFG.card_shadow_y : 0, 0);
    lv_obj_set_style_shadow_offset_x(obj, 0, 0);
    lv_obj_set_style_shadow_spread(obj, 0, 0);
}

void ui_glass_fill(lv_obj_t *obj, lv_color_t color, lv_opa_t opa, int radius)
{
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_bg_opa(obj, opa, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_border_color(obj, CFG.glass_border, 0);
    lv_obj_set_style_border_opa(obj, CFG.btn_border_opa, 0);
    lv_obj_set_style_border_width(obj, UI_GLASS_BORDER_W, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    blur_setup(obj, CFG.blur_widget);
}
