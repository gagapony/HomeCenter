#ifndef AI_CLIENT_H
#define AI_CLIENT_H

#include <stdbool.h>

/* Tiny HTTP client for the ai bridge (PLAN: ask the bridge a question).
 * Runs the request on a worker thread; the answer is picked up from the
 * main loop with ai_client_poll(), so no lvgl call ever happens off-thread. */

typedef void (*ai_client_cb_t)(bool ok, const char *reply);

const char *ai_client_url(void);

/* Ask in the background. `cb` runs from ai_client_poll() (main thread). */
void ai_client_ask(const char *text, ai_client_cb_t cb);

/* Call once per ui tick / timer. */
void ai_client_poll(void);

#endif
