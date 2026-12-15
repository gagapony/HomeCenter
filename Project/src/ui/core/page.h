#ifndef UI_CORE_PAGE_H
#define UI_CORE_PAGE_H

#include "lvgl.h"

/* One page card. A page module (src/ui/pages/<name>/) exposes one of these,
 * and the config/plugin layer assembles one per configured card. Either `build`
 * draws the body with lvgl widgets, or `image` is a path to a picture that is
 * scaled to fit. Page/plugin settings live in the web admin, not on the card. */
typedef struct ui_page {
    const char *title;
    const char *subtitle;
    const char *image; /* path of a picture card, when build is NULL */
    const char *icon;  /* optional path of a sidebar icon picture */
    bool (*build)(lv_obj_t *parent, void *ctx);
    void *ctx; /* opaque, passed back to build (e.g. the plugin handle) */
} ui_page_t;

#endif
