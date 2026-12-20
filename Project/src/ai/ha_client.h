#ifndef AI_HA_CLIENT_H
#define AI_HA_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Cached Home Assistant entity snapshot, refreshed from the bridge.
 * The worker thread only talks to the bridge; UI pages read the snapshot on
 * the LVGL thread through the accessors below. */

typedef struct {
    char entity_id[96];
    char name[128];
    char state[64];
    char unit[24];
    char domain[24];
    int brightness;            /* 0..255, -1 when unknown */
    int color_temp_kelvin;
    int min_kelvin, max_kelvin;
    bool supports_brightness;
    bool supports_color_temp;
} ha_entity_t;

void ha_client_init(void);
void ha_client_shutdown(void);

bool ha_client_online(void);
uint32_t ha_client_revision(void); /* changes when the entity set/names change */
size_t ha_client_count(void);
bool ha_client_at(size_t index, ha_entity_t *out);
bool ha_client_get(const char *entity_id, ha_entity_t *out);

/* Asynchronous service call: on/off/toggle (and the bridge's other actions). */
bool ha_client_execute(const char *entity_id, const char *action, const char *value);

#endif
