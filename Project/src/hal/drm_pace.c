/* Observe libdrm's actual flip completions without modifying the LVGL vendor
 * tree. The EGL backend calls drmHandleEvent with a v2 context and a single
 * CRTC. Forward every event to LVGL so it still owns all GBM buffers. */
#include "hal/drm_pace.h"
#include "lvgl.h"
#include <stdio.h>
#include <time.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

int __real_drmHandleEvent(int fd, drmEventContextPtr ctx);
int __real_drmModePageFlip(int fd, uint32_t crtc, uint32_t fb, uint32_t flags, void *data);

static void (*forward_flip)(int, unsigned, unsigned, unsigned, void *);
static uint32_t presents, last_seq, gaps[4];
static int64_t last_us, period_us, next_us;
static unsigned divisor;

static int64_t mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void presented(int fd, unsigned seq, unsigned sec, unsigned usec, void *data)
{
    int64_t stamp = (int64_t)sec * 1000000 + usec;
    uint32_t delta = seq - last_seq;
    if (presents && delta && delta < 120) {
        gaps[delta < 4 ? delta - 1 : 3]++;
        int64_t sample = (stamp - last_us) / delta;
        if (sample > 8000 && sample < 25000)
            period_us = period_us ? (period_us * 7 + sample) / 8 : sample;
    }
    last_us = stamp;
    last_seq = seq;
    presents++;
    forward_flip(fd, seq, sec, usec, data);
}

int __wrap_drmHandleEvent(int fd, drmEventContextPtr ctx)
{
    if (ctx->version != 2 || !ctx->page_flip_handler) return __real_drmHandleEvent(fd, ctx);
    drmEventContext copy = *ctx;
    forward_flip = ctx->page_flip_handler;
    copy.page_flip_handler = presented;
    return __real_drmHandleEvent(fd, &copy);
}

int __wrap_drmModePageFlip(int fd, uint32_t crtc, uint32_t fb, uint32_t flags, void *data)
{
    int64_t now = mono_us();
    if (divisor == 1 && period_us && now >= last_us && now - last_us < 100000) {
        /* Phase lock to scanout, not the (possibly late) CPU wakeup. Begin
         * preparing the next frame while the current flip is still pending.
         * GBM retains ownership of the scanout buffers until completion. */
        next_us = last_us + period_us - period_us / 4;
    } else if (divisor == 2 && period_us && now >= last_us && now - last_us < 100000) {
        /* A cheap page can finish before the intermediate vblank. Don't
         * show it one refresh early and leave the next page up for three. */
        int64_t earliest = last_us + (divisor - 1) * period_us + 300;
        if (earliest > now && earliest - now < period_us) {
            struct timespec ts = {earliest / 1000000, (earliest % 1000000) * 1000};
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
            now = mono_us();
        }
        next_us = last_us + divisor * period_us;
        while (next_us <= now) next_us += period_us;
    } else next_us = 0;
    return __real_drmModePageFlip(fd, crtc, fb, flags, data);
}

void drm_pace_set(unsigned d)
{
    divisor = d;
    next_us = 0;
    /* The long timer is a watchdog. Normal frames are explicitly readied
     * below, without suspending touch, animation or plugin timers. */
    lv_timer_set_period(lv_display_get_refr_timer(lv_display_get_default()),
                        d ? 100 : LV_DEF_REFR_PERIOD);
}

void drm_pace_tick(void)
{
    if (!divisor) return;
    int64_t now = mono_us();
    if (now < next_us) return;
    lv_timer_t *timer = lv_display_get_refr_timer(lv_display_get_default());
    if (lv_timer_get_paused(timer)) return;
    lv_timer_ready(timer);
}

unsigned drm_pace_idle_us(void)
{
    int64_t left = next_us - mono_us();
    return left > 0 && left < 2000 ? (unsigned)left : 2000;
}

uint32_t drm_present_count(void) { return presents; }

void gpu_masks_report(void);

void drm_pace_report(void)
{
    gpu_masks_report();
    fprintf(stderr, "[drm] period=%lldus div=%u gaps=1:%u 2:%u 3:%u 4+:%u\n",
            (long long)period_us, divisor, gaps[0], gaps[1], gaps[2], gaps[3]);
    for (int i = 0; i < 4; i++) gaps[i] = 0;
}
