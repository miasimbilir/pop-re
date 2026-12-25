/* Translated code against the interpreter: starts both engines at every translated leader of the game with the same random registers,
 * lets them run for a few blocks and compares registers, flags, all of memory, port accesses and the clock.
 * The game image is the real one (relocated); interrupt vectors point at IRETs, ports return a fixed pseudo-random sequence, hooks are
 * replaced by stub_hook(). Runs that modify the code segments are not compared (the translation assumes constant code).
 * Usage: engine_fuzz <v10|v11|v13|v14> <PRINCE.EXE> [runs per leader] [seed] [cs:ip image-relative: only this leader] */
#include "support.h"
#include "../src/ui/addresses.h"

#define DGROUP   (IMAGE_SEG + AT(DATA_SEG))
#define MEM_SIZE 0x100000

typedef struct { Cpu r; uint64_t now; uint32_t io; int stop; char text[sizeof g_fatal_text]; } Outcome;     /* stop: 1 clock, 2 fatal */

static uint8_t g_base[MEM_SIZE], g_after[MEM_SIZE];
static int g_stop;
static uint32_t g_code_end;             /* image offset behind the last translated block */
static uint64_t g_irq_at;
static unsigned long long g_chunk_calls;

static void on_end(uint64_t when) { (void)when; g_stop = 1; g_quit = true; }        /* g_quit: also ends a HLT */
static void on_irq(uint64_t when) { (void)when; g_pic_vector = 8; }

static void execute(int engine, const Cpu *start, int length, uint32_t io_seed, Outcome *o) {
    memcpy(M, g_base, MEM_SIZE);
    R = *start;
    g_engine = engine;
    g_stop = 0;
    g_quit = false;
    g_pic_vector = -1;
    g_io_state = io_seed; g_io_hash = 0;
    g_deadline = 1000000 + 0x100000; g_countdown = 0x100000;
    event_at(EV_PIT0, 1000000 + (uint64_t)length);
    if (g_irq_at) event_at(EV_KBD, 1000000 + g_irq_at); else event_cancel(EV_KBD);
    o->text[0] = 0;
    g_fatal_armed = true;
    if (setjmp(g_fatal_jmp)) { g_stop = 2; strcpy(o->text, g_fatal_text); }
    else while (!g_stop) {
        const GenLeader *l = engine == ENGINE_GEN ? gen_find(R.cs, R.ip) : NULL;
        if (l) { g_chunk_calls++; gen_chunks[l->chunk](); }
        else interp_run();
    }
    g_fatal_armed = false;
    o->r = R; o->now = cpu_now(); o->io = g_io_hash; o->stop = g_stop;
}

static uint32_t first_difference(const uint8_t *a, const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) return i;
    return n;
}
/* 0 = equal, 1 = different, -1 = the run changed code */
static int compare(const Cpu *start, int length, uint32_t io_seed, Outcome *a, Outcome *b) {
    execute(ENGINE_INTERP, start, length, io_seed, a);
    if (memcmp(M + IMAGE_SEG * 16, g_base + IMAGE_SEG * 16, g_code_end)) return -1;
    memcpy(g_after, M, MEM_SIZE);
    execute(ENGINE_GEN, start, length, io_seed, b);
    return memcmp(&a->r, &b->r, sizeof a->r) || a->now != b->now || a->io != b->io || a->stop != b->stop || strcmp(a->text, b->text) || memcmp(M, g_after, MEM_SIZE);
}

static void print_cpu(const char *what, const Outcome *o) {
    Cpu keep = R;
    R = o->r;
    printf("  %-7s", what); cpu_dump();
    if (o->stop == 2) printf("         stopped by: %s\n", o->text);
    R = keep;
}
static void report(const Cpu *start, int length, uint32_t io_seed) {
    static Outcome a, b;
    int n = 1;
    while (n < length && compare(start, n, io_seed, &a, &b) != 1) n++;                      /* shortest run that shows it */
    uint16_t cs = start->cs, ip = start->ip;
    if (n > 1) { execute(ENGINE_INTERP, start, n - 1, io_seed, &a); cs = a.r.cs; ip = a.r.ip; }
    compare(start, n, io_seed, &a, &b);
    printf("DIFF after %d instructions; suspect block %04x:%04x (start %04x:%04x)\n", n, (uint16_t)(cs - IMAGE_SEG), ip, start->cs - IMAGE_SEG, start->ip);
    static Outcome s; s.r = *start; s.stop = 1;
    print_cpu("start", &s); print_cpu("interp", &a); print_cpu("gen", &b);
    if (a.now != b.now) printf("  clock: interp %llu gen %llu\n", (unsigned long long)a.now, (unsigned long long)b.now);
    if (a.io != b.io) printf("  port accesses differ\n");
    uint32_t at = first_difference(M, g_after, MEM_SIZE);
    if (at < MEM_SIZE) printf("  memory %05x: interp %02x gen %02x (before %02x)\n", at, g_after[at], M[at], g_base[at]);
}

