#include "ui/core/ui.h"

void ui_shell_init(int w, int h, const ui_page_t *const *pages, int n_pages)
{
    theme_init(w, h);
    ui_deck_init(pages, n_pages);
    status_bar_build();
}
