/* Simulator audio backend (HOMECTL_AUDIO_HW=0): no microphone, no KWS.
 * "Wake" comes from audio_simulate_wake(); recording yields a 1.2 s 440 Hz
 * tone followed by silence so the shared VAD in audio.c ends the turn. */
#include "hal/audio_hw.h"

#include <math.h>
#include <time.h>

#include "hal/audio.h"

#define MOCK_TONE_MS 1200
#define MOCK_FRAME_MS 20
#define MOCK_AMPLITUDE 6000.0
#define MOCK_HZ 440.0

static uint32_t next_ms;
static int emitted;
static uint32_t play_until_ms;

static uint32_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

bool audio_hw_init(const char *wake_word) { (void)wake_word; return true; }
void audio_hw_shutdown(void) {}
const char *audio_hw_name(void) { return "mock"; }
bool audio_hw_wake_poll(void) { return false; }

void audio_hw_record_start(void)
{
    emitted = 0;
    next_ms = mono_ms();
}

int audio_hw_read(int16_t *out, int max)
{
    uint32_t now = mono_ms();
    if ((int32_t)(now - next_ms) < 0) return 0; /* pace in real time */
    next_ms += MOCK_FRAME_MS;
    int n = AUDIO_SAMPLE_RATE * MOCK_FRAME_MS / 1000;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) {
        int at = emitted + i;
        int at_ms = at * 1000 / AUDIO_SAMPLE_RATE;
        if (at_ms < MOCK_TONE_MS) {
            double t = (double)at / (double)AUDIO_SAMPLE_RATE;
            out[i] = (int16_t)(MOCK_AMPLITUDE * sin(2.0 * 3.141592653589793 * MOCK_HZ * t));
        } else {
            out[i] = 0;
        }
    }
    emitted += n;
    return n;
}

bool audio_hw_play_start(const int16_t *pcm, size_t samples, uint32_t sample_rate)
{
    if (!pcm || !samples || !sample_rate) return false;
    uint32_t ms = (uint32_t)(samples * 1000u / sample_rate);
    if (ms < 80) ms = 80;
    play_until_ms = mono_ms() + ms;
    return true;
}

bool audio_hw_play_busy(void) { return (int32_t)(play_until_ms - mono_ms()) > 0; }

void audio_hw_play_stop(void) { play_until_ms = 0; }
