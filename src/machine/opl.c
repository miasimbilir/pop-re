/* Yamaha YM3812 (OPL2), written from the public documentation of the chip.
 *
 * All levels are logarithmic: attenuation in steps of 0.1875 dB (512 steps = 96 dB), summed up and turned into
 * a linear sample by an exponent table, as in the hardware. One native sample is 72 chip clocks = 288 of our
 * instructions exactly, because both are derived from the same 14.318 MHz crystal of the PC. */
#include "sound_int.h"
#include <math.h>

#define PI 3.14159265358979323846
#define SAMPLE_INSTR 288
#define ENV_OFF 511

enum { ATTACK, DECAY, SUSTAIN, RELEASE };
typedef struct {
    bool tremolo, vibrato, hold, key_scale_rate;        /* register 20h */
    uint8_t mult, ksl, tl;                              /* 20h, 40h */
    uint8_t ar, dr, sl, rr, wave;                       /* 60h, 80h, E0h */
    uint8_t keys;                                       /* bit 0: channel key, bit 1: rhythm key */
    uint8_t stage;
    int env;                                            /* 0 = loudest .. 511 = silent */
    uint32_t phase;                                     /* 19 bits, the upper 10 address the wave */
    int out, last;                                      /* the two newest samples (feedback) */
    int fixed_att;                                      /* total level + key scale level */
    uint8_t rate[4];                                    /* effective rate 0..63 per stage */
} Op;
typedef struct {
    Op op[2];                                           /* modulator, carrier */
    uint16_t fnum;
    uint8_t block, feedback;
    bool additive;
} Chan;

static struct {
    Chan ch[9];
    uint8_t index, reg08, bd;
    bool wave_enable;
    uint32_t clock;                                     /* native samples since power-on */
    uint32_t noise;
    uint8_t timer_reload[2], timer_ctl, timer_flags;
    uint64_t timer_start[2];
} O;

static uint16_t g_logsin[256], g_exp[256];
static const uint8_t k_mult2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };      /* times two */
/* key scale level at 3 dB/octave for block 7, by the upper four F-number bits, in 0.375 dB steps */
static const uint8_t k_ksl[16] = { 0, 24, 32, 37, 40, 43, 45, 47, 48, 50, 51, 52, 53, 54, 55, 56 };

/* ---- registers ---- */
static void update_op(const Chan *c, Op *o) {
    int ksl = k_ksl[c->fnum >> 6] - 8 * (7 - c->block);
    if (ksl < 0) ksl = 0;
    static const uint8_t half_steps[4] = { 0, 2, 1, 4 };        /* none, 3, 1.5, 6 dB per octave */
    o->fixed_att = o->tl * 4 + ksl * half_steps[o->ksl];
    int code = c->block << 1 | (c->fnum >> (O.reg08 & 0x40 ? 8 : 9) & 1);
    int offset = o->key_scale_rate ? code : code >> 2;
    const uint8_t r[4] = { o->ar, o->dr, o->hold ? 0 : o->rr, o->rr };
    for (int i = 0; i < 4; i++) {
        int rate = r[i] ? r[i] * 4 + offset : 0;
        o->rate[i] = (uint8_t)(rate > 63 ? 63 : rate);
    }
}
static void update_chan(Chan *c) { update_op(c, &c->op[0]); update_op(c, &c->op[1]); }

static void key(Op *o, int source, bool on) {
    uint8_t old = o->keys;
    o->keys = (uint8_t)(on ? old | source : old & ~source);
    if (!old && o->keys) {
        o->phase = 0;
        o->stage = ATTACK;
        if (o->rate[ATTACK] >= 60) { o->env = 0; o->stage = DECAY; }
    } else if (old && !o->keys) o->stage = RELEASE;
}

static Op *op_at(uint8_t reg, Chan **c) {               /* offsets 00-05, 08-0D, 10-15 */
    int group = reg >> 3 & 3, n = reg & 7;
    if (group > 2 || n > 5) return NULL;
    *c = &O.ch[group * 3 + n % 3];
    return &(*c)->op[n / 3];
}

