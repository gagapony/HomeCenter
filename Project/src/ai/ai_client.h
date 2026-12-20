#ifndef AI_CLIENT_H
#define AI_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Tiny HTTP client for the ai bridge (LAN, one job queue at a time).
 * Requests run on a worker thread; results are delivered from
 * ai_client_poll() on the lvgl thread, so no lvgl call happens off-thread. */

/* ok=false on network/HTTP failure; reply is the answer (or the raw JSON body
 * for ai_client_weather); transcript is the recognized text for /listen. */
typedef void (*ai_client_cb_t)(bool ok, const char *reply, const char *transcript);
/* TTS audio: mono s16le WAV bytes, valid only during the callback. */
typedef void (*ai_client_tts_cb_t)(bool ok, const uint8_t *data, size_t len);

/* Bridge base url: config/ai.json "bridge" if set, else HOMECTL_BRIDGE. */
const char *ai_client_url(void);

/* Generic bridge request used by other services in ai/ (for example the HA
 * entity cache). Runs synchronously on the calling worker thread.
 * out is malloc'd and must be freed by the caller; max_body caps the response. */
bool ai_client_http(const char *method, const char *path, const char *content_type,
                    const void *body, size_t body_len, uint8_t **out, size_t *out_len,
                    size_t max_body);

bool ai_client_ask(const char *text, ai_client_cb_t cb);
bool ai_client_listen(const void *wav, size_t len, ai_client_cb_t cb);
bool ai_client_weather(ai_client_cb_t cb); /* cb.reply = raw /weather JSON */
bool ai_client_tts(const char *text, ai_client_tts_cb_t cb); /* POST /tts -> wav */
/* Drop a pending/delivered weather result (e.g. the AI page is being unloaded). */
void ai_client_cancel_weather(void);

/* Call once per ui tick / timer. */
void ai_client_poll(void);

/* Extract a JSON string value for `key` (handles \" and \n). */
bool ai_json_string(const char *body, const char *key, char *out, size_t cap);

#endif
