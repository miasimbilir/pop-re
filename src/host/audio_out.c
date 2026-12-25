/* Sound output: rendered frames go from the machine's mixer into an SDL audio stream (and into the WAV dump).
 * About AUDIO_TARGET_MS stay queued; host.c speeds the clock up or down a little to keep it that way. */
#include "host.h"

static SDL_AudioStream *g_stream;
static bool g_running;                          /* the device plays; false until enough is queued */
static float g_gain = 1;
static unsigned g_dry, g_overfull;              /* for the log */
static float g_queue_sum, g_queue_max;
static unsigned g_queue_n;

enum { FRAME_BYTES = 2 * sizeof(float), MS_FRAMES = AUDIO_RATE / 1000 };

static float queued(void) { return (float)SDL_GetAudioStreamQueued(g_stream) / (FRAME_BYTES * MS_FRAMES); }

void audio_out_open(void) {
    if (g_automated || g_stream) return;
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "480");
    SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, AUDIO_RATE };
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO) || !(g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL))) {
        log_msg("audio: no sound: %s", SDL_GetError());
        return;
    }
    g_running = false;
    SDL_SetAudioStreamGain(g_stream, g_gain);
    log_msg("audio: driver %s, %d Hz", SDL_GetCurrentAudioDriver(), AUDIO_RATE);
}
void audio_out_close(void) {
    if (!g_stream) return;
    log_msg("audio: queue %.0f ms on average, at most %.0f ms; ran dry %u times, too long %u times", g_queue_n ? g_queue_sum / g_queue_n : 0, g_queue_max,
            g_dry, g_overfull);
    SDL_DestroyAudioStream(g_stream);
    g_stream = NULL;
}
void audio_out_event(const SDL_Event *e) {      /* a sound device appeared after a start without one */
    if (e->type == SDL_EVENT_AUDIO_DEVICE_ADDED && !e->adevice.recording && !g_stream) audio_out_open();
}
void audio_out_volume(int percent) {
    float v = (float)SDL_clamp(percent, 0, 100) / 100;
    g_gain = v * v;                             /* closer to perceived loudness than a linear scale */
    if (g_stream) SDL_SetAudioStreamGain(g_stream, g_gain);
}
void audio_out_flush(void) { if (g_stream) SDL_ClearAudioStream(g_stream); }
float audio_out_queued_ms(void) { return g_stream && g_running ? queued() : -1; }

void audio_out_tick(void) {
    static float buf[1024 * 2];
    static const float silence[(int)AUDIO_TARGET_MS * MS_FRAMES * 2] = { 0 };
    audio_sync();
    for (int n; (n = audio_take(buf, 1024)) > 0;) {
        automation_audio(buf, n);
        if (g_stream) SDL_PutAudioStreamData(g_stream, buf, n * FRAME_BYTES);
        if (n < 1024) break;
    }
    if (!g_stream) return;
    float ms = queued();
    g_queue_sum += ms; g_queue_n++;
    g_queue_max = SDL_max(g_queue_max, ms);
    if (!g_running) {
        if (ms >= AUDIO_TARGET_MS) g_running = SDL_ResumeAudioStreamDevice(g_stream);
    } else if (ms < 2) {                        /* ran dry: back to the target at once */
        SDL_PutAudioStreamData(g_stream, silence, sizeof silence);
        if (g_dry++ < 10) log_msg("audio: queue ran dry");
    } else if (ms > 4 * AUDIO_TARGET_MS) { SDL_ClearAudioStream(g_stream); g_overfull++; }
}