void opl_write(uint8_t reg, uint8_t v) {
    Chan *c;
    Op *o;
    switch (reg & 0xE0) {
    case 0x00:
        if (reg == 1) O.wave_enable = v >> 5 & 1;
        if (reg == 8) { O.reg08 = v; for (int i = 0; i < 9; i++) update_chan(&O.ch[i]); }
        return;                                         /* timers: opl_out */
    case 0x20:
        if (!(o = op_at(reg, &c))) return;
        o->tremolo = v >> 7; o->vibrato = v >> 6 & 1; o->hold = v >> 5 & 1; o->key_scale_rate = v >> 4 & 1;
        o->mult = v & 15;
        break;
    case 0x40:
        if (!(o = op_at(reg, &c))) return;
        o->ksl = v >> 6; o->tl = v & 63;
        break;
    case 0x60:
        if (!(o = op_at(reg, &c))) return;
        o->ar = v >> 4; o->dr = v & 15;
        break;
    case 0x80:
        if (!(o = op_at(reg, &c))) return;
        o->sl = v >> 4; o->rr = v & 15;
        break;
    case 0xA0:
        if (reg == 0xBD) {
            O.bd = v;
            bool r = v >> 5 & 1;
            key(&O.ch[6].op[0], 2, r && v & 16);        /* bass drum: both operators */
            key(&O.ch[6].op[1], 2, r && v & 16);
            key(&O.ch[7].op[0], 2, r && v & 1);         /* hi-hat */
            key(&O.ch[7].op[1], 2, r && v & 8);         /* snare drum */
            key(&O.ch[8].op[0], 2, r && v & 4);         /* tom-tom */
            key(&O.ch[8].op[1], 2, r && v & 2);         /* cymbal */
            return;
        }
        if ((reg & 15) > 8) return;
        c = &O.ch[reg & 15];
        if (reg < 0xB0) c->fnum = (uint16_t)((c->fnum & 0x300) | v);
        else { c->fnum = (uint16_t)((c->fnum & 0xFF) | (v & 3) << 8); c->block = v >> 2 & 7; }
        update_chan(c);
        if (reg >= 0xB0) { key(&c->op[0], 1, v & 32); key(&c->op[1], 1, v & 32); }
        return;
    case 0xC0:
        if ((reg & 31) > 8) return;
        c = &O.ch[reg & 31];
        c->additive = v & 1; c->feedback = v >> 1 & 7;
        return;
    case 0xE0:
        if ((o = op_at(reg, &c)) != NULL) o->wave = v & 3;
        return;
    default: return;
    }
    update_op(c, o);
}

/* ---- one operator ---- */
/* Envelope steps of this sample: (4 + r%4) * 2^(r/4) / 32768 on average, spread evenly. */
static inline int env_steps(int rate) {
    if (rate == 0) return 0;
    if (rate >= 60) return 4;
    uint32_t w = (4u + (rate & 3)) << (rate >> 2), t = O.clock & 0x7FFF;
    return (int)(((t + 1) * w >> 15) - (t * w >> 15));
}
static void run_envelope(Op *o) {
    int n = env_steps(o->rate[o->stage]);
    if (!n) return;
    if (o->stage == ATTACK) {                           /* exponential approach to full level */
        if (o->rate[ATTACK] >= 60) o->env = 0;
        else o->env += (~o->env * n) >> 3;
        if (o->env <= 0) { o->env = 0; o->stage = DECAY; }
        return;
    }
    o->env += n;
    if (o->env > ENV_OFF) o->env = ENV_OFF;
    if (o->stage == DECAY && o->env >= (o->sl == 15 ? 31 : o->sl) * 16) o->stage = SUSTAIN;
}
static void run_phase(const Chan *c, Op *o) {
    int f = c->fnum;
    if (o->vibrato) {                                   /* 6.07 Hz, 8 steps, up to 7 or 14 cents */
        static const int8_t shape[8] = { 0, 1, 2, 1, 0, -1, -2, -1 };
        int depth = f >> 7, s = shape[O.clock >> 10 & 7];
        int d = (depth * (s < 0 ? -s : s) >> 1) >> (O.bd & 0x40 ? 0 : 1);
        f += s < 0 ? -d : d;
    }
    uint32_t base = (uint32_t)f << c->block >> 1;
    o->phase = (o->phase + (base * k_mult2[o->mult] >> 1)) & 0x7FFFF;
}
static inline int wave_sample(const Op *o, unsigned phase, int tremolo) {
    int att = o->env + o->fixed_att + (o->tremolo ? tremolo : 0);
    if (att >= 512) return 0;
    bool negative = phase & 0x200, falling = phase & 0x100;
    unsigned q = (falling ? ~phase : phase) & 0xFF;
    switch (O.wave_enable ? o->wave : 0) {
    case 1: if (negative) return 0; break;              /* half sine */
    case 2: negative = false; break;                    /* absolute sine */
    case 3: if (falling) return 0; negative = false; break;     /* rising quarters */
    }
    unsigned a = g_logsin[q] + ((unsigned)att << 3);
    int v = g_exp[a & 0xFF] >> (a >> 8);
    return negative ? -v : v;
}
static inline void push_out(Op *o, int v) { o->last = o->out; o->out = v; }

