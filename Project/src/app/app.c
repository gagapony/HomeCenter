/* The app: lvgl + ui + one screen output. It never knows which output that is,
 * it only talks to hal/screen. No sockets, no files, no http in here. */
#include "app/app.h"

#include "app/selftest.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "hal/input.h"
#include "hal/screen.h"
#include "lvgl.h"
#include "output/output.h"
#include "ui/core/background.h"
#include "ui/core/ui.h"
#include "ai/ai_state.h"
#include "ui/pages/ai/ai_page.h"
#include "ui/pages/image/image_page.h"
#include "ui/pages/printer/printer_page.h"

static volatile sig_atomic_t quit;
static const screen_output_t *output;

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static uint32_t tick_cb(void) { return now_ms(); }

static void on_signal(int sig)
{
    (void)sig;
    quit = 1;
}

bool app_should_quit(void) { return quit != 0; }

void app_pump(void)
{
    if (output && output->wants_full_refresh && output->wants_full_refresh())
        screen_invalidate_all();
    lv_timer_handler();
    ui_deck_tick();
    if (output && output->tick) output->tick();
}

int app_run(const app_config_t *cfg)
{
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    lv_init();
    lv_tick_set_cb(tick_cb);
    ai_init();

    screen_init(cfg->w, cfg->h);
    lv_indev_t *indev = input_init(lv_display_get_default());

    /* composition root: the deck only sees page descriptors, never page code */
    static const ui_page_t *const pages[] = {
        &page_home, &page_printer, &page_router, &page_ai, &page_settings,
    };
    ui_shell_init(cfg->w, cfg->h, pages, (int)(sizeof(pages) / sizeof(pages[0])));
    ui_deck_set_indev(indev);

    output_cfg_t oc = {.w = cfg->w,
                       .h = cfg->h,
                       .port = cfg->output_port,
                       .root = cfg->output_root,
                       .on_assets_changed = background_request_reload,
                       .upload_max_bytes = CFG.upload_max_bytes};
    output = output_create(cfg->display, &oc);
    if (!output) {
        fprintf(stderr, "unknown display output '%s' (available: %s)\n",
                cfg->display ? cfg->display : "?", output_names());
        return 2;
    }
    screen_set_output(output);

    int rc = 0;
    if (cfg->selftest) {
        rc = selftest_run();
    } else {
        while (!quit) {
            app_pump();
            usleep(2000);
        }
    }
    if (output->shutdown) output->shutdown();
    fflush(stdout);
    return rc;
}
