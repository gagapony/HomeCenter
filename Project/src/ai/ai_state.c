#include "ai/ai_state.h"

#include <stdio.h>
#include <string.h>

static ai_state_t state = AI_IDLE;
static char transcript[192];
static char reply[512];
static ai_listener_t listener;

static void notify(void)
{
    if (!listener) return;
    ai_snapshot_t snap = {.state = state, .transcript = transcript, .reply = reply};
    listener(&snap);
}

void ai_init(void)
{
    state = AI_IDLE;
    transcript[0] = '\0';
    reply[0] = '\0';
    notify();
}

void ai_set_listener(ai_listener_t cb)
{
    listener = cb;
    notify();
}

void ai_wake(void)
{
    transcript[0] = '\0';
    reply[0] = '\0';
    state = AI_LISTENING;
    notify();
}

void ai_set_transcript(const char *text)
{
    snprintf(transcript, sizeof(transcript), "%s", text ? text : "");
    notify();
}

void ai_listen_end(void)
{
    state = AI_THINKING;
    notify();
}

void ai_reply(const char *text)
{
    snprintf(reply, sizeof(reply), "%s", text ? text : "");
    state = AI_SPEAKING;
    notify();
}

void ai_speak_end(void)
{
    state = AI_IDLE;
    notify();
}

ai_state_t ai_get_state(void) { return state; }

const char *ai_state_name(ai_state_t s)
{
    switch (s) {
    case AI_LISTENING: return "listening";
    case AI_THINKING: return "thinking";
    case AI_SPEAKING: return "speaking";
    case AI_IDLE:
    default: return "idle";
    }
}
