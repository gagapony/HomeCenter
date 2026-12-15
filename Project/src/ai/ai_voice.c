#include "ai/ai_voice.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/ai_client.h"
#include "ai/ai_state.h"
#include "config/config.h"
#include "hal/audio.h"
#include "lvgl.h"
#include "ui/core/ui_params.h"

#define VOICE_REQUEST_TIMEOUT_MS 20000
#define VOICE_TTS_TIMEOUT_MS 15000
#define VOICE_TICK_MS 100 /* ui_params AI_*_TICKS are in 100 ms units */

typedef enum { V_IDLE, V_RECORD, V_WAIT, V_TTS_WAIT, V_TTS_PLAY, V_SPEAK } phase_t;

static struct {
    phase_t phase;
    uint32_t t0;
    uint32_t speak_ms;
    bool wake_pending;
    int16_t *pcm; /* TTS audio kept alive while the backend plays it */
} V;

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* 16 kHz mono s16le WAV container around the captured PCM. */
static uint8_t *build_wav(const int16_t *pcm, size_t samples, size_t *out_len)
{
    uint32_t data_bytes = (uint32_t)(samples * sizeof(int16_t));
    uint8_t *wav = malloc(44 + data_bytes);
    if (!wav) return NULL;
    memcpy(wav, "RIFF", 4);
    put32(wav + 4, 36 + data_bytes);
    memcpy(wav + 8, "WAVE", 4);
    memcpy(wav + 12, "fmt ", 4);
    put32(wav + 16, 16);
    put16(wav + 20, 1); /* PCM */
    put16(wav + 22, 1); /* mono */
    put32(wav + 24, AUDIO_SAMPLE_RATE);
    put32(wav + 28, AUDIO_SAMPLE_RATE * 2);
    put16(wav + 32, 2); /* block align */
    put16(wav + 34, 16);
    memcpy(wav + 36, "data", 4);
    put32(wav + 40, data_bytes);
    memcpy(wav + 44, pcm, data_bytes);
    *out_len = 44 + data_bytes;
    return wav;
}

