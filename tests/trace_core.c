/* Drop-in replacement for core.c in the "poptrace" build: inside a window of the virtual clock every block leader becomes a poll,
 * so both engines write one line per block. tests/compare_engines.py --bisect finds the first block that behaves differently.
 *   POP_TRACE=<file>  POP_TRACE_FROM=<icount>  POP_TRACE_TO=<icount>  POP_TRACE_MEM=<n>: hash the whole megabyte in every n-th line */
#define cpu_poll core_poll
#include "../src/runtime/core.c"
#undef cpu_poll
#include <stdio.h>

static FILE *t_file;
static uint64_t t_from, t_to, t_lines;
static unsigned t_mem;

static uint64_t memory_hash(void) {
    uint64_t h = 0xCBF29CE484222325u, v;
    for (uint32_t i = 0; i < 0x100000; i += 8) { memcpy(&v, M + i, 8); h = (h ^ v) * 0x9E3779B97F4A7C15u; h ^= h >> 29; }
    return h;
}
static void trace_open(void) {
    static bool done;
    if (done) return;
    done = true;
    const char *path = getenv("POP_TRACE"), *from = getenv("POP_TRACE_FROM"), *to = getenv("POP_TRACE_TO"), *mem = getenv("POP_TRACE_MEM");
    if (!path) return;
    t_from = from ? strtoull(from, NULL, 10) : 0;
    t_to = to ? strtoull(to, NULL, 10) : t_from + 1000000;
    t_mem = mem ? (unsigned)atoi(mem) : 1;
    if (!(t_file = fopen(path, "w"))) fatal("cannot write %s", path);
}
void cpu_poll(void) {
    trace_open();
    uint64_t now = cpu_now();
    if (t_file && now >= t_from && now < t_to) {
        fprintf(t_file, "%llu %04x:%04x ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x sp=%04x ds=%04x es=%04x ss=%04x fl=%04x", (unsigned long long)now,
                (uint16_t)(R.cs - (R.cs >= IMAGE_SEG && R.cs != ROM_SEG ? IMAGE_SEG : 0)), R.ip, R.a.x, R.b.x, R.c.x, R.d.x, R.si, R.di, R.bp, R.sp, R.ds, R.es, R.ss, flags_get());
        if (t_mem && t_lines % t_mem == 0) fprintf(t_file, " mem=%016llx", (unsigned long long)memory_hash());
        fputc('\n', t_file);
        t_lines++;
    }
    core_poll();
    if (!t_file) return;
    if (now >= t_to) { fclose(t_file); t_file = NULL; g_quit = true; return; }
    uint64_t next = now < t_from ? t_from : now + 1;
    if (next < g_deadline) set_deadline(next);
}
