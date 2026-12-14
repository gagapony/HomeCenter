/* Image pages: body is a picture from assets/, settings is a placeholder
 * sheet until the page gets its own module. */
#include "ui/pages/image/image_page.h"

#include "ui/core/ui.h"

static const ui_page_t *opened;

static void settings_build(lv_obj_t *parent)
{
    lv_obj_t *r = ui_row(parent, CFG.gap);
    ui_label(r, "占位图", CFG.font_small, CFG.text_dim);
    lv_obj_t *v = ui_label(r, opened && opened->image ? opened->image : "-", CFG.font, CFG.text);
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *hint = ui_label(parent, "这是占位页：替换 assets/ 里的图片，或改成控件绘制。",
                              CFG.font_small, CFG.text_dim);
    lv_obj_set_width(hint, lv_pct(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
}

static void settings(const ui_page_t *page)
{
    opened = page;
    ui_sheet_open(page->title, settings_build);
}

const ui_page_t page_home = {"智能家居", "场景 / 状态", "page1.png", NULL, settings};
const ui_page_t page_router = {"软路由", "网络", "page3.png", NULL, settings};
const ui_page_t page_settings = {"设置", "设备", "page5.png", NULL, settings};
