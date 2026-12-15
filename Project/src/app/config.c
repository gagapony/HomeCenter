#include "app/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "output/output.h"

static int env_int(const char *name, int def)
{
    const char *v = getenv(name);
    return v && *v ? atoi(v) : def;
}

static const char *env_str(const char *name, const char *def)
{
    const char *v = getenv(name);
    return v && *v ? v : def;
}

void app_config_usage(const char *argv0)
{
    printf("usage: %s [options]\n"
           "  --w N          screen width          (HOMECTL_W, default 800)\n"
           "  --h N          screen height         (HOMECTL_H, default 480)\n"
           "  --port N       web output port, 0 = off (HOMECTL_PORT; default: config.json)\n"
           "  --display NAME screen output: %s\n"
           "                 (HOMECTL_DISPLAY, default %s)\n"
           "  --web DIR      static files for the web output (HOMECTL_WEB)\n"
           "  --config-dir D host config dir        (HOMECTL_CONFIG_DIR, default config)\n"
           "  --plugins-dir D plugin dirs            (HOMECTL_PLUGINS_DIR, default plugins)\n"
           "  --selftest     drive the ui with synthetic touches, no viewer\n"
           "  --help\n",
           argv0, output_names(), output_default_name());
}

int app_config_parse(app_config_t *cfg, int argc, char **argv)
{
    cfg->w = env_int("HOMECTL_W", 800);
    cfg->h = env_int("HOMECTL_H", 480);
    cfg->output_port = env_int("HOMECTL_PORT", -1);
    cfg->port_set = cfg->output_port >= 0;
    cfg->output_root = env_str("HOMECTL_WEB", "web");
    cfg->display = env_str("HOMECTL_DISPLAY", NULL);
    cfg->config_dir = env_str("HOMECTL_CONFIG_DIR", "config");
    cfg->plugins_dir = env_str("HOMECTL_PLUGINS_DIR", "plugins");
    cfg->selftest = false;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--w") && i + 1 < argc) cfg->w = atoi(argv[++i]);
        else if (!strcmp(a, "--h") && i + 1 < argc) cfg->h = atoi(argv[++i]);
        else if (!strcmp(a, "--port") && i + 1 < argc) {
            cfg->output_port = atoi(argv[++i]);
            cfg->port_set = true;
        }
        else if (!strcmp(a, "--display") && i + 1 < argc) cfg->display = argv[++i];
        else if (!strcmp(a, "--web") && i + 1 < argc) cfg->output_root = argv[++i];
        else if (!strcmp(a, "--config-dir") && i + 1 < argc) cfg->config_dir = argv[++i];
        else if (!strcmp(a, "--plugins-dir") && i + 1 < argc) cfg->plugins_dir = argv[++i];
        else if (!strcmp(a, "--selftest")) cfg->selftest = true;
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            app_config_usage(argv[0]);
            return 1;
        } else {
            fprintf(stderr, "unknown option: %s\n", a);
            app_config_usage(argv[0]);
            return 2;
        }
    }
    if (cfg->w < 64 || cfg->h < 64 || cfg->w > 4096 || cfg->h > 4096) {
        fprintf(stderr, "unsupported screen size %dx%d\n", cfg->w, cfg->h);
        return 2;
    }
    return 0;
}
