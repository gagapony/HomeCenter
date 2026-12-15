#ifndef HAL_AUDIO_HW_H
#define HAL_AUDIO_HW_H

#include <stdbool.h>
#include <stdint.h>

/* Contract between hal/audio.c and the compile-time backend:
 * audio_hw_mock.c (HOMECTL_AUDIO_HW=0) or audio_hw_arm.c (HOMECTL_AUDIO_HW=1). */

bool audio_hw_init(const char *wake_word);
void audio_hw_shutdown(void);
const char *audio_hw_name(void);

/* Non-blocking: true once when the wake word was recognized. */
bool audio_hw_wake_poll(void);

void audio_hw_record_start(void);
/* Non-blocking microphone read: samples written, 0 = none yet, <0 = error. */
int audio_hw_read(int16_t *out, int max);

#endif
