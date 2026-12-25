/* Sound Blaster 2.0 (DSP 2.01) at 220h, IRQ 7, DMA 1, and the first 8237 DMA controller of the PC. */
#include "sound_int.h"
#include <math.h>

/* ---- 8237 ---- */
static struct {
    uint16_t base_addr[4], base_count[4], addr[4], count[4];
    uint8_t mode[4], mask, status, page[16];
    bool high;                                  /* byte flip-flop */
} D;
static const uint8_t k_page_port[4] = { 7, 3, 1, 2 };

/* One byte from memory for a channel; -1 while the channel is masked or finished. */
static int dma_read(int ch) {
    if (D.mask >> ch & 1) return -1;
    uint8_t v = M[((uint32_t)D.page[k_page_port[ch]] << 16 | D.addr[ch]) & 0xFFFFF];
    D.addr[ch] += D.mode[ch] & 0x20 ? -1 : 1;
    if (D.count[ch]-- == 0) {                   /* terminal count */
        D.status |= 1 << ch;
        if (D.mode[ch] & 0x10) { D.addr[ch] = D.base_addr[ch]; D.count[ch] = D.base_count[ch]; }
        else D.mask |= 1 << ch;
    }
    return v;
}

/* ---- DSP ---- */
enum { PLAY_OFF, PLAY_DMA, PLAY_SILENCE };
static struct {
    uint8_t cmd, arg[2];
    int need, have;
    uint8_t rx[16], rx_last;
    int rx_n;
    bool reset_line;
    uint64_t reset_done, irq_at, busy_until;    /* 0 = nothing pending */
    uint8_t test, tc, mixer_index, mixer[256];
    uint16_t block;
    bool speaker;
    int kind;
    bool paused, starved, repeat;               /* starved: the DMA controller has nothing for us */
    uint32_t left;                              /* bytes of the current block still to play */
    uint64_t t0, k;                             /* sample k is due at t0 + k periods */
    uint8_t sample;
    float level;
} S;
static StepSynth g_synth;

static uint64_t sample_time(uint64_t k) { return S.t0 + k * (256u - S.tc) * ICOUNT_HZ / 1000000; }
static void rebase(uint64_t t) { S.t0 = t; S.k = 0; }
static bool running(void) { return S.kind && !S.paused && !S.starved; }

static void drive(uint64_t when) {
    float v = S.speaker ? (S.sample - 128) / 128.0f : 0;
    if (v != S.level) { if (audio_wanted()) step_add(&g_synth, when, v - S.level); S.level = v; }
}
static void schedule(void) {
    uint64_t when = S.irq_at;
    if (running()) { uint64_t end = sample_time(S.k + S.left); if (!when || end < when) when = end; }
    if (when) event_at(EV_SB, when); else event_cancel(EV_SB);
}

void sb_run(uint64_t now) {                     /* stops at the end of a block: the event goes on from there */
    while (running() && S.left) {
        uint64_t when = sample_time(S.k);
        if (when > now) break;
        if (S.kind == PLAY_DMA) {
            int v = dma_read(SB_DMA);
            if (v < 0) { S.starved = true; break; }
            S.sample = (uint8_t)v;
            drive(when);
        }
        S.k++;
        S.left--;
    }
}
static void on_event(uint64_t when) {
    audio_sync();
    if (S.irq_at && S.irq_at <= when) { S.irq_at = 0; pic_raise(SB_IRQ); }
    if (running() && !S.left && sample_time(S.k) <= when) {
        rebase(sample_time(S.k));
        if (S.repeat) S.left = S.block + 1u; else S.kind = PLAY_OFF;
        pic_raise(SB_IRQ);
    }
    schedule();
}
static void play(int kind, uint32_t length, bool repeat) {
    S.kind = kind; S.left = length; S.repeat = repeat; S.paused = S.starved = false;
    rebase(cpu_now());
    schedule();
}

static void rx_push(uint8_t v) { if (S.rx_n < (int)sizeof S.rx) S.rx[S.rx_n++] = v; }

