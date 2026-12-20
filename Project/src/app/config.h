#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdbool.h>

/* Everything the app needs to start, from env + command line. */
typedef struct {
    int w, h;
    int output_port;         /* web output port, 0 = off; -1 = from host config */
    bool port_set;           /* true when --port / HOMECTL_PORT was given */
    const char *output_root; /* static files for the web output */
    const char *display;     /* screen output name, NULL = default */
    const char *config_dir;  /* host config dir (config/config.json) */
    const char *plugins_dir; /* plugin dirs (plugins/@owner/name/) */
    int fb_rotate;           /* fb/GPU display: clockwise rotation, -1 = auto */
    const char *fb_device;   /* fb output device node */
    bool use_gpu;            /* use the Mali/NanoVG DRM display for fb when built in */
    bool selftest;
} app_config_t;

/* 0 = go, 1 = help was printed (exit 0), 2 = bad usage */
int app_config_parse(app_config_t *cfg, int argc, char **argv);
void app_config_usage(const char *argv0);

#endif
