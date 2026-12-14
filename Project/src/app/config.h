#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdbool.h>

/* Everything the app needs to start, from env + command line. */
typedef struct {
    int w, h;
    int output_port;         /* passed to the screen output, 0 = off */
    const char *output_root; /* static files for the web output */
    const char *display;     /* screen output name, NULL = default */
    bool selftest;
} app_config_t;

/* 0 = go, 1 = help was printed (exit 0), 2 = bad usage */
int app_config_parse(app_config_t *cfg, int argc, char **argv);
void app_config_usage(const char *argv0);

#endif
