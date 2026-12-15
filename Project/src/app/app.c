/* The app: lvgl + ui + one screen output. It never knows which output that is,
 * it only talks to hal/screen. No sockets, no http in here.
 *
 * The composition root also turns the host config + plugin folders into the
 * page list, and rebuilds the deck when the admin changes it. */
#include "app/app.h"

#include "app/selftest.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ai/ai_state.h"
#include "config/config.h"
#include "hal/input.h"
#include "hal/screen.h"
#include "lvgl.h"
#include "output/output.h"
#include "ui/core/background.h"
#include "ui/core/ui.h"
#include "ui/pages/ai/ai_page.h"
#include "ui/pages/printer/printer_page.h"

static volatile sig_atomic_t quit;
static const screen_output_t *output;

static ui_page_t page_slots[CONFIG_MAX_PAGES];
static config_plugin_t plugin_store[CONFIG_MAX_PAGES];
static const ui_page_t *page_ptrs[CONFIG_MAX_PAGES];
static int page_count;
static const ui_page_t no_pages_page = {"无卡片", "在后台添加插件", NULL, NULL};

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

/* Turns config.pages + plugin folders into ui_page_t descriptors. Built-in
 * card types map to their compiled page; "image" plugins are data only. */
static void build_pages(void)
{
    config_plugin_t all[CONFIG_MAX_PLUGINS];
    int an = config_plugins_scan(all, CONFIG_MAX_PLUGINS);
    config_host_t h;
    config_host(&h);

    int n = 0;
    for (int i = 0; i < h.pages_n && n < CONFIG_MAX_PAGES; i++) {
        int pi = config_plugin_find(all, an, h.pages[i]);
        if (pi < 0) {
            printf("[pages] %s: 插件未安装，跳过\n", h.pages[i]);
            continue;
        }
        config_plugin_t *pl = &all[pi];
        if (pl->error[0]) {
            printf("[pages] %s: %s\n", pl->id, pl->error);
            continue;
        }
        config_plugin_t *store = &plugin_store[n];
        *store = *pl;
        ui_page_t *slot = &page_slots[n];
        memset(slot, 0, sizeof(*slot));
        if (!strcmp(pl->type, "builtin:printer")) *slot = page_printer;
        else if (!strcmp(pl->type, "builtin:ai")) *slot = page_ai;
        slot->title = store->title[0] ? store->title : store->name;
        slot->subtitle = store->subtitle;
        slot->image = store->image[0] ? store->image : NULL;
        page_ptrs[n] = slot;
        n++;
    }
    if (n == 0) {
        page_ptrs[0] = &no_pages_page;
        n = 1;
    }
    page_count = n;
}

/* Called on the lvgl thread after the admin changed config or plugins. */
static void apply_config_changes(void)
{
    int ch = config_take_changes();
    if (!ch) return;
    config_host_t h;
    config_host(&h);
    if (ch & CONFIG_CHANGE_WALLPAPER) background_set_path(h.wallpaper);
    if (ch & (CONFIG_CHANGE_PAGES | CONFIG_CHANGE_PLUGINS)) {
        ui_sheet_close();
        build_pages();
        ui_deck_init(page_ptrs, page_count);
        printf("[pages] reloaded, %d card(s)\n", page_count);
        fflush(stdout);
    }
}

void app_pump(void)
{
    apply_config_changes();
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

    config_init(cfg->config_dir, cfg->plugins_dir);
    config_host_t host;
    config_host(&host);
    int port = cfg->output_port;
    if (!cfg->port_set) port = host.port > 0 ? host.port : 10800;

    lv_init();
    lv_tick_set_cb(tick_cb);
    ai_init();

    screen_init(cfg->w, cfg->h);
    lv_indev_t *indev = input_init(lv_display_get_default());

    /* composition root: the deck only sees page descriptors, never page code */
    build_pages();
    ui_shell_init(cfg->w, cfg->h, page_ptrs, page_count, host.wallpaper);
    ui_deck_set_indev(indev);

    output_cfg_t oc = {.w = cfg->w,
                       .h = cfg->h,
                       .port = port,
                       .root = cfg->output_root,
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
