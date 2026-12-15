#include "hal/audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "hal/audio_hw.h"

/* Energy VAD, evaluated on the captured PCM frames. */
#define AUDIO_READ_CHUNK 320            /* 20 ms @ 16 kHz */
#define AUDIO_VAD_RMS 600               /* int16 RMS above which a frame counts as speech */
#define AUDIO_MIN_RECORD_MS 600         /* ignore leading silence for at least this long */
#define AUDIO_SILENCE_MS 500            /* stop after this much trailing silence */
#define AUDIO_WAKE_POLL_MS 20           /* hardware wake-word poll interval */

static int16_t rec_buf[AUDIO_SAMPLE_RATE * AUDIO_MAX_RECORD_MS / 1000];
static size_t rec_n;
static bool recording;
static int silence_ms;
static audio_wake_cb_t wake_cb;
static bool simulated_wake;
static uint32_t last_wake_poll;

static uint32_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

bool audio_init(const char *wake_word)
{
    rec_n = 0;
    recording = false;
    simulated_wake = false;
    last_wake_poll = 0;
    bool ok = audio_hw_init(wake_word);
    printf("[audio] backend=%s init=%s\n", audio_backend_name(), ok ? "ok" : "failed");
    return ok;
}

void audio_shutdown(void)
{
    recording = false;
    wake_cb = NULL;
    audio_hw_shutdown();
}

const char *audio_backend_name(void) { return audio_hw_name(); }

void audio_set_wake_cb(audio_wake_cb_t cb) { wake_cb = cb; }

void audio_simulate_wake(void) { simulated_wake = true; }

void audio_poll(void)
{
    bool wake = false;
    if (simulated_wake) {
        simulated_wake = false;
        wake = true;
    }
    uint32_t now = mono_ms();
    if (!wake && now - last_wake_poll >= AUDIO_WAKE_POLL_MS) {
        last_wake_poll = now;
        wake = audio_hw_wake_poll();
    }
    if (wake && wake_cb) wake_cb();
}

bool audio_record_start(void)
{
    if (recording) return false;
    rec_n = 0;
    silence_ms = 0;
    recording = true;
    audio_hw_record_start();
    return true;
}

bool audio_is_recording(void) { return recording; }

void audio_record_stop(bool discard)
{
    recording = false;
    if (discard) rec_n = 0;
}

bool audio_play_start(const int16_t *pcm, size_t samples, uint32_t sample_rate)
{
    return audio_hw_play_start(pcm, samples, sample_rate);
}

bool audio_play_busy(void) { return audio_hw_play_busy(); }

void audio_play_stop(void) { audio_hw_play_stop(); }

int audio_record_poll(const int16_t **pcm, size_t *samples)
{
    if (!recording) return -1;
    const size_t cap = sizeof(rec_buf) / sizeof(rec_buf[0]);
    while (rec_n < cap) {
        int want = AUDIO_READ_CHUNK;
        if ((size_t)want > cap - rec_n) want = (int)(cap - rec_n);
        int got = audio_hw_read(rec_buf + rec_n, want);
        if (got < 0) {
            recording = false;
            return -1;
        }
        if (got == 0) return 1; /* wait for the next frame */
        uint64_t sumsq = 0;
        for (int i = 0; i < got; i++) {
            int32_t v = rec_buf[rec_n + (size_t)i];
            sumsq += (uint64_t)(v * v);
        }
        rec_n += (size_t)got;
        int chunk_ms = got * 1000 / AUDIO_SAMPLE_RATE;
        if (sumsq > (uint64_t)AUDIO_VAD_RMS * AUDIO_VAD_RMS * (uint64_t)got)
            silence_ms = 0;
        else
            silence_ms += chunk_ms;
        int total_ms = (int)(rec_n * 1000 / AUDIO_SAMPLE_RATE);
        if (total_ms >= AUDIO_MAX_RECORD_MS ||
            (total_ms >= AUDIO_MIN_RECORD_MS && silence_ms >= AUDIO_SILENCE_MS)) {
            recording = false;
            if (pcm) *pcm = rec_buf;
            if (samples) *samples = rec_n;
            return 0;
        }
    }
    recording = false;
    if (pcm) *pcm = rec_buf;
    if (samples) *samples = rec_n;
    return 0;
}
