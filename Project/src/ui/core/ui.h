#ifndef UI_CORE_UI_H
#define UI_CORE_UI_H

/* Umbrella header for page modules: theme tokens, page contract, widgets,
 * sheets, deck and shell. Pages include only this. */
#include "ui/core/stage.h"
#include "ui/core/page.h"
#include "ui/core/sheet.h"
#include "ui/core/status_bar.h"
#include "ui/core/theme.h"
#include "ui/core/widgets.h"

/* Composition root entry: theme + wallpaper + deck (built from `pages`) + status bar. */
void ui_shell_init(int w, int h, const ui_page_t *const *pages, int n_pages,
                   const char *wallpaper);

#endif
