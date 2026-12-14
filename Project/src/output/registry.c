/* The backend table. This is the only place that changes when a backend is
 * added or left out of the build. */
#include <string.h>

#include "output/output.h"

#ifdef HOMECTL_WITH_WEB
#define HAVE_WEB 1
#else
#define HAVE_WEB 0
#endif

static const struct {
    const char *name;
    const screen_output_t *(*create)(const output_cfg_t *);
} defs[] = {
    {"none", output_none_create},
#if HAVE_WEB
    {"web", output_web_create},
#endif
};

const screen_output_t *output_create(const char *name, const output_cfg_t *cfg)
{
    if (!name || !*name) name = output_default_name();
    for (unsigned i = 0; i < sizeof(defs) / sizeof(defs[0]); i++)
        if (!strcmp(defs[i].name, name)) return defs[i].create(cfg);
    return NULL;
}

const char *output_default_name(void)
{
#if HAVE_WEB
    return "web";
#else
    return "none";
#endif
}

const char *output_names(void)
{
#if HAVE_WEB
    return "none, web";
#else
    return "none";
#endif
}
