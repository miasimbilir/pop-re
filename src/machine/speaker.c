/* PC speaker: output of PIT channel 2 AND the data bit of port 61h. */
#include "sound_int.h"
#include <math.h>

#define MIN_RELOAD 60                           /* above 19.9 kHz the cone only sees the average */

static struct {
    bool gate, data, out;                       /* out: level of the timer output */
    int mode;
    uint32_t reload;
    uint64_t next;                              /* time of the next output change, 0 = none */
    float level;                                /* what the cone was told last */
} S;
static StepSynth g_synth;
static float g_lp, g_lp_k;

static void drive(uint64_t when) {
    bool fast = S.gate && S.mode >= 2 && S.reload < MIN_RELOAD;
    float v = !S.data ? 0 : fast ? 0.5f : S.out ? 1.0f : 0.0f;
    if (v != S.level) { if (audio_wanted()) step_add(&g_synth, when, v - S.level); S.level = v; }
}
/* length of the output phase that begins now */
static uint32_t phase_ticks(void) {
    if (S.mode == 3) return S.out ? (S.reload + 1) / 2 : S.reload / 2;
    return S.out ? S.reload - 1 : 1;            /* mode 2: one tick low */
}
static void restart(uint64_t now) {
    S.next = 0;
    if (S.mode >= 2) {                          /* rate generator, square wave: high first, high while stopped */
        S.out = true;
        if (S.gate && S.reload >= MIN_RELOAD) S.next = now + (uint64_t)phase_ticks() * ICOUNT_PER_PIT;
    } else {                                    /* one pulse: low for 'reload' ticks, then high */
        S.out = !S.gate && S.mode == 1;
        if (S.gate) S.next = now + (uint64_t)S.reload * ICOUNT_PER_PIT;
    }
    drive(now);
}

void speaker_run(uint64_t now) {
    while (S.next && S.next <= now) {
        uint64_t when = S.next;
        S.out = !S.out;
        S.next = S.mode < 2 || S.reload < MIN_RELOAD ? 0 : when + (uint64_t)phase_ticks() * ICOUNT_PER_PIT;
        drive(when);
    }
}
float speaker_frame(void) { return g_lp += (step_next(&g_synth) - g_lp) * g_lp_k; }

void speaker_gate(bool timer_gate, bool data) {
    if (timer_gate == S.gate && data == S.data) return;
    audio_sync();
    bool edge = timer_gate != S.gate;
    S.gate = timer_gate;
    S.data = data;
    if (edge) restart(cpu_now()); else drive(cpu_now());
}
void speaker_pit2(uint32_t reload, int mode) {
    if (mode > 5) mode -= 4;
    if (mode > 3) mode = 3;                     /* strobe modes: nobody drives a speaker with them */
    audio_sync();
    bool running = S.next != 0 && mode == S.mode && mode >= 2 && reload >= MIN_RELOAD;
    S.reload = reload;
    S.mode = mode;
    if (!running) restart(cpu_now());           /* else: the new period is used from the next output change on */
}

void speaker_init(void) {
    memset(&S, 0, sizeof S);
    S.mode = 3; S.reload = 65536; S.out = true;
    step_init(&g_synth, 60);
    g_lp_k = 1 - expf(-2 * 3.14159265f * 7000 / AUDIO_RATE);    /* small paper cone */
}
