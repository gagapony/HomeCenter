#ifndef AI_VOICE_H
#define AI_VOICE_H

/* Voice pipeline: wake word -> record (VAD) -> upload WAV to bridge /listen
 * (ASR + answer) -> speaking -> idle. Ticked from app_pump on the lvgl thread. */

void ai_voice_init(void);
void ai_voice_shutdown(void);
void ai_voice_tick(void);

/* Software wake (pet tap / simulator); runs the same pipeline as the KWS. */
void ai_voice_trigger(void);

/* Re-read config/ai.json (wake word) and restart the audio backend when idle. */
void ai_voice_apply_config(void);

#endif
