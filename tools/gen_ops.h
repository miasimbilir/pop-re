/* Instruction semantics used by the translated chunks. recompile.py copies this file to <output>/ops.h.
 * The last argument 'n' is the set of flags that somebody can still observe (always a constant): everything else is
 * optimised away. Undefined flags follow the CPU conventions of the project (see src/runtime/interp.c for the reference). */
#ifndef GEN_OPS_H
#define GEN_OPS_H
#include "machine.h"

#ifdef _MSC_VER
#define OP static __forceinline
#else
#define OP static inline __attribute__((always_inline, unused))
#endif

enum { F_C = 1, F_P = 2, F_A = 4, F_Z = 8, F_S = 16, F_O = 32 };

/* Block entry: leave for the event queue when the deadline is reached, else pay for the whole block. */
#define LEAD(ip_, count) if (g_countdown <= 0) { R.ip = (ip_); cpu_poll(); return; } g_countdown -= (count)

OP uint8_t parity_even(uint8_t r) { return (uint8_t)(0x9669 >> ((r ^ r >> 4) & 15) & 1); }
OP void szp8(uint8_t r, int n) {
    if (n & F_S) R.sf = r >> 7;
    if (n & F_Z) R.zf = r == 0;
    if (n & F_P) R.pf = parity_even(r);
}
OP void szp16(uint16_t r, int n) {
    if (n & F_S) R.sf = (uint8_t)(r >> 15);
    if (n & F_Z) R.zf = r == 0;
    if (n & F_P) R.pf = parity_even((uint8_t)r);
}
OP void coa(int c, int o, int a, int n) {
    if (n & F_C) R.cf = (uint8_t)c;
    if (n & F_O) R.of = (uint8_t)o;
    if (n & F_A) R.af = (uint8_t)a;
}

