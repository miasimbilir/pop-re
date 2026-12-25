#include "support.h"
#include <stdarg.h>

jmp_buf g_fatal_jmp;
bool g_fatal_armed, g_log_echo, g_automated = true;
char g_fatal_text[512], g_log_last[512];
unsigned g_log_count;
int g_pic_vector = -1;
uint32_t g_io_state = 1, g_io_hash, g_io_last[2], g_seed = 1;
int (*g_hle)(uint8_t trap);

void log_msg(const char *f, ...) {
    va_list a;
    va_start(a, f); vsnprintf(g_log_last, sizeof g_log_last, f, a); va_end(a);
    g_log_count++;
    if (g_log_echo) printf("log: %s\n", g_log_last);
}
void fatal(const char *f, ...) {
    va_list a;
    va_start(a, f); vsnprintf(g_fatal_text, sizeof g_fatal_text, f, a); va_end(a);
    if (g_fatal_armed) longjmp(g_fatal_jmp, 1);
    printf("FATAL: %s\n", g_fatal_text);
    cpu_dump();
    exit(3);
}
void cpu_dump(void) {
    printf("ax %04x cx %04x dx %04x bx %04x sp %04x bp %04x si %04x di %04x es %04x cs %04x ss %04x ds %04x ip %04x fl %04x\n",
           R.a.x, R.c.x, R.d.x, R.b.x, R.sp, R.bp, R.si, R.di, R.es, R.cs, R.ss, R.ds, R.ip, flags_get());
}

int  pic_pending(void) { return g_pic_vector; }
void pic_acknowledge(int v) { (void)v; g_pic_vector = -1; }

static void io_note(uint32_t v) { g_io_hash = (g_io_hash ^ v) * 0x01000193u + (uint32_t)cpu_now(); g_io_last[1] = g_io_last[0]; g_io_last[0] = v; }
uint8_t io_in8(uint16_t port) {
    g_io_state = g_io_state * 1103515245u + 12345u;
    uint8_t v = (uint8_t)(g_io_state >> 16);
    io_note(0x01000000u | (uint32_t)port << 8 | v);
    return v;
}
void io_out8(uint16_t port, uint8_t v) { io_note(0x02000000u | (uint32_t)port << 8 | v); }
uint16_t io_in16(uint16_t port) { uint16_t v = io_in8(port); return (uint16_t)(v | io_in8((uint16_t)(port + 1)) << 8); }
void io_out16(uint16_t port, uint16_t v) { io_out8(port, (uint8_t)v); io_out8((uint16_t)(port + 1), (uint8_t)(v >> 8)); }
/* Stands for every hook in engine_fuzz: makes the moment of the call visible in g_io_hash and now and then returns far like a hook that replaces a function. */
int stub_hook(void) {
    io_note(0x03000000u | R.a.x);
    if (io_in8(0xEEEE) & 3) return HOOK_CONTINUE;
    R.ip = pop16();
    R.cs = pop16();
    return HOOK_JUMP;
}
int hle_trap(uint8_t trap) { return g_hle ? g_hle(trap) : HLE_DONE; }

uint32_t rnd(void) { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 17; g_seed ^= g_seed << 5; return g_seed; }
uint16_t rnd16(void) {
    static const uint16_t edge[] = { 0, 1, 2, 7, 8, 9, 0x0F, 0x10, 0x7F, 0x80, 0x81, 0x99, 0x9A, 0xFE, 0xFF, 0x100, 0x101, 0x7FFE, 0x7FFF, 0x8000,
                                     0x8001, 0xFF00, 0xFF7F, 0xFF80, 0xFF81, 0xFFFE, 0xFFFF, 0x0F0F, 0x5555, 0xAAAA, 0x8080, 0x7F7F };
    uint32_t v = rnd();
    return v & 0x80000000u ? edge[v % (sizeof edge / sizeof *edge)] : (uint16_t)(v >> 8);
}
