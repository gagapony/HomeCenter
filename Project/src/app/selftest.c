#include "app/selftest.h"

#include <math.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "app/app.h"
#include "hal/input.h"
#include "hal/screen.h"
#include "ui/core/deck.h"

typedef struct {
    int delay; /* ms after the previous step */
    int op;
    int x, y;  /* permille of the screen */
    int expect;
} step_t;

enum { OP_CHECK, OP_ZOOM, OP_PRESS, OP_MOVE, OP_RELEASE, OP_DRAWN, OP_END };

static const step_t steps[] = {
    {150, OP_DRAWN, 0, 0, 0},
    {0, OP_CHECK, 0, 0, 0}, /* starts on the first page, fullscreen */
    {0, OP_ZOOM, 0, 0, 0},

    /* swipe left -> next page, card deck only while the finger is down */
    {0, OP_PRESS, 800, 500, 0},
    {30, OP_MOVE, 480, 500, 0},
    {30, OP_MOVE, 300, 500, 0},
    {250, OP_ZOOM, 0, 0, 1000},
    {0, OP_RELEASE, 300, 500, 0},
    {500, OP_CHECK, 0, 0, 1}, /* snapped to page 2 */
    {300, OP_ZOOM, 0, 0, 0},  /* and grown back to fullscreen */

    /* swipe right -> back */
    {0, OP_PRESS, 200, 500, 0},
    {30, OP_MOVE, 520, 500, 0},
    {30, OP_MOVE, 800, 500, 0},
    {30, OP_RELEASE, 800, 500, 0},
    {500, OP_CHECK, 0, 0, 0},

    /* bottom band: scrub left to right -> last page (expect -1 = last) */
    {0, OP_PRESS, 25, 960, 0},
    {30, OP_MOVE, 500, 960, 0},
    {30, OP_MOVE, 990, 960, 0},
    {30, OP_RELEASE, 990, 960, 0},
    {600, OP_CHECK, 0, 0, -1},

    /* a plain tap must not change page */
    {0, OP_PRESS, 500, 500, 0},
    {40, OP_RELEASE, 500, 500, 0},
    {400, OP_CHECK, 0, 0, -1},
    {0, OP_END, 0, 0, 0},
};

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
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
        int x = s->x * w / 1000, y = s->y * h / 1000;

        switch (s->op) {
        case OP_PRESS:
        case OP_MOVE:
            input_push(x, y, true);
            break;
        case OP_RELEASE:
            input_push(x, y, false);
            break;
        case OP_CHECK: {
            int f = ui_deck_focus();
            int want = s->expect < 0 ? ui_deck_count() - 1 : s->expect;
            if (f != want) {
                printf("FAIL focus=%d want %d\n", f, want);
                fails++;
            }
            break;
        }
        case OP_ZOOM: {
            int z = (int)(ui_deck_zoom() * 1000.0f + 0.5f);
            if (z > s->expect + 60 || z < s->expect - 60) {
                printf("FAIL zoom=%d want %d\n", z, s->expect);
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
    else printf("SELFTEST PASS %dx%d, %d pages\n", w, h, ui_deck_count());
    return fails ? 1 : 0;
}
