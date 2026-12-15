#include "app/selftest.h"

#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "app/app.h"
#include "hal/input.h"
#include "hal/screen.h"
#include "ui/core/stage.h"

typedef struct {
    int delay; /* ms after the previous step */
    int op;
    int a, b; /* nav item index (-1 = last) or permille coordinates */
    int expect;
} step_t;

enum { OP_CHECK, OP_NAV_DOWN, OP_NAV_UP, OP_TAP_DOWN, OP_TAP_UP, OP_DRAWN, OP_END };

static const step_t steps[] = {
    {150, OP_DRAWN, 0, 0, 0},
    {0, OP_CHECK, 0, 0, 0}, /* starts on the first page */

    /* sidebar tap -> second page (also exercises real input routing) */
    {0, OP_NAV_DOWN, 1, 0, 0},
    {40, OP_NAV_UP, 1, 0, 0},
    {250, OP_CHECK, 0, 0, 1},

    /* back to the first page */
    {0, OP_NAV_DOWN, 0, 0, 0},
    {40, OP_NAV_UP, 0, 0, 0},
    {250, OP_CHECK, 0, 0, 0},

    /* last sidebar entry (expect -1 = last page) */
    {0, OP_NAV_DOWN, -1, 0, 0},
    {40, OP_NAV_UP, -1, 0, 0},
    {250, OP_CHECK, 0, 0, -1},

    /* tapping the page area must not change the selection */
    {0, OP_TAP_DOWN, 700, 700, 0},
    {40, OP_TAP_UP, 700, 700, 0},
    {250, OP_CHECK, 0, 0, -1},
    {0, OP_END, 0, 0, 0},
};

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void nav_point(int idx, int *x, int *y)
{
    if (idx < 0) idx = ui_stage_count() - 1;
    ui_stage_item_center(idx, x, y);
}

int selftest_run(void)
{
    const int nsteps = (int)(sizeof(steps) / sizeof(steps[0]));
    const int w = screen_w(), h = screen_h();
    int fails = 0, idx = 0;
    uint32_t t0 = now_ms(), since = t0;

    while (!app_should_quit() && idx < nsteps) {
        app_pump();
        uint32_t t = now_ms();
        if (t - t0 > 20000) {
            printf("FAIL timeout\n");
            fails++;
            break;
        }
        if (t - since < (uint32_t)steps[idx].delay) {
            usleep(2000);
            continue;
        }
        const step_t *s = &steps[idx++];
        since = t;
        int x = s->a * w / 1000, y = s->b * h / 1000;

        switch (s->op) {
        case OP_NAV_DOWN:
        case OP_NAV_UP:
            nav_point(s->a, &x, &y);
            input_push(x, y, s->op == OP_NAV_DOWN);
            break;
        case OP_TAP_DOWN:
        case OP_TAP_UP:
            input_push(x, y, s->op == OP_TAP_DOWN);
            break;
        case OP_CHECK: {
            int f = ui_stage_current();
            int want = s->expect < 0 ? ui_stage_count() - 1 : s->expect;
            if (f != want) {
                printf("FAIL page=%d want %d\n", f, want);
                fails++;
            }
            break;
        }
        case OP_DRAWN: {
            const uint16_t *fb = screen_fb();
            long nz = 0;
            for (long i = 0; i < (long)w * h; i++)
                if (fb[i]) nz++;
            if (nz < (long)w * h / 100) {
                printf("FAIL screen not drawn (%ld pixels)\n", nz);
                fails++;
            }
            break;
        }
        case OP_END:
        default:
            break;
        }
    }

    if (fails) printf("SELFTEST FAIL (%d)\n", fails);
    else printf("SELFTEST PASS %dx%d, %d pages\n", w, h, ui_stage_count());
    return fails ? 1 : 0;
}
