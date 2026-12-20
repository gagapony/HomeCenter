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
    {"fb", output_fb_create},
#if HAVE_WEB
    {"web", output_web_create},
#endif
};

static const screen_output_t *create_one(const char *name, const output_cfg_t *cfg)
{
    for (unsigned i = 0; i < sizeof(defs) / sizeof(defs[0]); i++)
        if (!strcmp(defs[i].name, name)) return defs[i].create(cfg);
    return NULL;
}

/* Several outputs can be driven from one app instance, e.g. "--display fb,web":
 * the physical panel and a browser viewer see and control the same UI. The
 * screen_output_t callbacks have no user-data pointer, so the composite keeps
 * its children in a file-static table; the app only ever creates one output. */
#define OUTPUT_MAX_PARTS 4
static const screen_output_t *parts[OUTPUT_MAX_PARTS];
static int parts_n;

static void parts_damage(const lv_area_t *area)
{
    for (int i = 0; i < parts_n; i++)
        if (parts[i]->damage) parts[i]->damage(area);
}

static void parts_tick(void)
{
    for (int i = 0; i < parts_n; i++)
        if (parts[i]->tick) parts[i]->tick();
}

static bool parts_wants_full_refresh(void)
{
    bool want = false;
    for (int i = 0; i < parts_n; i++)
        if (parts[i]->wants_full_refresh && parts[i]->wants_full_refresh()) want = true;
    return want;
}

static void parts_shutdown(void)
{
    for (int i = parts_n - 1; i >= 0; i--)
        if (parts[i]->shutdown) parts[i]->shutdown();
    parts_n = 0;
}

static const screen_output_t composite_output = {
    .name = "composite",
    .damage = parts_damage,
    .tick = parts_tick,
    .wants_full_refresh = parts_wants_full_refresh,
    .shutdown = parts_shutdown,
};

static const screen_output_t *create_composite(const char *names, const output_cfg_t *cfg)
{
    parts_n = 0;
    const char *p = names;
    while (true) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == 0 || len >= 32) goto fail;

        char name[32];
        memcpy(name, p, len);
        name[len] = 0;

        const screen_output_t *o = create_one(name, cfg);
        if (!o) goto fail;
        if (parts_n >= OUTPUT_MAX_PARTS) {
            if (o->shutdown) o->shutdown();
            goto fail;
        }
        parts[parts_n++] = o;

        if (!comma) break;
        p = comma + 1;
    }
    if (parts_n == 1) return parts[0];
    return &composite_output;

fail:
    parts_shutdown();
    return NULL;
}

const screen_output_t *output_create(const char *name, const output_cfg_t *cfg)
{
    if (!name || !*name) name = output_default_name();
    if (strchr(name, ',')) return create_composite(name, cfg);
    return create_one(name, cfg);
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
    return "none, fb, web";
#else
    return "none, fb";
#endif
}
