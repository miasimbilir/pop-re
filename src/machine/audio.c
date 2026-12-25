/* Mixer: renders all sound sources on the virtual clock into one 48000 Hz ring buffer. */
#include "sound_int.h"
#include <math.h>
#include <stdlib.h>

#define PI 3.14159265358979323846

/* Levels: full scale of the 8-bit DAC, of one OPL voice times 8, and of the speaker cone. */
#define GAIN_SB  0.55f
#define GAIN_OPL 1.30f
#define GAIN_SPK 0.22f

/* ---- shared interpolation helpers ---- */
static double bessel_i0(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 40; k++) { term *= x / (2 * k) * (x / (2 * k)); sum += term; }
    return sum;
}
void sinc_table(SincTable t, double cutoff) {
    const double beta = 8.0;                    /* Kaiser window, about -80 dB */
    for (int p = 0; p <= SINC_PHASES; p++) {
        double row[SINC_TAPS], sum = 0;
        for (int k = 0; k < SINC_TAPS; k++) {
            double x = k - (SINC_HALF - 1) - (double)p / SINC_PHASES, w = x / SINC_HALF;
            double s = fabs(x) < 1e-9 ? 1 : sin(PI * cutoff * x) / (PI * cutoff * x);
            sum += row[k] = fabs(w) > 1 ? 0 : s * bessel_i0(beta * sqrt(1 - w * w));
        }
        for (int k = 0; k < SINC_TAPS; k++) t[p][k] = (float)(row[k] / sum);
    }
}

static SincTable g_step_kernel;
void step_init(StepSynth *s, double highpass_hz) {
    memset(s, 0, sizeof *s);
    s->leak = exp(-2 * PI * highpass_hz / AUDIO_RATE);
}
void step_add(StepSynth *s, uint64_t when, float delta) {
    uint64_t scaled = when * FRAME_NUM, frame = scaled / FRAME_DEN;
    double pos = (double)(scaled % FRAME_DEN) / FRAME_DEN * SINC_PHASES;
    if (frame < s->frame) { frame = s->frame; pos = 0; }        /* already mixed: now is the earliest possible time */
    if (frame - s->frame > STEP_RING - SINC_TAPS - 1) return;   /* cannot happen: audio_sync works in short slices */
    int p = (int)pos;
    float f = (float)(pos - p), *a = g_step_kernel[p], *b = g_step_kernel[p + 1];
    for (int k = 0; k < SINC_TAPS; k++) s->ring[(frame + 1 + k) % STEP_RING] += delta * (a[k] + (b[k] - a[k]) * f);
}
float step_next(StepSynth *s) {
    float *slot = &s->ring[s->frame++ % STEP_RING];
    s->acc = s->acc * s->leak + *slot;
    *slot = 0;
    return (float)s->acc;
}

/* ---- output ring: the reader may be late or absent, the oldest frames are dropped then ---- */
#define RING 65536
static float g_ring[RING];
static uint64_t g_written, g_read, g_frame;     /* g_frame: output frames mixed since power-on */

bool audio_wanted(void) {
    static int state = -1;                      /* asked for the first time when the host is up */
    if (state < 0) state = !g_automated || getenv("POP_AUDIO_DUMP") != NULL;
    return state;
}

static float soft_limit(float x) {              /* linear up to 0.75, never above 0.98 */
    float a = fabsf(x);
    return a <= 0.75f ? x : copysignf(0.75f + 0.23f * tanhf((a - 0.75f) / 0.23f), x);
}

static void mix_until(uint64_t when) {
    opl_run(when);
    sb_run(when);
    speaker_run(when);
    for (uint64_t end = when * FRAME_NUM / FRAME_DEN; g_frame < end; g_frame++) {
        float v = opl_frame(g_frame) * GAIN_OPL + sb_frame() * GAIN_SB + speaker_frame() * GAIN_SPK;
        g_ring[g_written++ % RING] = soft_limit(v);
    }
    if (g_written - g_read > RING) g_read = g_written - RING;
}

void audio_sync(void) {
    static uint64_t done;
    static bool busy;                           /* a source calling back into the machine must not recurse */
    uint64_t now = cpu_now();
    if (busy || now <= done) return;
    busy = true;
    if (!audio_wanted()) sb_run(now);           /* the DMA position is visible to the program */
    else {
        const uint64_t slice = 256ull * FRAME_DEN / FRAME_NUM;
        while (now - done > slice) mix_until(done += slice);
        mix_until(now);
    }
    done = now;
    busy = false;
}

int audio_take(float *stereo, int max_frames) {
    audio_sync();
    int n = 0;
    for (; n < max_frames && g_read < g_written; n++) stereo[2 * n] = stereo[2 * n + 1] = g_ring[g_read++ % RING];
    return n;
}

void audio_init(void) {
    sinc_table(g_step_kernel, 0.86);            /* flat to about 18 kHz */
    opl_init();
    sb_init();
    speaker_init();
}
