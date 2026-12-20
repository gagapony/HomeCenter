#ifndef HAL_POWER_H
#define HAL_POWER_H

/* The GPU page-motion path is CPU-bound on this board and the default
 * interactive governor stays too low for it.  Put the CPU cpufreq policies
 * into performance mode for the lifetime of the app.  HOMECTL_CPU_PERF=0
 * disables this. */
void power_cpu_boost(void);
void power_cpu_restore(void);

#endif
