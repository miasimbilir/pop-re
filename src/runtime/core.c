/* Dispatcher, virtual clock, events, interrupt delivery. */
#include "machine.h"
#include <stdlib.h>

Cpu R;
uint8_t M[0x100000 + 16];
int32_t g_countdown;
uint64_t g_deadline;
bool g_quit;
int g_engine = ENGINE_GEN;
static const GenProgram NO_PROGRAM = { "", "" };
const GenProgram *g_program = &NO_PROGRAM;

/* ---- flags ---- */
uint16_t flags_get(void) {
    return (uint16_t)(R.cf | 2 | R.pf << 2 | R.af << 4 | R.zf << 6 | R.sf << 7 | R.tf << 8 | R.iF << 9 | R.df << 10 | R.of << 11);
}
void flags_set(uint16_t v) {
    uint8_t old_if = R.iF;
    R.cf = v & 1; R.pf = v >> 2 & 1; R.af = v >> 4 & 1; R.zf = v >> 6 & 1; R.sf = v >> 7 & 1;
    R.tf = v >> 8 & 1; R.iF = v >> 9 & 1; R.df = v >> 10 & 1; R.of = v >> 11 & 1;
    if (R.iF && !old_if) cpu_irq_hint();
}

/* ---- events ---- */
static struct { EventFn fn; uint64_t when; bool on; } g_events[EV_COUNT];
static bool g_in_poll;

/* Move the deadline without moving the current time. */
static void set_deadline(uint64_t when) {
    uint64_t now = cpu_now();
    if (when < now) when = now;
    if (when - now > 0x3FFFFFFF) when = now + 0x3FFFFFFF;
    g_countdown = (int32_t)(when - now);
    g_deadline = when;
}
void event_bind(int id, EventFn fn) { g_events[id].fn = fn; }
void event_at(int id, uint64_t when) {
    g_events[id].when = when;
    g_events[id].on = true;
    if (!g_in_poll && when < g_deadline) set_deadline(when);
}
void event_cancel(int id) { g_events[id].on = false; }

void cpu_irq_hint(void) { if (!g_in_poll) set_deadline(cpu_now()); }
void cpu_idle(void) { g_countdown = 0; }

void cpu_int(uint8_t n, uint16_t ret_ip) {
    push16(flags_get());
    push16(R.cs);
    push16(ret_ip);
    R.iF = R.tf = 0;
    R.ip = rd16(0, (uint16_t)(n * 4));
    R.cs = rd16(0, (uint16_t)(n * 4 + 2));
}
void cpu_divide_error(uint16_t ip) {
    log_msg("divide error at %04x:%04x", R.cs, ip);
    cpu_int(0, ip);
}

void cpu_poll(void) {
    uint64_t now = cpu_now();
    g_in_poll = true;
    for (;;) {                                  /* earliest first, ties by id: deterministic */
        int best = -1;
        for (int i = 0; i < EV_COUNT; i++)
            if (g_events[i].on && g_events[i].when <= now && (best < 0 || g_events[i].when < g_events[best].when)) best = i;
        if (best < 0) break;
        g_events[best].on = false;
        g_events[best].fn(g_events[best].when);
    }
    g_in_poll = false;
    uint64_t next = now + 0x3FFFFFFF;
    for (int i = 0; i < EV_COUNT; i++) if (g_events[i].on && g_events[i].when < next) next = g_events[i].when;
    set_deadline(next);
    if (R.iF) {
        int v = pic_pending();
        if (v >= 0) { pic_acknowledge(v); cpu_int((uint8_t)v, R.ip); }
    }
}

/* ---- translated code lookup ---- */
static uint16_t *g_leader_index;                /* linear address -> index + 1 of the first leader there */
static const GenProgram *g_indexed;              /* the program it was made for */
static void leader_index_build(void) {
    g_indexed = g_program;
    free(g_leader_index);
    g_leader_index = calloc(0x100000, sizeof *g_leader_index);
    for (unsigned i = gen_leader_count; i-- > 0;) g_leader_index[LIN(gen_leaders[i].cs, gen_leaders[i].ip)] = (uint16_t)(i + 1);
}
const GenLeader *gen_find(uint16_t cs, uint16_t ip) {   /* leaders are sorted by linear address, then cs */
    if (g_indexed != g_program) leader_index_build();
    uint32_t lin = LIN(cs, ip);
    unsigned i = g_leader_index[lin];
    if (!i) return NULL;
    for (i--; i < gen_leader_count && LIN(gen_leaders[i].cs, gen_leaders[i].ip) == lin; i++)
        if (gen_leaders[i].cs == cs) return &gen_leaders[i];
    return NULL;
}
bool program_fits(const GenProgram *p) {
    for (unsigned i = 0; i < p->hook_count; i++)
        for (int k = 0; k < 4; k++) if (rd8(p->hooks[i].cs, (uint16_t)(p->hooks[i].ip + k)) != p->hooks[i].code[k]) return false;
    return true;
}
bool hooks_fit(void) {                          /* a packed program shows its code only after it has started */
    static bool fit;
    return fit || (fit = program_fits(g_program));
}
HookFn hook_find(uint16_t cs, uint16_t ip) {
    for (unsigned i = 0; i < gen_hook_count; i++) if (gen_hooks[i].cs == cs && gen_hooks[i].ip == ip) return gen_hooks[i].fn;
    return NULL;
}

void cpu_run(void) {
    while (!g_quit) {
        const GenLeader *l = g_engine == ENGINE_GEN ? gen_find(R.cs, R.ip) : NULL;
        if (l) gen_chunks[l->chunk]();
        else interp_run();
    }
}