static int arg_count(uint8_t cmd) {
    switch (cmd) {
    case 0x10: case 0x38: case 0x40: case 0xE0: case 0xE2: case 0xE4: return 1;
    case 0x14: case 0x15: case 0x16: case 0x17: case 0x24: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80: return 2;
    default: return 0;
    }
}
static void command(void) {
    uint32_t len = (S.arg[0] | S.arg[1] << 8) + 1u;
    uint64_t now = cpu_now();
    switch (S.cmd) {
    case 0x10: S.sample = S.arg[0]; drive(now); break;                  /* direct output */
    case 0x14: case 0x15: play(PLAY_DMA, len, false); break;
    case 0x1C: case 0x90: play(PLAY_DMA, S.block + 1u, true); break;
    case 0x91: play(PLAY_DMA, S.block + 1u, false); break;
    case 0x80: play(PLAY_SILENCE, len, false); break;
    case 0x20: rx_push(0x80); break;                                    /* input: silence */
    case 0x40: if (S.kind) { rebase(sample_time(S.k)); S.tc = S.arg[0]; schedule(); } else S.tc = S.arg[0]; break;
    case 0x48: S.block = (uint16_t)(len - 1); break;
    case 0xD0: if (S.kind) { S.paused = true; schedule(); } break;
    case 0xD4: if (S.kind && S.paused) { S.paused = false; rebase(now); schedule(); } break;
    case 0xD1: S.speaker = true; drive(now); break;
    case 0xD3: S.speaker = false; drive(now); break;
    case 0xD8: rx_push(S.speaker ? 0xFF : 0x00); break;
    case 0xDA: S.repeat = false; break;
    case 0xE0: rx_push((uint8_t)~S.arg[0]); break;
    case 0xE1: rx_push(2); rx_push(1); break;
    case 0xE4: S.test = S.arg[0]; break;
    case 0xE8: rx_push(S.test); break;
    case 0xF2: S.irq_at = now + INSTR_US(8); schedule(); break;
    case 0xF8: rx_push(0); break;
    case 0x38: break;                                                   /* MIDI output: no device */
    default: {
        static bool logged[256];
        if (!logged[S.cmd]) log_msg("sound blaster: command %02x is not implemented", S.cmd);
        logged[S.cmd] = true;
    }
    }
}
static void dsp_write(uint8_t v) {
    S.busy_until = cpu_now() + INSTR_US(4);
    if (S.need == 0) { S.cmd = v; S.have = 0; S.arg[0] = S.arg[1] = 0; S.need = arg_count(v); }
    else { S.arg[S.have++] = v; S.need--; }
    if (S.need == 0) command();
}
static void dsp_reset(void) {
    S.kind = PLAY_OFF; S.need = 0; S.rx_n = 0; S.irq_at = 0; S.speaker = false; S.sample = 128;
    S.reset_done = cpu_now() + INSTR_US(60);
    drive(cpu_now());
    schedule();
}
/* The DSP serves the DMA transfer in the same loop as the command port: while it plays, the port is busy during
 * a part of every sample. The driver of the game waits for that moment before it stops a sound. */
static bool dsp_busy(void) {
    uint64_t now = cpu_now();
    if (now < S.busy_until || S.reset_done) return true;
    if (!running() || !S.left) return false;
    uint64_t next = sample_time(S.k), period = (256u - S.tc) * ICOUNT_HZ / 1000000;
    return next > now && next - now > period - period / 4;
}
static void rx_poll(void) { if (S.reset_done && cpu_now() >= S.reset_done) { S.reset_done = 0; rx_push(0xAA); } }

