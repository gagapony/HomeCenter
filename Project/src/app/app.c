/* The app: lvgl + ui + one screen output. It never knows which output that is,
 * it only talks to hal/screen. No sockets, no http in here.
 *
 * The composition root also turns the host config + plugin folders into the
 * page list, loading native plugin implementations through the C ABI. */
#include "app/app.h"

#include "app/selftest.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ai/ai_state.h"
#include "ai/ai_voice.h"
#include "config/config.h"
#include "hal/input.h"
#include "hal/screen.h"
#include "lvgl.h"
#include "output/output.h"
#include "plugin/plugin_host.h"
#include "ui/core/background.h"
#include "ui/core/ui.h"

#define APP_MAX_PAGES 16

static volatile sig_atomic_t quit;
static const screen_output_t *output;

static plugin_info_t loaded[APP_MAX_PAGES];
static ui_page_t page_slots[APP_MAX_PAGES];
static const ui_page_t *page_ptrs[APP_MAX_PAGES];
static int loaded_n;
static int page_count;
static const ui_page_t no_pages_page = {"无卡片", "在后台添加插件", NULL, NULL, NULL};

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

static lv_color_t hex_or(const char *s, lv_color_t def)
{
    if (!s || s[0] != '#' || strlen(s) != 7) return def;
    return lv_color_hex((uint32_t)strtoul(s + 1, NULL, 16));
}

/* ui_page_t.build for native plugins: applies the plugin's style.json accents
 * while its page is being created. */
static bool plugin_page_build(lv_obj_t *parent, void *ctx)
{
    plugin_info_t *p = ctx;
    if (!p || !p->abi) return false;
    lv_color_t a0 = CFG.accent, a1 = CFG.accent2;
    if (p->accent[0]) CFG.accent = hex_or(p->accent, a0);
    if (p->accent2[0]) CFG.accent2 = hex_or(p->accent2, a1);
    plugin_set_active(p);
    bool ok = p->abi->create(&p->host, parent);
    plugin_set_active(NULL);
    CFG.accent = a0;
    CFG.accent2 = a1;
    return ok;
}

/* config.pages + plugin folders -> ui_page_t list (loads native plugins) */
static void build_pages(void)
{
    plugin_info_t all[PLUGIN_MAX];
    int an = plugin_scan(all, PLUGIN_MAX);
    bool used[PLUGIN_MAX] = {false};
    config_host_t h;
    config_host(&h);

    int n = 0;
    for (int i = 0; i < h.pages_n && n < APP_MAX_PAGES; i++) {
        int pi = plugin_find(all, an, h.pages[i]);
        if (pi < 0) {
            printf("[pages] %s: 插件未安装，跳过\n", h.pages[i]);
            continue;
        }
        if (all[pi].error[0]) {
            printf("[pages] %s: %s\n", all[pi].id, all[pi].error);
            continue;
        }
        plugin_info_t *p = &loaded[n];
        *p = all[pi];
        used[pi] = true;
        if (!strcmp(p->type, "native") && !plugin_load(p)) {
            printf("[pages] %s: %s\n", p->id, p->error);
            json_free(p->config);
            memset(p, 0, sizeof(*p));
            continue;
        }
        ui_page_t *slot = &page_slots[n];
        memset(slot, 0, sizeof(*slot));
        slot->title = p->title[0] ? p->title : p->name;
        slot->subtitle = p->subtitle;
        if (!strcmp(p->type, "native")) {
            slot->build = plugin_page_build;
            slot->ctx = p;
        } else {
            slot->image = p->image[0] ? p->image : NULL;
        }
        page_ptrs[n] = slot;
        n++;
    }
    for (int i = 0; i < an; i++)
        if (!used[i]) json_free(all[i].config);
    loaded_n = n;
    if (n == 0) {
        page_ptrs[0] = &no_pages_page;
        n = 1;
    }
    page_count = n;
}

static void unload_pages(void)
{
    for (int i = 0; i < loaded_n; i++) plugin_unload(&loaded[i]);
    loaded_n = 0;
    page_count = 0;
}

static void tick_plugins(void)
{
    for (int i = 0; i < loaded_n; i++) {
        plugin_info_t *p = &loaded[i];
        if (p->loaded && p->abi && p->abi->tick) {
            plugin_set_active(p);
            p->abi->tick();
            plugin_set_active(NULL);
        }
    }
}

/* Called on the lvgl thread after the admin changed config or plugins. */
static void apply_config_changes(void)
{
    int ch = config_take_changes();
    int pch = plugin_take_changes();
    if (!ch && !pch) return;
    config_host_t h;
    config_host(&h);
    if (ch & CONFIG_CHANGE_WALLPAPER) background_set_path(h.wallpaper);
    if (ch & CONFIG_CHANGE_AI) ai_voice_apply_config();
    if ((ch & CONFIG_CHANGE_PAGES) || pch) {
        ui_sheet_close();
        ui_deck_init(page_ptrs, 0); /* drop old cards first (also unloads pages) */
        unload_pages();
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
    ai_voice_tick();
    tick_plugins();
    if (output && output->tick) output->tick();
}

int app_run(const app_config_t *cfg)
{
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    config_init(cfg->config_dir, cfg->plugins_dir);
    plugin_init(config_plugins_dir());
    config_host_t host;
    config_host(&host);
    int port = cfg->output_port;
    if (!cfg->port_set) port = host.port > 0 ? host.port : 10800;

    lv_init();
    lv_tick_set_cb(tick_cb);
    ai_init();
    ai_voice_init();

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
    ai_voice_shutdown();
    if (output->shutdown) output->shutdown();
    fflush(stdout);
    return rc;
}