static void load_game(const char *path) {
    static uint8_t f[0x40000];
    FILE *h = fopen(path, "rb");
    if (!h) { printf("cannot read %s\n", path); exit(2); }
    size_t n = fread(f, 1, sizeof f, h);
    fclose(h);
    const uint16_t *w = (const uint16_t *)f;
    uint32_t head = w[4] * 16u;
    if (n < 64 || w[0] != 0x5A4D || head >= n) { printf("%s is not an MZ program\n", path); exit(2); }
    for (uint32_t i = 0; i < MEM_SIZE; i++) M[i] = (uint8_t)(rnd() >> 8);
    memcpy(M + IMAGE_SEG * 16, f + head, n - head);
    const uint16_t *rel = (const uint16_t *)(f + w[12]);
    for (int i = 0; i < w[3]; i++) {
        uint16_t seg = (uint16_t)(IMAGE_SEG + rel[i * 2 + 1]);
        wr16(seg, rel[i * 2], (uint16_t)(rd16(seg, rel[i * 2]) + IMAGE_SEG));
    }
    memset(M + ROM_SEG * 16, 0xCF, 0x10000);
    for (int i = 0; i < 256; i++) { wr16(0, (uint16_t)(i * 4), (uint16_t)(i * 16)); wr16(0, (uint16_t)(i * 4 + 2), ROM_SEG); }
    memcpy(g_base, M, MEM_SIZE);
}

static void random_cpu(Cpu *r, const GenLeader *l) {
    memset(r, 0, sizeof *r);
    r->a.x = rnd16(); r->b.x = rnd16(); r->c.x = rnd16(); r->d.x = rnd16(); r->si = rnd16(); r->di = rnd16();
    if (rnd() & 1) r->c.x &= 0x1F;
    r->cs = l->cs; r->ip = l->ip;
    uint16_t high = (uint16_t)(0x2A00 + rnd() % 0x6500);
    r->ds = rnd() % 4 ? DGROUP : high;
    r->es = rnd() % 3 == 0 ? DGROUP : rnd() & 1 ? 0xA000 : (uint16_t)(0x2A00 + rnd() % 0x6500);
    r->ss = rnd() & 1 ? DGROUP : (uint16_t)(0x2A00 + rnd() % 0x6500);
    r->sp = (uint16_t)(r->ss == DGROUP ? 0x6000 + rnd() % 0x1400 : 0x100 + rnd() % 0xFE00) & ~1;
    r->bp = rnd() % 4 ? (uint16_t)(r->sp + (rnd() % 64 & ~1u)) : rnd16();
    uint32_t f = rnd();
    r->cf = f & 1; r->pf = f >> 1 & 1; r->af = f >> 2 & 1; r->zf = f >> 3 & 1; r->sf = f >> 4 & 1; r->of = f >> 5 & 1; r->iF = f >> 6 & 1;
    r->df = (f >> 7) % 8 == 0;
}

int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: engine_fuzz <v10|v11|v13|v14> <exe> [runs per leader] [seed] [cs:ip]\n"); return 2; }
    for (int i = 0; gen_programs[i]; i++) if (!strcmp(gen_programs[i]->id, argv[1])) g_program = gen_programs[i];
    g_version = version_find(g_program->sha256);
    argc--; argv++;
    int runs = argc > 2 ? atoi(argv[2]) : 10;
    uint32_t seed = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1;
    unsigned cs = 0, ip = 0;
    bool one = argc > 4 && sscanf(argv[4], "%x:%x", &cs, &ip) == 2;
    if (!gen_leader_count) { printf("engine_fuzz: no translated code linked\n"); return 0; }
    const GenLeader *last = &gen_leaders[gen_leader_count - 1];
    g_code_end = (last->cs - IMAGE_SEG) * 16u + last->ip + last->ninsn * 15u;
    g_seed = 0x12345;
    load_game(argv[1]);
    event_bind(EV_PIT0, on_end);
    event_bind(EV_KBD, on_irq);
    unsigned total = 0, skipped = 0, different = 0, bad_leaders = 0, fatals = 0;
    for (unsigned i = 0; i < gen_leader_count; i++) {
        const GenLeader *l = &gen_leaders[i];
        if (one && (l->cs != cs + IMAGE_SEG || l->ip != ip)) continue;
        bool shown = false;
        for (int k = 0; k < runs; k++) {
            static Outcome a, b;
            Cpu start;
            g_seed = (seed * 0x9E3779B1u ^ i * 0x85EBCA77u ^ (uint32_t)k * 0xC2B2AE3Du) | 1;
            for (int w = 0; w < 4; w++) rnd();
            random_cpu(&start, l);
            int length = 1 + rnd() % (k & 1 ? 60 : 12);
            uint32_t io_seed = rnd();
            g_irq_at = rnd() % 4 ? 0 : 1 + rnd() % 20;
            total++;
            int d = compare(&start, length, io_seed, &a, &b);
            if (d < 0) { skipped++; continue; }
            fatals += a.stop == 2;
            if (!d) continue;
            different++;
            if (!shown) { bad_leaders++; if (bad_leaders <= 25) report(&start, length, io_seed); }
            shown = true;
        }
    }
    printf("engine_fuzz: %u leaders, %u runs, %u different (at %u leaders), %u not compared (code modified), %u ended at an invalid opcode in both, %llu calls of translated code\n",
           one ? 1 : gen_leader_count, total, different, bad_leaders, skipped, fatals, g_chunk_calls);
    return different != 0;
}