/* ---- one native sample ---- */
static int run_sample(void) {
    O.clock++;
    unsigned tp = O.clock / 64 % 210;                   /* 3.7 Hz triangle, 1 or 4.8 dB */
    int trem = (int)(tp < 105 ? tp : 209 - tp) >> (O.bd & 0x80 ? 2 : 4);
    bool rhythm = O.bd & 0x20;
    int sum = 0;
    for (int i = 0; i < 9; i++) {
        Chan *c = &O.ch[i];
        Op *m = &c->op[0], *k = &c->op[1];
        if (m->env == ENV_OFF && k->env == ENV_OFF && m->stage != ATTACK && k->stage != ATTACK && !(rhythm && i >= 6)) {
            m->out = m->last = k->out = 0;              /* silent; phases restart at the next key-on anyway */
            continue;
        }
        unsigned pm = m->phase >> 9, pk = k->phase >> 9;
        if (!rhythm || i < 7) {
            int fb = c->feedback ? (m->out + m->last) >> (9 - c->feedback) : 0;
            push_out(m, wave_sample(m, pm + fb, trem));
            k->out = wave_sample(k, pk + (c->additive ? 0 : m->out), trem);
            if (rhythm && i == 6) sum += 2 * k->out;    /* bass drum: the modulator is never heard directly */
            else sum += k->out + (c->additive ? m->out : 0);
        } else if (i == 7) {                            /* hi-hat and snare: square mix of two phases, and noise */
            unsigned hh = pm, cy = O.ch[8].op[1].phase >> 9, noise = O.noise & 1;
            unsigned mix = ((hh >> 2 ^ hh >> 7) | (hh >> 3 ^ cy >> 5) | (cy >> 3 ^ cy >> 5)) & 1;
            unsigned bit8 = hh >> 8 & 1;
            push_out(m, wave_sample(m, mix << 9 | (mix ^ noise ? 0xD0 : 0x34), trem));
            k->out = wave_sample(k, bit8 << 9 | (bit8 ^ noise) << 8, trem);
            sum += 2 * (m->out + k->out);
        } else {                                        /* tom-tom and cymbal */
            unsigned hh = O.ch[7].op[0].phase >> 9, cy = pk;
            unsigned mix = ((hh >> 2 ^ hh >> 7) | (hh >> 3 ^ cy >> 5) | (cy >> 3 ^ cy >> 5)) & 1;
            push_out(m, wave_sample(m, pm, trem));
            k->out = wave_sample(k, mix << 9 | 0x80, trem);
            sum += 2 * (m->out + k->out);
        }
    }
    for (int i = 0; i < 9; i++) for (int j = 0; j < 2; j++) {
        Op *o = &O.ch[i].op[j];
        run_envelope(o);
        run_phase(&O.ch[i], o);
    }
    O.noise = O.noise >> 1 | ((O.noise ^ O.noise >> 14) & 1) << 22;
    return sum;
}