/* Minimal RIFF/WAVE reader: mono 16-bit PCM only (what the bridge returns). */
static bool parse_wav(const uint8_t *data, size_t len, const uint8_t **pcm, size_t *samples,
                      uint32_t *rate)
{
    if (!data || len < 12 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WAVE", 4)) return false;
    bool fmt_ok = false;
    uint32_t sample_rate = 0;
    size_t pos = 12;
    while (pos + 8 <= len) {
        const uint8_t *id = data + pos;
        uint32_t size = rd32(data + pos + 4);
        pos += 8;
        if (!memcmp(id, "data", 4)) {
            size_t avail = len - pos;
            /* streaming WAVs use 0 / 0xffffffff as "until end of file" */
            if (size == 0 || size == 0xFFFFFFFFu || size > avail) size = (uint32_t)avail;
            if (!fmt_ok || size < 2) return false;
            *pcm = data + pos;
            *samples = size / 2;
            *rate = sample_rate;
            return true;
        }
        if (size > len - pos) break;
        if (!memcmp(id, "fmt ", 4) && size >= 16) {
            uint16_t format = rd16(data + pos);
            uint16_t channels = rd16(data + pos + 2);
            sample_rate = rd32(data + pos + 4);
            uint16_t bits = rd16(data + pos + 14);
            fmt_ok = format == 1 && channels == 1 && bits == 16 && sample_rate > 0;
        }
        pos += size + (size & 1);
    }
    return false;
}

static void free_pcm(void)
{
    free(V.pcm);
    V.pcm = NULL;
}

static void timed_speak_ms(const char *text)
{
    int ticks = UI_AI_SPEAK_BASE_TICKS + (int)strlen(text) / UI_AI_SPEAK_PER_CHAR;
    if (ticks > UI_AI_SPEAK_MAX_TICKS) ticks = UI_AI_SPEAK_MAX_TICKS;
    V.speak_ms = (uint32_t)ticks * VOICE_TICK_MS;
}

static void start_timed_speak(void)
{
    V.phase = V_SPEAK;
    V.t0 = lv_tick_get();
}

static void on_tts(bool ok, const uint8_t *data, size_t len)
{
    if (V.phase != V_TTS_WAIT) return;
    const uint8_t *pcm = NULL;
    size_t samples = 0;
    uint32_t rate = 0;
    if (ok && parse_wav(data, len, &pcm, &samples, &rate)) {
        size_t bytes = samples * sizeof(int16_t);
        int16_t *copy = malloc(bytes);
        if (copy) {
            memcpy(copy, pcm, bytes);
            if (audio_play_start(copy, samples, rate)) {
                V.pcm = copy;
                V.phase = V_TTS_PLAY;
                V.t0 = lv_tick_get();
                V.speak_ms = (uint32_t)(samples * 1000u / rate) + 3000u; /* safety cap */
                return;
            }
            free(copy);
        }
    }
    start_timed_speak(); /* no TTS audio: keep the old timed speaking state */
}

static void on_result(bool ok, const char *reply, const char *transcript)
{
    if (V.phase != V_WAIT) return;
    if (transcript && *transcript) ai_set_transcript(transcript);
    const char *out = (ok && reply && *reply) ? reply : "（桥接未连接）检查后台的 bridge 地址";
    ai_reply(out);
    timed_speak_ms(out);
    if (ai_client_tts(out, on_tts)) {
        V.phase = V_TTS_WAIT;
        V.t0 = lv_tick_get();
    } else {
        start_timed_speak();
    }
}

static void on_wake(void) { V.wake_pending = true; }

static void start_listening(void)
{
    if (ai_get_state() != AI_IDLE || V.phase != V_IDLE) return;
    if (!audio_record_start()) return;
    ai_wake();
    V.phase = V_RECORD;
    V.t0 = lv_tick_get();
}

void ai_voice_trigger(void) { start_listening(); }

void ai_voice_init(void)
{
    memset(&V, 0, sizeof(V));
    config_ai_t a;
    config_ai(&a);
    audio_init(a.wake_word);
    audio_set_wake_cb(on_wake);
}

static void stop_playback(void)
{
    audio_play_stop();
    free_pcm();
}

void ai_voice_shutdown(void)
{
    if (V.phase == V_RECORD) audio_record_stop(true);
    stop_playback();
    audio_set_wake_cb(NULL);
    audio_shutdown();
    memset(&V, 0, sizeof(V));
}

void ai_voice_apply_config(void)
{
    if (V.phase != V_IDLE) return;
    audio_shutdown();
    config_ai_t a;
    config_ai(&a);
    audio_init(a.wake_word);
    audio_set_wake_cb(on_wake);
    printf("[voice] config applied, wake=%s\n", a.wake_word);
}

void ai_voice_tick(void)
{
    audio_poll();
    ai_client_poll();

    uint32_t now = lv_tick_get();
    if (V.wake_pending) {
        V.wake_pending = false;
        start_listening();
    }

    switch (V.phase) {
    case V_RECORD: {
        const int16_t *pcm = NULL;
        size_t samples = 0;
        int r = audio_record_poll(&pcm, &samples);
        if (r == 0) {
            size_t wav_len = 0;
            uint8_t *wav = samples ? build_wav(pcm, samples, &wav_len) : NULL;
            audio_record_stop(true);
            V.phase = V_WAIT;
            V.t0 = now;
            ai_listen_end();
            if (!wav || !ai_client_listen(wav, wav_len, on_result)) {
                free(wav);
                on_result(false, "", "");
            } else {
                free(wav);
            }
        } else if (r < 0) {
            audio_record_stop(true);
            V.phase = V_IDLE;
            ai_speak_end();
        }
        break;
    }
    case V_WAIT:
        if (now - V.t0 > VOICE_REQUEST_TIMEOUT_MS) on_result(false, "", "");
        break;
    case V_TTS_WAIT:
        if (now - V.t0 > VOICE_TTS_TIMEOUT_MS) start_timed_speak();
        break;
    case V_TTS_PLAY:
        if (!audio_play_busy() || now - V.t0 >= V.speak_ms) {
            stop_playback();
            V.phase = V_IDLE;
            ai_speak_end();
        }
        break;
    case V_SPEAK:
        if (now - V.t0 >= V.speak_ms) {
            V.phase = V_IDLE;
            ai_speak_end();
        }
        break;
    case V_IDLE:
    default:
        break;
    }
}
