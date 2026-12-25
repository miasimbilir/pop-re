/* 8254 timer: channel 0 = IRQ 0, channel 2 = speaker; plus system port 61h.
 *
 * Time is counted in input clock ticks (cpu_now() / ICOUNT_PER_PIT). A channel stores the tick at which the current
 * period began; counter values and the output level are computed from that when they are read. Channel 1 (memory
 * refresh) only exists as the toggling bit 4 of port 61h. */
#include "machine.h"

typedef struct {
    uint32_t reload, next;                      /* 1..65536; next: written while counting, used from the next period on */
    uint8_t mode, access, low;                  /* access: 1 low byte, 2 high byte, 3 low then high */
    bool write_high, read_high, latched, loaded, gate;
    uint16_t latch;
    uint64_t start;
} Channel;
static Channel g_ch[3];
static uint8_t g_port61;

static uint64_t tick_now(void) { return cpu_now() / ICOUNT_PER_PIT; }
static bool periodic(const Channel *c) { return c->mode == 2 || c->mode == 3; }

uint32_t pit_reload(int channel) { return g_ch[channel].reload; }

static uint64_t elapsed(const Channel *c) {     /* the count is loaded by the clock tick after the write */
    uint64_t t = tick_now();
    return c->loaded && c->gate && t > c->start ? t - c->start : 0;
}
static uint16_t counter(const Channel *c) {
    uint64_t e = elapsed(c);
    switch (c->mode) {
    case 2: return (uint16_t)(c->reload - e % c->reload);
    case 3: return (uint16_t)((c->reload - e * 2 % c->reload) & ~1u);       /* counts down by two, twice per period */
    default: return (uint16_t)(c->reload - e);
    }
}
static bool output(const Channel *c) {
    if (!c->loaded || !c->gate) return c->mode != 0;
    uint64_t e = elapsed(c);
    switch (c->mode) {
    case 2: return e % c->reload != c->reload - 1;
    case 3: return e % c->reload < (c->reload + 1) / 2;
    default: return e >= c->reload;
    }
}

static void schedule_irq0(void) { event_at(EV_PIT0, (g_ch[0].start + g_ch[0].reload) * ICOUNT_PER_PIT); }
static void irq0_event(uint64_t when) {
    Channel *c = &g_ch[0];
    pic_raise(0);
    if (!periodic(c)) return;
    c->start = when / ICOUNT_PER_PIT;
    c->reload = c->next;
    schedule_irq0();
}

static void load(int n, uint32_t count) {
    Channel *c = &g_ch[n];
    if (!count) count = 65536;
    c->next = count;
    if (n == 0 && c->loaded && periodic(c)) return;         /* no control word before: takes effect after this period */
    c->reload = count;
    c->start = tick_now() + 1;
    c->loaded = true;
    if (n == 0) schedule_irq0();
    if (n == 2) speaker_pit2(count, c->mode);
}

static uint8_t pit_in(uint16_t port) {
    if (port == 0x43) return 0xFF;
    Channel *c = &g_ch[port & 3];
    uint16_t v = c->latched ? c->latch : counter(c);
    bool high = c->access == 2 || (c->access == 3 && c->read_high);
    if (c->access == 3) c->read_high = !c->read_high;
    if (c->access != 3 || high) c->latched = false;
    return (uint8_t)(high ? v >> 8 : v);
}
static void latch(Channel *c) { if (!c->latched) { c->latch = counter(c); c->latched = true; } }
static void pit_out(uint16_t port, uint8_t v) {
    if (port != 0x43) {
        int n = port & 3;
        Channel *c = &g_ch[n];
        if (c->access == 1) load(n, v);
        else if (c->access == 2) load(n, (uint32_t)v << 8);
        else if (!c->write_high) { c->low = v; c->write_high = true; }
        else { c->write_high = false; load(n, (uint32_t)(v << 8 | c->low)); }
        return;
    }
    int n = v >> 6;
    if (n == 3) {                               /* read-back command (8254): counts only */
        if (!(v & 0x10)) log_msg("pit: status read-back is not supported");
        if (!(v & 0x20)) for (int i = 0; i < 3; i++) if (v >> (i + 1) & 1) latch(&g_ch[i]);
        return;
    }
    Channel *c = &g_ch[n];
    if (!(v & 0x30)) { latch(c); return; }
    if (v & 1) log_msg("pit: BCD counting is not supported");
    c->access = v >> 4 & 3;
    c->mode = v >> 1 & 7;
    if (c->mode > 5) c->mode -= 4;
    c->write_high = c->read_high = c->latched = c->loaded = false;          /* stops until a count is written */
    if (n == 0) event_cancel(EV_PIT0);
}

static uint8_t port61_in(uint16_t port) {
    (void)port;
    return (uint8_t)((g_port61 & 0x0F) | (tick_now() / 18 & 1) << 4 | output(&g_ch[2]) << 5);
}
static void port61_out(uint16_t port, uint8_t v) {
    (void)port;
    bool gate = v & 1;
    if (gate && !g_ch[2].gate) g_ch[2].start = tick_now() + 1;              /* the rising edge restarts the period */
    g_ch[2].gate = gate;
    if ((v ^ g_port61) & 3) speaker_gate(gate, v >> 1 & 1);
    g_port61 = v;
}

void pit_init(void) {
    memset(g_ch, 0, sizeof g_ch);
    g_port61 = 0;
    g_ch[0].gate = g_ch[1].gate = true;
    for (int i = 0; i < 3; i++) { g_ch[i].access = 3; g_ch[i].mode = 3; g_ch[i].reload = g_ch[i].next = 65536; }
    g_ch[1].reload = g_ch[1].next = 18;
    io_register(0x40, 0x43, pit_in, pit_out);
    io_register(0x61, 0x61, port61_in, port61_out);
    event_bind(EV_PIT0, irq0_event);
    g_ch[0].loaded = g_ch[1].loaded = true;     /* BIOS default: 18.2 Hz square wave on channel 0 */
    g_ch[0].start = g_ch[1].start = tick_now();
    schedule_irq0();
}