/* ---- native samples -> output frames ---- */
#define NATIVE_RING 1024
static float g_native[NATIVE_RING];
static uint64_t g_native_count;                         /* sample i belongs to the time i * SAMPLE_INSTR */
static SincTable g_resample;

void opl_run(uint64_t now) {
    for (uint64_t end = now / SAMPLE_INSTR + 1; g_native_count < end; g_native_count++)
        g_native[g_native_count % NATIVE_RING] = (float)run_sample() / 32768;
}
float opl_frame(uint64_t frame) {
    if (frame < 2 * SINC_HALF) return 0;
    static double dc;
    /* the kernel reaches SINC_HALF native samples ahead, a bit less than SINC_HALF output frames */
    uint64_t t = (frame - SINC_HALF) * FRAME_DEN, unit = (uint64_t)SAMPLE_INSTR * FRAME_NUM, i = t / unit;
    double pos = (double)(t % unit) / (double)unit * SINC_PHASES;
    int p = (int)pos;
    float f = (float)(pos - p), *a = g_resample[p], *b = g_resample[p + 1], v = 0;
    for (int k = 0; k < SINC_TAPS; k++)
        v += g_native[(i + k - (SINC_HALF - 1)) % NATIVE_RING] * (a[k] + (b[k] - a[k]) * f);
    dc += (v - dc) * (2 * PI * 8 / AUDIO_RATE);         /* the card is AC coupled: wave forms 1-3 have a DC part */
    return v - (float)dc;
}

/* ---- timers and ports ----
 * Programs use the timers only to find the chip: start, burn time in a delay loop, look at the flags. Delay
 * loops of 1990 last a third of the intended time on this processor, so the timers run at twice the real speed. */
static uint64_t timer_period(int t) { return (256u - O.timer_reload[t]) * (t ? INSTR_US(160) : INSTR_US(40)); }
static uint8_t timer_status(void) {
    uint64_t now = cpu_now();
    for (int t = 0; t < 2; t++) {
        if (!(O.timer_ctl >> t & 1)) continue;
        uint64_t n = (now - O.timer_start[t]) / timer_period(t);
        if (!n) continue;
        O.timer_start[t] += n * timer_period(t);
        if (!(O.timer_ctl & (0x40 >> t))) O.timer_flags |= 0x40 >> t;
    }
    return O.timer_flags | (O.timer_flags ? 0x80 : 0);
}
static void timer_write(uint8_t reg, uint8_t v) {
    timer_status();
    if (reg < 4) { O.timer_reload[reg - 2] = v; return; }
    if (v & 0x80) { O.timer_flags = 0; return; }
    for (int t = 0; t < 2; t++) if (v >> t & 1 && !(O.timer_ctl >> t & 1)) O.timer_start[t] = cpu_now();
    O.timer_ctl = v;
}
uint8_t opl_in(uint16_t port) {
    isa_wait();
    return port & 1 ? 0xFF : timer_status() | 0x06;     /* the two bits tell a YM3812 from a YMF262 */
}
void opl_out(uint16_t port, uint8_t v) {
    isa_wait();
    if (!(port & 1)) { O.index = v; return; }
    if (O.index >= 2 && O.index <= 4) { timer_write(O.index, v); return; }
    if (audio_wanted()) audio_sync();
    opl_write(O.index, v);
}

void opl_init(void) {
    memset(&O, 0, sizeof O);
    O.noise = 1;
    for (int i = 0; i < 256; i++) {
        g_logsin[i] = (uint16_t)lround(-log2(sin((i + 0.5) * PI / 512)) * 256);
        g_exp[i] = (uint16_t)(2 * lround(1024 * pow(2, (255 - i) / 256.0)));
    }
    for (int i = 0; i < 9; i++) {
        for (int j = 0; j < 2; j++) { O.ch[i].op[j].env = ENV_OFF; O.ch[i].op[j].stage = RELEASE; }
        update_chan(&O.ch[i]);
    }
    sinc_table(g_resample, 0.90);                       /* relative to 24858 Hz: flat to about 20 kHz */
    io_register(0x388, 0x389, opl_in, opl_out);
}
