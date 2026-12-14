#ifndef AI_STATE_H
#define AI_STATE_H

#include <stdbool.h>

/* Assistant state machine. Owned by src/ai, drawn by src/ui/pages/ai.
 * Everything that drives it (wake word, VAD, bridge answers, TTS) lives
 * outside the page: the page only listens. */
typedef enum { AI_IDLE, AI_LISTENING, AI_THINKING, AI_SPEAKING } ai_state_t;

typedef struct {
    ai_state_t state;
    const char *transcript; /* what the user said, "" when unknown */
    const char *reply;      /* last answer, "" when none */
} ai_snapshot_t;

typedef void (*ai_listener_t)(const ai_snapshot_t *snap);

void ai_init(void);
void ai_set_listener(ai_listener_t cb);

void ai_wake(void);                  /* wake word hit (or simulated tap) */
void ai_set_transcript(const char *text);
void ai_listen_end(void);            /* end of speech (VAD) -> thinking */
void ai_reply(const char *text);     /* answer ready -> speaking */
void ai_speak_end(void);             /* playback finished -> idle */

ai_state_t ai_get_state(void);
const char *ai_state_name(ai_state_t s);

#endif
