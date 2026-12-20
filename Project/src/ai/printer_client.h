#ifndef AI_PRINTER_CLIENT_H
#define AI_PRINTER_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Direct Bambu LAN printer snapshot, refreshed through the local bridge.
 * The bridge owns MQTT/TLS, camera, FTPS and the access code; the UI only
 * reads this lock-protected snapshot and queues commands. */

typedef struct {
    bool online;
    bool configured;
    bool has_data;
    char state[24];
    int progress;
    int remaining;
    int layer;
    int layers;
    char job[160];
    char gcode_file[192];
    int plate;
    int nozzle, nozzle_target;
    int bed, bed_target;
    int chamber;
    int fan_part, fan_aux, fan_chamber;
    int speed;
    bool light;
    int print_error;
    int wifi;
    int ams_temp;
    char filament[48];
    char last_command[32];
    char last_result[32];
    char last_error[192];
    bool needs_developer_mode;
    char model[48];
    char ip[64];
    char serial[80];
    char task_id[64];
    bool cover_ready;
    bool can_pause, can_resume, can_stop, can_move, can_extrude;
    bool can_temp, can_fan, can_speed, can_light, can_calibrate;
    bool cap_mqtt_homing, cap_mqtt_axis, cap_mqtt_bed_temp;
} printer_state_t;

void printer_client_init(void);
void printer_client_shutdown(void);

bool printer_client_reachable(void);  /* bridge answered at least once */
bool printer_client_online(void);     /* printer MQTT is connected */
bool printer_client_configured(void);
bool printer_client_has_data(void);
uint32_t printer_client_revision(void);
bool printer_client_snapshot(printer_state_t *out);

/* Queue a JSON control object for POST /printer/command. Returns false when
 * the queue is full or the client is not running. */
bool printer_client_command(const char *json);

#endif
