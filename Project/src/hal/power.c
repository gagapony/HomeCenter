#include "hal/power.h"

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CPUFREQ_ROOT "/sys/devices/system/cpu/cpufreq"
#define MAX_POLICIES 8

struct saved_policy {
    char path[320];
    char governor[32];
};

static struct saved_policy saved[MAX_POLICIES];
static int saved_count;
static bool boosted;

void power_cpu_boost(void)
{
    if (boosted) return;
    const char *opt = getenv("HOMECTL_CPU_PERF");
    if (opt && !strcmp(opt, "0")) return;

    DIR *d = opendir(CPUFREQ_ROOT);
    if (!d) {
        fprintf(stderr, "[power] cannot open %s\n", CPUFREQ_ROOT);
        return;
    }

    int policies = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "policy", 6) != 0) continue;
        char path[320];
        snprintf(path, sizeof(path), "%s/%s/scaling_governor", CPUFREQ_ROOT, de->d_name);
        char gov[32] = {0};
        FILE *r = fopen(path, "r");
        if (!r) continue;
        if (!fgets(gov, sizeof(gov), r)) {
            fclose(r);
            continue;
        }
        fclose(r);
        char *nl = strchr(gov, '\n');
        if (nl) *nl = 0;
        if (saved_count < MAX_POLICIES) {
            snprintf(saved[saved_count].path, sizeof(saved[saved_count].path), "%s", path);
            snprintf(saved[saved_count].governor, sizeof(saved[saved_count].governor), "%s", gov);
        }
        FILE *f = fopen(path, "w");
        if (!f) continue;
        if (fputs("performance", f) >= 0) {
            policies++;
            if (saved_count < MAX_POLICIES) saved_count++;
        }
        fclose(f);
    }
    closedir(d);

    if (policies > 0) {
        boosted = true;
        atexit(power_cpu_restore);
        fprintf(stderr, "[power] CPU governor: performance (%d policy)\n", policies);
    } else {
        fprintf(stderr, "[power] CPU governor: could not set performance\n");
    }
}

void power_cpu_restore(void)
{
    for (int i = 0; i < saved_count; i++) {
        FILE *f = fopen(saved[i].path, "w");
        if (f) {
            fputs(saved[i].governor, f);
            fclose(f);
        }
    }
    saved_count = 0;
    boosted = false;
}
