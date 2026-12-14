#include "hal/input.h"

#include <pthread.h>
#include <string.h>

typedef struct {
    int x, y;
    bool pressed;
} evt_t;

#define QN 32
static evt_t q[QN];
static int q_head, q_tail;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static evt_t last;
static int held;

void input_push(int x, int y, bool pressed)
{
    pthread_mutex_lock(&mu);
    int next = (q_head + 1) % QN;
    if (next != q_tail) { /* drop when the ui thread is not keeping up */
        q[q_head] = (evt_t){x, y, pressed};
        q_head = next;
    }
    pthread_mutex_unlock(&mu);
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    evt_t e;
    int have = 0;
    pthread_mutex_lock(&mu);
    if (q_tail != q_head) {
        e = q[q_tail];
        q_tail = (q_tail + 1) % QN;
        have = 1;
        held = e.pressed;
    }
    pthread_mutex_unlock(&mu);

    if (have) {
        last = e;
        data->continue_reading = (q_tail != q_head);
    }
    (void)indev;
    data->point.x = last.x;
    data->point.y = last.y;
    data->state = held ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

lv_indev_t *input_init(lv_display_t *disp)
{
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_cb);
    lv_indev_set_display(indev, disp);
    return indev;
}
