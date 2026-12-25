/* Internal interfaces of the sound modules (audio.c, opl.c, sb.c, speaker.c). All times are icounts. */
#ifndef SOUND_INT_H
#define SOUND_INT_H
#include "machine.h"

/* One 48000 Hz output frame lasts FRAME_DEN / FRAME_NUM instructions (14318184 / 48000, reduced). */
#define FRAME_NUM 2000
#define FRAME_DEN 596591
#define INSTR_US(us) ((uint64_t)(us) * ICOUNT_HZ / 1000000)

/* An 8-bit access to an ISA card takes about a microsecond, however fast the processor is. The drivers of
 * the game poll the cards with short counted loops, so this time has to pass. Same effect in both engines. */
#define ISA_WAIT 14
static inline void isa_wait(void) { g_countdown -= ISA_WAIT; }

/* ---- audio.c ---- */
#define SINC_HALF  16                           /* half width of all interpolation kernels, in samples */
#define SINC_TAPS  (2 * SINC_HALF)
#define SINC_PHASES 128
typedef float SincTable[SINC_PHASES + 1][SINC_TAPS];
void sinc_table(SincTable t, double cutoff);    /* row p, tap k: kernel at k - (SINC_HALF - 1) - p/PHASES; cutoff 1 = Nyquist */

/* Turns level changes at exact times into a band-limited signal at the output rate, delayed by SINC_HALF
 * frames. The leaky integrator is the high-pass (DC removal) at the same time. */
#define STEP_RING 1024
typedef struct { float ring[STEP_RING]; double acc, leak; uint64_t frame; } StepSynth;
void  step_init(StepSynth *s, double highpass_hz);
void  step_add(StepSynth *s, uint64_t when, float delta);
float step_next(StepSynth *s);

bool  audio_wanted(void);                       /* false: nobody listens, only timing matters */

/* ---- opl.c ---- */
void  opl_init(void);
void  opl_run(uint64_t now);
float opl_frame(uint64_t frame);                /* output frame, resampled; delayed by SINC_HALF frames */
uint8_t opl_in(uint16_t port);
void  opl_out(uint16_t port, uint8_t v);
void  opl_write(uint8_t reg, uint8_t v);        /* no timing, no sync: used by opl_out and by the tests */

/* ---- sb.c ---- */
#define SB_BASE 0x220
#define SB_IRQ  7
#define SB_DMA  1
void  sb_init(void);
void  sb_run(uint64_t now);                     /* digital playback up to now (never raises the interrupt) */
float sb_frame(void);

/* ---- speaker.c ---- */
void  speaker_init(void);
void  speaker_run(uint64_t now);
float speaker_frame(void);
#endif