static uint8_t sb_in(uint16_t port) {
    isa_wait();
    audio_sync();
    rx_poll();
    switch (port & 15) {
    case 0x5: return S.mixer[S.mixer_index];
    case 0xA:
        if (S.rx_n) { S.rx_last = S.rx[0]; memmove(S.rx, S.rx + 1, (size_t)--S.rx_n); }
        return S.rx_last;
    case 0xC: return dsp_busy() ? 0xFF : 0x7F;
    case 0xE: return S.rx_n ? 0xFF : 0x7F;      /* also acknowledges the interrupt; the line is an edge for us */
    default: return 0xFF;
    }
}
static void sb_out(uint16_t port, uint8_t v) {
    isa_wait();
    audio_sync();
    switch (port & 15) {
    case 0x4: S.mixer_index = v; break;
    case 0x5: S.mixer[S.mixer_index] = v; break;                        /* remembered, without effect */
    case 0x6:
        if (S.reset_line && !(v & 1)) dsp_reset();
        S.reset_line = v & 1;
        break;
    case 0xC: rx_poll(); if (!S.reset_done) dsp_write(v); break;
    }
}

/* ---- 8237 ports ---- */
static void dma_changed(void) {                 /* the controller may have data again */
    if (S.starved && !(D.mask >> SB_DMA & 1)) { S.starved = false; rebase(cpu_now()); schedule(); }
}
static uint8_t dma_in(uint16_t port) {
    audio_sync();
    if (port >= 0x80) return D.page[port & 15];
    if (port < 8) {
        uint16_t v = port & 1 ? D.count[port >> 1] : D.addr[port >> 1];
        D.high = !D.high;
        return (uint8_t)(D.high ? v : v >> 8);
    }
    if (port == 8) { uint8_t v = D.status; D.status = 0; return v; }
    return port == 0xF ? 0xF0 | D.mask : 0xFF;
}
static void dma_out(uint16_t port, uint8_t v) {
    audio_sync();
    if (port >= 0x80) { D.page[port & 15] = v; return; }
    if (port < 8) {
        int ch = port >> 1;
        uint16_t *base = port & 1 ? &D.base_count[ch] : &D.base_addr[ch], *cur = port & 1 ? &D.count[ch] : &D.addr[ch];
        *base = (uint16_t)(D.high ? (*base & 0x00FF) | v << 8 : (*base & 0xFF00) | v);
        *cur = *base;
        D.high = !D.high;
        return;
    }
    switch (port) {
    case 0x0A: if (v & 4) D.mask |= 1 << (v & 3); else D.mask &= ~(1 << (v & 3)); break;
    case 0x0B: D.mode[v & 3] = v; break;
    case 0x0C: D.high = false; break;
    case 0x0D: D.high = false; D.mask = 15; D.status = 0; break;
    case 0x0E: D.mask = 0; break;
    case 0x0F: D.mask = v & 15; break;
    }
    dma_changed();
}

/* The low-pass filter behind the converter of the card: second order, a little brighter than the original. */
static struct { float b0, a1, a2, z1, z2; } F;
float sb_frame(void) {
    float x = step_next(&g_synth), y = F.b0 * x + F.z1;
    F.z1 = 2 * F.b0 * x - F.a1 * y + F.z2;
    F.z2 = F.b0 * x - F.a2 * y;
    return y;
}

void sb_init(void) {
    memset(&S, 0, sizeof S);
    memset(&D, 0, sizeof D);
    D.mask = 15;
    S.sample = 128;
    S.rx_last = 0xFF;
    step_init(&g_synth, 10);
    double w = tan(3.14159265358979 * 5500 / AUDIO_RATE), n = 1 / (1 + 1.41421356 * w + w * w);
    F.b0 = (float)(w * w * n); F.a1 = (float)(2 * (w * w - 1) * n); F.a2 = (float)((1 - 1.41421356 * w + w * w) * n);
    event_bind(EV_SB, on_event);
    io_register(0x00, 0x0F, dma_in, dma_out);
    io_register(0x80, 0x8F, dma_in, dma_out);
    io_register(SB_BASE + 4, SB_BASE + 6, sb_in, sb_out);
    io_register(SB_BASE + 8, SB_BASE + 9, opl_in, opl_out);
    io_register(SB_BASE + 0xA, SB_BASE + 0xA, sb_in, sb_out);
    io_register(SB_BASE + 0xC, SB_BASE + 0xC, sb_in, sb_out);
    io_register(SB_BASE + 0xE, SB_BASE + 0xE, sb_in, sb_out);
}
