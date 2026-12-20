#ifndef HC_DRM_PACE_H
#define HC_DRM_PACE_H

#include <stdint.h>

/* All calls including DRM callbacks run on the LVGL owner thread. */
void drm_pace_set(unsigned divisor);
void drm_pace_tick(void);
unsigned drm_pace_idle_us(void);
uint32_t drm_present_count(void);
void drm_pace_report(void);

#endif
