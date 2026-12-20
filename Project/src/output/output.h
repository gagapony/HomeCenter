#ifndef OUTPUT_OUTPUT_H
#define OUTPUT_OUTPUT_H

#include <stdbool.h>
#include <stddef.h>

#include "hal/screen.h"

/* Optional screen outputs. The app only sees `screen_output_t`; adding another
 * one (file dump, vnc, a real panel) means adding a file here and one line in
 * output_create(). */

typedef struct {
    int w, h;
    int port;         /* 0 = disabled */
    const char *root; /* static files dir (web) */
    int upload_max_bytes; /* admin upload limit, 0 = output default */
    int fb_rotate;    /* fb/GPU: clockwise content rotation, -1 = auto */
    const char *fb_device; /* fb: device node, default /dev/fb0 */
} output_cfg_t;

/* "none" is always available. "web" only when built with HOMECTL_WITH_WEB.
 * "fb" writes to a Linux framebuffer device. Several outputs can be combined
 * with commas, e.g. "fb,web". Returns NULL for an unknown name. */
const screen_output_t *output_create(const char *name, const output_cfg_t *cfg);

/* Used when --display is not given. */
const char *output_default_name(void);

/* "none, fb, web" — for --help. */
const char *output_names(void);

/* backend entry points */
const screen_output_t *output_none_create(const output_cfg_t *cfg);
const screen_output_t *output_fb_create(const output_cfg_t *cfg);
const screen_output_t *output_web_create(const output_cfg_t *cfg);

#endif