#define ARITH(W, T)                                                                                                     \
OP T addc##W(T a, T b, unsigned c, int n) {                                                                             \
    uint32_t r = (uint32_t)a + b + c;                                                                                   \
    coa(r >> W & 1, ((a ^ r) & (b ^ r)) >> (W - 1) & 1, (a ^ b ^ r) >> 4 & 1, n);                                       \
    szp##W((T)r, n);                                                                                                    \
    return (T)r;                                                                                                        \
}                                                                                                                       \
OP T subc##W(T a, T b, unsigned c, int n) {                                                                             \
    uint32_t r = (uint32_t)a - b - c;                                                                                   \
    coa(r >> W & 1, ((a ^ b) & (a ^ r)) >> (W - 1) & 1, (a ^ b ^ r) >> 4 & 1, n);                                       \
    szp##W((T)r, n);                                                                                                    \
    return (T)r;                                                                                                        \
}                                                                                                                       \
OP T add##W(T a, T b, int n) { return addc##W(a, b, 0, n); }                                                            \
OP T adc##W(T a, T b, int n) { return addc##W(a, b, R.cf, n); }                                                         \
OP T sub##W(T a, T b, int n) { return subc##W(a, b, 0, n); }                                                            \
OP T sbb##W(T a, T b, int n) { return subc##W(a, b, R.cf, n); }                                                         \
OP void cmp##W(T a, T b, int n) { subc##W(a, b, 0, n); }                                                                \
OP T neg##W(T a, int n) { return subc##W(0, a, 0, n); }                                                                 \
OP T inc##W(T a, int n) { return addc##W(a, 1, 0, n & ~F_C); }                                                          \
OP T dec##W(T a, int n) { return subc##W(a, 1, 0, n & ~F_C); }                                                          \
OP T logic##W(T r, int n) { coa(0, 0, 0, n); szp##W(r, n); return r; }                                                  \
OP T and##W(T a, T b, int n) { return logic##W((T)(a & b), n); }                                                        \
OP T or##W(T a, T b, int n) { return logic##W((T)(a | b), n); }                                                         \
OP T xor##W(T a, T b, int n) { return logic##W((T)(a ^ b), n); }                                                        \
OP void test##W(T a, T b, int n) { logic##W((T)(a & b), n); }                                                           \
/* Shifts and rotates: count masked with 31, count 0 changes nothing. */                                                \
OP T shl##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    uint64_t r = (uint64_t)a << k;                                                                                      \
    int c = (int)(r >> W & 1);                                                                                          \
    coa(c, c ^ (int)(r >> (W - 1) & 1), 0, n);                                                                          \
    szp##W((T)r, n);                                                                                                    \
    return (T)r;                                                                                                        \
}                                                                                                                       \
OP T shr##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    uint32_t last = (uint32_t)a >> (k - 1);                                                                             \
    coa(last & 1, last >> (W - 1) & 1, 0, n);                                                                           \
    szp##W((T)(last >> 1), n);                                                                                          \
    return (T)(last >> 1);                                                                                              \
}                                                                                                                       \
OP T sar##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    int32_t last = (int32_t)(int##W##_t)a >> (k - 1);                                                                   \
    coa(last & 1, 0, 0, n);                                                                                             \
    szp##W((T)(last >> 1), n);                                                                                          \
    return (T)(last >> 1);                                                                                              \
}                                                                                                                       \
OP T rol##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    unsigned s = k & (W - 1);                                                                                           \
    T r = (T)((uint32_t)a << s | (uint32_t)a >> (W - s));                                                               \
    coa(r & 1, (r ^ r >> (W - 1)) & 1, 0, n & (F_C | F_O));                                                             \
    return r;                                                                                                           \
}                                                                                                                       \
OP T ror##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    unsigned s = k & (W - 1);                                                                                           \
    T r = (T)((uint32_t)a >> s | (uint32_t)a << (W - s));                                                               \
    coa(r >> (W - 1) & 1, (r >> (W - 1) ^ r >> (W - 2)) & 1, 0, n & (F_C | F_O));                                       \
    return r;                                                                                                           \
}                                                                                                                       \
OP T rcl##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    unsigned c = R.cf;                                                                                                  \
    while (k--) { unsigned out = a >> (W - 1) & 1; a = (T)(a << 1 | c); c = out; }                                      \
    coa((int)c, (int)(c ^ (a >> (W - 1) & 1)), 0, n & (F_C | F_O));                                                     \
    return a;                                                                                                           \
}                                                                                                                       \
OP T rcr##W(T a, unsigned k, int n) {                                                                                   \
    if (!(k &= 31)) return a;                                                                                           \
    unsigned c = R.cf;                                                                                                  \
    while (k--) { unsigned out = a & 1; a = (T)(a >> 1 | c << (W - 1)); c = out; }                                      \
    coa((int)c, (a >> (W - 1) ^ a >> (W - 2)) & 1, 0, n & (F_C | F_O));                                                 \
    return a;                                                                                                           \
}
ARITH(8, uint8_t)
ARITH(16, uint16_t)

/* Multiply: CF = OF = the upper half is significant; nothing else changes. */
OP void mul8(uint8_t v, int n)   { R.a.x = (uint16_t)(R.a.b.l * v); int c = R.a.b.h != 0; coa(c, c, 0, n & (F_C | F_O)); }
OP void imul8(uint8_t v, int n)  { int r = (int8_t)R.a.b.l * (int8_t)v; R.a.x = (uint16_t)r; int c = r != (int8_t)r; coa(c, c, 0, n & (F_C | F_O)); }
OP void mul16(uint16_t v, int n) { uint32_t r = (uint32_t)R.a.x * v; R.a.x = (uint16_t)r; R.d.x = (uint16_t)(r >> 16); int c = R.d.x != 0; coa(c, c, 0, n & (F_C | F_O)); }
OP void imul16(uint16_t v, int n) {
    int32_t r = (int32_t)(int16_t)R.a.x * (int16_t)v;
    R.a.x = (uint16_t)r; R.d.x = (uint16_t)((uint32_t)r >> 16);
    int c = r != (int16_t)r; coa(c, c, 0, n & (F_C | F_O));
}
OP uint16_t imul3(uint16_t a, uint16_t b, int n) {
    int32_t r = (int32_t)(int16_t)a * (int16_t)b;
    int c = r != (int16_t)r; coa(c, c, 0, n & (F_C | F_O));
    return (uint16_t)r;
}

