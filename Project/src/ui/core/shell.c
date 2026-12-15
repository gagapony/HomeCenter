#include "ui/core/ui.h"

#include "ui/core/background.h"

void ui_shell_init(int w, int h, const ui_page_t *const *pages, int n_pages,
                   const char *wallpaper)
{
    theme_init(w, h);
    background_init(wallpaper);  /* layer 1: wallpaper */
    ui_stage_init(pages, n_pages); /* layer 2: sidebar + page card */
    status_bar_build();          /* layer 2: status bar */
}
