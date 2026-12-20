#ifndef HAL_SCREEN_H
#define HAL_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* The display driver: one RGB565 framebuffer + the lvgl display.
 *
 * Where those pixels go is somebody else's problem: an optional `screen_output`
 * can be attached (browser stream, debug file, nothing). The ui and the main
 * loop never know which one, or whether there is one at all. */
typedef struct screen_output {
    const char *name;
    /* Pixels for `area` just changed in the framebuffer (lvgl thread). */
    void (*damage)(const lv_area_t *area);
    /* Called once per main loop iteration, after rendering. */
    void (*tick)(void);
    /* Non-zero when the output wants a complete repaint (e.g. a new viewer). */
    bool (*wants_full_refresh)(void);
    /* Optional cleanup on exit. */
    void (*shutdown)(void);
} screen_output_t;

/* Display backend selection.  gpu is only honoured in builds that contain the
 * Mali/NanoVG DRM backend; rotate is the clockwise content rotation
 * (0/90/180/270, -1 = infer from the native panel mode). */
typedef struct {
    int w, h;
    bool gpu;
    int rotate;
} screen_opts_t;

bool screen_init(const screen_opts_t *opts);
void screen_set_output(const screen_output_t *out);
void screen_invalidate_all(void);

/* True when the display is being driven directly by the GPU/DRM backend. */
bool screen_uses_gpu(void);
/* Resolved clockwise content rotation of the GPU backend, 0 otherwise. */
int screen_gpu_rotation(void);

uint16_t *screen_fb(void);
int screen_w(void);
int screen_h(void);
uint32_t screen_frame_count(void);

#endif
