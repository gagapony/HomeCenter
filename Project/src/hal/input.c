#include "hal/input.h"

#include <pthread.h>
#include <string.h>
#include <time.h>

#include "hal/screen.h"

typedef struct {
    int x, y;
    bool pressed;
} evt_t;

#define QN 32
static evt_t q[QN];
static int q_head, q_tail;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static lv_indev_t *pointer;
static evt_t last;
static int held;
static bool ignore;

void input_push(int x, int y, bool pressed)
{
    /* Input providers speak logical UI coordinates.  When the physical panel
     * is driven by the rotated GPU/DRM display, LVGL expects the pointer in
     * the panel's native (portrait) coordinate system and rotates it itself.
     * Undo the clockwise content rotation here so touch land on the right
     * widget. */
    int rot = screen_gpu_rotation();
    if (rot) {
        int w = screen_w(), h = screen_h();
        int pw = (rot == 90 || rot == 270) ? h : w;
        int ph = (rot == 90 || rot == 270) ? w : h;
        int rx = x, ry = y;
        switch (rot) {
        case 90: rx = pw - 1 - y; ry = x; break;
        case 180: rx = pw - 1 - x; ry = ph - 1 - y; break;
        case 270: rx = y; ry = ph - 1 - x; break;
        default: break;
        }
        if (rx < 0) rx = 0;
        if (ry < 0) ry = 0;
        if (rx >= pw) rx = pw - 1;
        if (ry >= ph) ry = ph - 1;
        x = rx;
        y = ry;
    }

    pthread_mutex_lock(&mu);
    if (!ignore) {
        int next = (q_head + 1) % QN;
        int prev = (q_head + QN - 1) % QN;
        int before = (prev + QN - 1) % QN;
        /* Keep the down coordinate and the latest move, never a backlog of
         * stale moves. A release must survive even a saturated queue. */
        if (pressed && q_head != q_tail && q[prev].pressed &&
            (prev == q_tail ? held : q[before].pressed)) {
            q[prev] = (evt_t){x, y, true};
        } else if (next != q_tail) {
            q[q_head] = (evt_t){x, y, pressed};
            q_head = next;
        } else if (!pressed) {
            q[prev] = (evt_t){x, y, false};
        }
        pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&mu);
}

void input_set_ignore(bool value)
{
    pthread_mutex_lock(&mu);
    ignore = value;
    pthread_mutex_unlock(&mu);
}

void input_reset(void)
{
    pthread_mutex_lock(&mu);
    q_head = q_tail = 0;
    held = 0;
    last.x = last.y = 0;
    pthread_mutex_unlock(&mu);
}

void input_wait(unsigned timeout_us)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += timeout_us * 1000L;
    if (t.tv_nsec >= 1000000000) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000;
    }
    pthread_mutex_lock(&mu);
    if (q_tail == q_head) pthread_cond_timedwait(&wake, &mu, &t);
    pthread_mutex_unlock(&mu);
}

bool input_dispatch(void (*after_sample)(void))
{
    bool handled = false;
    for (int i = 0; pointer && i < 8; i++) {
        pthread_mutex_lock(&mu);
        if (q_tail == q_head) {
            pthread_mutex_unlock(&mu);
            break;
        }
        last = q[q_tail];
        q_tail = (q_tail + 1) % QN;
        held = last.pressed;
        pthread_mutex_unlock(&mu);
        lv_indev_read(pointer);
        lv_timer_t *timer = lv_indev_get_read_timer(pointer);
        if (timer) lv_timer_reset(timer);
        after_sample();
        handled = true;
    }
    return handled;
}

/* The periodic LVGL timer still drives long presses and scroll inertia,
 * but it must never drain the queue behind the recognizer's back. */
static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->continue_reading = false;
    data->point.x = last.x;
    data->point.y = last.y;
    data->state = held ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

lv_indev_t *input_init(lv_display_t *disp)
{
    lv_indev_t *indev = lv_indev_create();
    pointer = indev;
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_cb);
    lv_indev_set_display(indev, disp);
    lv_timer_t *rt = lv_indev_get_read_timer(indev);
    if (rt) lv_timer_set_period(rt, 8);
    return indev;
}
