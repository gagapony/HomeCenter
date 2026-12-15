#ifndef HAL_AUDIO_H
#define HAL_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Microphone + wake-word boundary. Everything above this header only sees
 * PCM frames (16 kHz mono s16le) and a wake callback. The hardware backend is
 * selected at compile time (HOMECTL_AUDIO_HW):
 *   0 -> hal/audio_hw_mock.c  (simulator: tap the pet = wake word, sine "speech")
 *   1 -> hal/audio_hw_arm.c   (board: mic capture + local KWS, e.g. sherpa-onnx)
 * VAD, WAV wrapping and upload live above, in hal/audio.c and ai/ai_voice.c. */

#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_MAX_RECORD_MS 5000

typedef void (*audio_wake_cb_t)(void);

/* wake_word: local KWS keyword (config/ai.json "wake_word"); mock ignores it. */
bool audio_init(const char *wake_word);
void audio_shutdown(void);
const char *audio_backend_name(void);

void audio_set_wake_cb(audio_wake_cb_t cb);
void audio_poll(void); /* call from the main loop (lvgl thread) */

/* Software wake (pet tap in the simulator); goes through the same pipeline. */
void audio_simulate_wake(void);

bool audio_record_start(void);
/* 1 = still recording, 0 = finished (pcm/samples valid until next start),
 * -1 = not recording. */
int audio_record_poll(const int16_t **pcm, size_t *samples);
void audio_record_stop(bool discard);
bool audio_is_recording(void);

/* Playback of mono s16le PCM at sample_rate. Non-blocking: the backend reads
 * `pcm` until audio_play_busy() is false or audio_play_stop(), so the caller
 * keeps the buffer alive. Returns false when the backend has no output
 * device (caller falls back to the old timed speaking state). */
bool audio_play_start(const int16_t *pcm, size_t samples, uint32_t sample_rate);
bool audio_play_busy(void);
void audio_play_stop(void);

#endif
