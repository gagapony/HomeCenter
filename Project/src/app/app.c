/* The app: lvgl + ui + one screen output. It never knows which output that is,
 * it only talks to hal/screen. No sockets, no http in here.
 *
 * The composition root also turns the host config + plugin folders into the
 * page list, loading native plugin implementations through the C ABI. */
#include "app/app.h"

#include "app/selftest.h"

#include <execinfo.h>
#include <signal.h>
#include <ucontext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ai/ai_state.h"
#include "ai/ha_client.h"
#include "ai/printer_client.h"
#include "ai/ai_voice.h"
#include "config/config.h"
#include "hal/input.h"
#if HOMECTL_GPU
#include "hal/drm_pace.h"
#endif
#include "hal/power.h"
#include "hal/screen.h"
#include "lvgl.h"
#include "output/output.h"
#include "plugin/plugin_host.h"
#include "ui/core/background.h"
#include "ui/core/deck.h"
#include "ui/core/hud.h"
#include "ui/core/ui.h"

#ifndef HOMECTL_GPU
#define HOMECTL_GPU 0
#endif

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

static void on_crash(int sig, siginfo_t *si, void *uctx)
{
    void *bt[64];
    int n = backtrace(bt, 64);
    char hdr[256];
    int len = snprintf(hdr, sizeof(hdr), "\n[crash] signal %d addr=%p\n", sig,
                       si ? si->si_addr : NULL);
#if defined(__aarch64__)
    ucontext_t *uc = (ucontext_t *)uctx;
    if (uc) {
        len += snprintf(hdr + len, sizeof(hdr) - (size_t)len,
                        "pc=%p x0=%llx x1=%llx x2=%llx x3=%llx x4=%llx x5=%llx x6=%llx x7=%llx\n",
                        (void *)uc->uc_mcontext.pc,
                        (unsigned long long)uc->uc_mcontext.regs[0],
                        (unsigned long long)uc->uc_mcontext.regs[1],
                        (unsigned long long)uc->uc_mcontext.regs[2],
                        (unsigned long long)uc->uc_mcontext.regs[3],
                        (unsigned long long)uc->uc_mcontext.regs[4],
                        (unsigned long long)uc->uc_mcontext.regs[5],
                        (unsigned long long)uc->uc_mcontext.regs[6],
                        (unsigned long long)uc->uc_mcontext.regs[7]);
    }
#endif
    if (len > (int)sizeof(hdr)) len = (int)sizeof(hdr);
    if (len > 0) (void)!write(2, hdr, (size_t)len);
    backtrace_symbols_fd(bt, n, 2);
    _exit(128 + sig);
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
    if (ch & CONFIG_CHANGE_WALLPAPER) {
        background_set_path(h.wallpaper);
        ui_deck_refresh();
    }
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

/* Does a comma separated --display list contain this output? */
static bool output_list_has(const char *names, const char *want)
{
    if (!names || !*names) names = output_default_name();
    for (const char *p = names; *p;) {
        const char *comma = strchr(p, ',');
        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        if (strlen(want) == n && !strncmp(p, want, n)) return true;
        if (!comma) break;
        p = comma + 1;
    }
    return false;
}

static uint64_t clock_us(clockid_t id)
{
    struct timespec ts;
    clock_gettime(id, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* Benchmark only. Handler wall time includes waiting for the display driver;
 * thread CPU time excludes those stalls and work done by other threads. */
static void profile_pump(uint64_t begin, uint64_t cpu, uint64_t handled, uint64_t cpu_end)
{
    static uint64_t start, wall, busy, rest;
    static uint32_t frames;
    uint64_t end = clock_us(CLOCK_MONOTONIC);
    if (!start || end - start > 2000000) {
        start = end;
        frames = screen_frame_count();
        wall = busy = rest = 0;
        return;
    }
    wall += handled - begin;
    busy += cpu_end - cpu;
    rest += end - handled;
    if (end - start < 1000000) return;
    uint32_t n = screen_frame_count() - frames;
    if (n) fprintf(stderr, "[pump] ms/frame handler=%.2f cpu=%.2f post-render=%.2f\n",
                   wall / (1000.0 * n), busy / (1000.0 * n), rest / (1000.0 * n));
    start = 0;
}

void app_pump(void)
{
    /* LVGL and its EGL context have one owner. Consume input before the
     * refresh timer, never from a socket thread or inside a draw callback. */
    if (!input_dispatch(ui_deck_tick)) ui_deck_tick();
    if (output && output->wants_full_refresh && output->wants_full_refresh())
        screen_invalidate_all();
    bool profile = ui_deck_benchmark_active();
#if HOMECTL_GPU
    if (screen_uses_gpu()) drm_pace_tick();
#endif
    uint64_t begin = profile ? clock_us(CLOCK_MONOTONIC) : 0;
    uint64_t cpu = profile ? clock_us(CLOCK_THREAD_CPUTIME_ID) : 0;
    lv_timer_handler();
    uint64_t handled = profile ? clock_us(CLOCK_MONOTONIC) : 0;
    uint64_t cpu_end = profile ? clock_us(CLOCK_THREAD_CPUTIME_ID) : 0;
    /* A touch received while EGL was busy wins over background updates. */
    input_dispatch(ui_deck_tick);
    apply_config_changes();
    ai_voice_tick();
    tick_plugins();
    if (output && output->tick) output->tick();
    if (profile) profile_pump(begin, cpu, handled, cpu_end);
}

int app_run(const app_config_t *cfg)
{
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    struct sigaction crash = {0};
    crash.sa_sigaction = on_crash;
    crash.sa_flags = SA_SIGINFO;
    sigemptyset(&crash.sa_mask);
    sigaction(SIGSEGV, &crash, NULL);
    sigaction(SIGABRT, &crash, NULL);
    sigaction(SIGBUS, &crash, NULL);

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
    bool ha_live = !cfg->selftest;
    if (ha_live) {
        ha_client_init();
        printer_client_init();
    }

    /* The physical fb slot is driven directly by the Mali GPU through LVGL's
     * Linux DRM/EGL display when that backend was compiled in.  Web-only and
     * self-test runs keep the small software framebuffer, so the GPU renderer
     * is only installed when the physical panel is actually requested. */
    screen_opts_t sopt = {
        .w = cfg->w,
        .h = cfg->h,
        .gpu = HOMECTL_GPU != 0 && cfg->use_gpu && !cfg->selftest &&
               output_list_has(cfg->display, "fb"),
        .rotate = cfg->fb_rotate,
    };
    if (!screen_init(&sopt)) {
        fprintf(stderr, "screen initialization failed\n");
        return 3;
    }
    if (screen_uses_gpu()) {
        power_cpu_boost();
#if HOMECTL_GPU
        drm_pace_set(1);
#endif
    }
    lv_indev_t *indev = input_init(lv_display_get_default());

    /* composition root: the deck only sees page descriptors, never page code */
    build_pages();
    ui_shell_init(cfg->w, cfg->h, page_ptrs, page_count, host.wallpaper);
    ui_hud_init();
    ui_deck_set_indev(indev);

    output_cfg_t oc = {.w = cfg->w,
                       .h = cfg->h,
                       .port = port,
                       .root = cfg->output_root,
                       .upload_max_bytes = CFG.upload_max_bytes,
                       .fb_rotate = cfg->fb_rotate,
                       .fb_device = cfg->fb_device};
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
            uint32_t before = screen_frame_count();
            app_pump();
            /* Don't tack 2 ms onto a rendered frame. An idle iteration still
             * yields, so input polling does not spin at rest. */
            if (screen_frame_count() == before) {
                unsigned wait_us = 2000;
#if HOMECTL_GPU
                if (screen_uses_gpu()) wait_us = drm_pace_idle_us();
#endif
                input_wait(wait_us);
            }
        }
    }
    if (ha_live) {
        printer_client_shutdown();
        ha_client_shutdown();
    }
    ai_voice_shutdown();
    if (output->shutdown) output->shutdown();
    fflush(stdout);
    return rc;
}
