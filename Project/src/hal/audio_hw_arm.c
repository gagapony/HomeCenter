/* Hardware audio/KWS backend (build with -DHOMECTL_AUDIO_HW=ON, i.e. the
 * HOMECTL_AUDIO_HW compile macro = 1). Everything above it (VAD, WAV, upload,
 * state machine, UI) is shared with the simulator.
 *
 * TODO(arm): replace these bodies with the board's microphone capture (ALSA
 * or I2S DMA) and the local wake-word engine (e.g. sherpa-onnx KWS for the
 * wake word configured in config/ai.json). Only these five functions are
 * hardware-specific. */
#include "hal/audio_hw.h"

#include <stdio.h>

static bool recording;

bool audio_hw_init(const char *wake_word)
{
    printf("[audio] arm backend: wire ALSA/I2S capture + KWS here (wake word: %s)\n",
           wake_word ? wake_word : "");
    return true;
}

void audio_hw_shutdown(void) { recording = false; }

const char *audio_hw_name(void) { return "arm-stub"; }

bool audio_hw_wake_poll(void)
{
    /* TODO(arm): run the KWS engine on the capture stream, return true once
     * when the wake word is detected. */
    return false;
}

void audio_hw_record_start(void) { recording = true; }

int audio_hw_read(int16_t *out, int max)
{
    /* TODO(arm): read up to `max` mono 16 kHz s16le samples (non-blocking,
     * 0 when no frame is ready yet). */
    (void)out;
    (void)max;
    (void)recording;
    return 0;
}

bool audio_hw_play_start(const int16_t *pcm, size_t samples, uint32_t sample_rate)
{
    /* TODO(arm): play PCM through ALSA or I2S/DAC; return true and keep
     * audio_hw_play_busy() true until the buffer has been played. */
    (void)pcm;
    (void)samples;
    (void)sample_rate;
    return false;
}

bool audio_hw_play_busy(void) { return false; }

void audio_hw_play_stop(void) {}