/* Divide: false = divide error, registers unchanged. */
OP bool div8(uint8_t d) {
    uint16_t v = R.a.x;
    if (!d || v / d > 0xFF) return false;
    R.a.b.l = (uint8_t)(v / d); R.a.b.h = (uint8_t)(v % d);
    return true;
}
OP bool div16(uint16_t d) {
    uint32_t v = (uint32_t)R.d.x << 16 | R.a.x;
    if (!d || v / d > 0xFFFF) return false;
    R.a.x = (uint16_t)(v / d); R.d.x = (uint16_t)(v % d);
    return true;
}
/* v - q * d and not v % d: MSVC 19.44 optimises v / 4 together with v % 4 into code that returns the remainder -4 instead of 0. */
OP bool idiv8(uint8_t d8) {
    int v = (int16_t)R.a.x, d = (int8_t)d8, q = d ? v / d : 128;
    if (q > 127 || q < -128) return false;
    R.a.b.l = (uint8_t)q; R.a.b.h = (uint8_t)(v - q * d);
    return true;
}
OP bool idiv16(uint16_t d16) {
    int64_t v = (int32_t)((uint32_t)R.d.x << 16 | R.a.x), d = (int16_t)d16, q = d ? v / d : 32768;
    if (q > 32767 || q < -32768) return false;
    R.a.x = (uint16_t)q; R.d.x = (uint16_t)(v - q * d);
    return true;
}

/* String instructions. 's' is the source segment (DS or an override); the destination is always ES:DI. */
#define STEP(w) ((uint16_t)(R.df ? -(w) : (w)))
OP void movs8(uint16_t s)  { wr8(R.es, R.di, rd8(s, R.si)); R.si += STEP(1); R.di += STEP(1); }
OP void movs16(uint16_t s) { wr16(R.es, R.di, rd16(s, R.si)); R.si += STEP(2); R.di += STEP(2); }
OP void stos8(void)  { wr8(R.es, R.di, R.a.b.l); R.di += STEP(1); }
OP void stos16(void) { wr16(R.es, R.di, R.a.x); R.di += STEP(2); }
OP void lods8(uint16_t s)  { R.a.b.l = rd8(s, R.si); R.si += STEP(1); }
OP void lods16(uint16_t s) { R.a.x = rd16(s, R.si); R.si += STEP(2); }
OP void scas8(int n)  { cmp8(R.a.b.l, rd8(R.es, R.di), n); R.di += STEP(1); }
OP void scas16(int n) { cmp16(R.a.x, rd16(R.es, R.di), n); R.di += STEP(2); }
OP void cmps8(uint16_t s, int n)  { cmp8(rd8(s, R.si), rd8(R.es, R.di), n); R.si += STEP(1); R.di += STEP(1); }
OP void cmps16(uint16_t s, int n) { cmp16(rd16(s, R.si), rd16(R.es, R.di), n); R.si += STEP(2); R.di += STEP(2); }
OP void ins8(void)   { wr8(R.es, R.di, io_in8(R.d.x)); R.di += STEP(1); }
OP void ins16(void)  { wr16(R.es, R.di, io_in16(R.d.x)); R.di += STEP(2); }
OP void outs8(uint16_t s)  { io_out8(R.d.x, rd8(s, R.si)); R.si += STEP(1); }
OP void outs16(uint16_t s) { io_out16(R.d.x, rd16(s, R.si)); R.si += STEP(2); }
#define REP(op)       while (R.c.x) { op; R.c.x--; }
#define REPZ(op, z)   while (R.c.x) { op; R.c.x--; if (R.zf != (z)) break; }       /* z = 1: REPE, 0: REPNE */

OP void op_sti(void) { if (!R.iF) { R.iF = 1; cpu_irq_hint(); } }
OP void op_pusha(void) {
    uint16_t sp = R.sp;
    push16(R.a.x); push16(R.c.x); push16(R.d.x); push16(R.b.x); push16(sp); push16(R.bp); push16(R.si); push16(R.di);
}
OP void op_popa(void) {
    R.di = pop16(); R.si = pop16(); R.bp = pop16(); R.sp += 2; R.b.x = pop16(); R.d.x = pop16(); R.c.x = pop16(); R.a.x = pop16();
}
#endif
