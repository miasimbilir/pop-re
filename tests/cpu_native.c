/* Interpreter against the real processor (32-bit build, so that the one-byte INC/DEC, BCD, PUSHA ... still exist).
 * Every case runs one instruction twice: by interp_run() on R/M, and natively on a mirror of the memory (N). The native twin has a 66h
 * prefix for 16-bit operands; its memory operand is rewritten to an absolute address, after the processor itself computed the 16-bit
 * effective address with LEA. Flags Intel leaves undefined are masked in the comparison, then checked against the project conventions.
 * Usage: cpu_native [cases per form] [seed] [file for the list of covered forms] */
#include "support.h"
#include <windows.h>

enum { FC = 1, FP = 4, FA = 0x10, FZ = 0x40, FS = 0x80, FD = 0x400, FO = 0x800, FALL = FC | FP | FA | FZ | FS | FD | FO };
enum { AX, CX, DX, BX, SP, BP, SI, DI };
#define TEST_CS 0x1000
#define MEM_SIZE 0x100000

static const GenLeader LEADERS[1] = { { 0, 0, 0, 0 } };        /* everything is "untranslated": one instruction per interp_run() */
static const GenChunk CHUNKS[] = { 0 };
static const HookEntry HOOKS[] = { { 0, 0, 0, 0 } };
static const GenProgram PROGRAM = { "test", "", LEADERS, 0, CHUNKS, HOOKS, 0 };

static uint8_t *N;                      /* native mirror of M, 64 KB aligned */
static struct { uint32_t r[8], flags, taken, save_esp; } X;
static uint8_t *g_exec;
static uint8_t covered[3][256][256];    /* [0 none, 1 F2, 2 F3][opcode][modrm or 0] */
static unsigned long long g_cases, g_failures, g_faults, g_undef_cases, g_undef_agree;
static unsigned g_shown;

typedef struct {
    uint8_t code[16], nat[24];
    int len, nlen;
    int opnd;                           /* bytes of memory operand, 0 = none */
    uint16_t seg, off;                  /* its address */
    uint8_t *npos;                      /* where the native code finds it */
    unsigned undef;                     /* undefined flags */
    uint32_t base[8];                   /* native value = base + 16-bit value (address registers) */
    int span_di;                        /* bytes of ES:DI memory to compare around DI */
    bool jcc, may_fault, stack;
    char what[32];
} Case;

static uint8_t *emit(uint8_t *p, const char *hex) {
    for (; *hex; hex += 2) { unsigned v; sscanf(hex, "%2x", &v); *p++ = (uint8_t)v; }
    return p;
}
static uint8_t *emit32(uint8_t *p, const void *a) { uint32_t v = (uint32_t)(uintptr_t)a; memcpy(p, &v, 4); return p + 4; }

static void run_native(const uint8_t *code, int len, bool own_stack) {
    static const uint8_t order[8] = { AX, CX, DX, BX, BP, SI, DI, SP };
    uint8_t *p = emit(g_exec, "609C8925"); p = emit32(p, &X.save_esp);                      /* pushad; pushfd; mov [save],esp */
    p = emit(p, "C705"); p = emit32(p, &X.taken); p = emit32(p, (void *)1);
    p = emit(p, "FF35"); p = emit32(p, &X.flags); p = emit(p, "9D");                        /* push [flags]; popfd */
    for (int i = 0; i < 8; i++) {
        if (order[i] == SP && own_stack) continue;
        *p++ = 0x8B; *p++ = (uint8_t)(order[i] << 3 | 5); p = emit32(p, &X.r[order[i]]);
    }
    memcpy(p, code, len); p += len;
    p = emit(p, "C705"); p = emit32(p, &X.taken); p = emit32(p, 0);                         /* skipped by a taken jump (+10) */
    for (int i = 0; i < 8; i++) { *p++ = 0x89; *p++ = (uint8_t)(i << 3 | 5); p = emit32(p, &X.r[i]); }
    p = emit(p, "8B25"); p = emit32(p, &X.save_esp);
    p = emit(p, "9C8F05"); p = emit32(p, &X.flags);                                         /* pushfd; pop [flags] */
    p = emit(p, "9D61FCC3");
    ((void (*)(void))g_exec)();
}

static uint32_t native_fault(const uint8_t *code, int len) {        /* exception code of the instruction, 0 = none */
    __try { run_native(code, len, true); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
    return 0;
}

static uint16_t *reg(int i) { return &((uint16_t *)&R)[i]; }
static void poke(uint16_t seg, uint16_t off, uint8_t v) { M[LIN(seg, off)] = N[LIN(seg, off)] = v; }

static void random_state(void) {
    for (int i = 0; i < 8; i++) *reg(i) = rnd16();
    R.cs = TEST_CS;
    R.ds = (uint16_t)(0x2000 + rnd() % 0x6000);
    R.es = (uint16_t)(0x2000 + rnd() % 0x6000);
    R.ss = (uint16_t)(0x2000 + (rnd() % 6 << 12));          /* 64 KB aligned: the low half of ESP is SP */
    R.ip = (uint16_t)(rnd() % 8 ? rnd() : 0xFFFA + rnd() % 6);
    uint32_t f = rnd();
    R.cf = f & 1; R.pf = f >> 1 & 1; R.af = f >> 2 & 1; R.zf = f >> 3 & 1; R.sf = f >> 4 & 1; R.df = f >> 5 & 1; R.of = f >> 6 & 1;
    R.tf = 0; R.iF = f >> 7 & 1;
}
static int in_code(uint32_t lin) { uint32_t d = lin - LIN(R.cs, (uint16_t)(R.ip - 8)); return R.cs == TEST_CS && (d & 0xFFFFF) < 40; }

static void show(const Case *c, const Cpu *in, const char *why) {
    g_failures++;
    if (g_shown++ >= 40) return;
    printf("DIFF %s [", c->what);
    for (int i = 0; i < c->len; i++) printf("%02x", c->code[i]);
    printf("] %s\n  in     ", why);
    Cpu out = R; R = *in; cpu_dump(); R = out;
    printf("  interp "); cpu_dump();
    printf("  real   ax %04x cx %04x dx %04x bx %04x sp %04x bp %04x si %04x di %04x fl %04x taken %u\n", (uint16_t)X.r[AX], (uint16_t)X.r[CX],
           (uint16_t)X.r[DX], (uint16_t)X.r[BX], (uint16_t)X.r[SP], (uint16_t)X.r[BP], (uint16_t)X.r[SI], (uint16_t)X.r[DI], X.flags & FALL, X.taken);
    if (c->opnd) printf("  operand %04x:%04x = %02x%02x%02x%02x\n", c->seg, c->off, rd8(c->seg, (uint16_t)(c->off + 3)), rd8(c->seg, (uint16_t)(c->off + 2)),
                        rd8(c->seg, (uint16_t)(c->off + 1)), rd8(c->seg, c->off));
}

/* What the project says about flags Intel leaves undefined, from the instruction and its operands, not from the interpreter code. */
static const char *convention(const Case *c, const Cpu *in, uint32_t before, uint32_t after) {
    const uint8_t *q = c->code;
    while (*q == 0x26 || *q == 0x2E || *q == 0x36 || *q == 0x3E) q++;
    uint8_t op = q[0], group = q[1] >> 3 & 7;
    uint16_t fi = 0, fo = flags_get();
    { Cpu o = R; R = *in; fi = flags_get(); R = o; }
    int w = op & 1;
    bool is_logic = (op < 0x40 && (op & 7) < 6 && (op >> 3 == 1 || op >> 3 == 4 || op >> 3 == 6)) || op == 0x84 || op == 0x85 || op == 0xA8 || op == 0xA9 ||
                    (op >= 0x80 && op <= 0x83 && (group == 1 || group == 4 || group == 6)) || ((op | 1) == 0xF7 && group < 2);
    if (is_logic) return fo & FA ? "AF not 0 after a logic instruction" : NULL;
    if ((op | 1) == 0xF7 && (group == 4 || group == 5)) return (fi ^ fo) & (FS | FZ | FA | FP) ? "MUL changed SF/ZF/AF/PF" : NULL;
    if (op == 0x69 || op == 0x6B) return (fi ^ fo) & (FS | FZ | FA | FP) ? "IMUL changed SF/ZF/AF/PF" : NULL;
    if ((op | 1) == 0xF7 && group >= 6) return (fi ^ fo) & FALL ? "DIV changed flags" : NULL;
    if ((op | 1) == 0xC1 || (op >= 0xD0 && op <= 0xD3)) {
        int n = ((op | 1) == 0xC1 ? c->code[c->len - 1] : op < 0xD2 ? 1 : in->c.b.l) & 31, top = w ? 15 : 7;
        unsigned msb = after >> top & 1, next = after >> (top - 1) & 1, cf = fo & 1, of = fo >> 11 & 1;
        if (!n) return (fi ^ fo) & FALL ? "count 0 changed flags" : NULL;
        if (group >= 4 && fo & FA) return "AF not 0 after a shift";
        if (group < 4 && (fi ^ fo) & (FS | FZ | FA | FP)) return "rotate changed SF/ZF/AF/PF";
        switch (group) {
        case 1: case 3: return of != (msb ^ next) ? "OF convention (rotate right)" : NULL;
        case 5: return of != (n == 1 ? before >> top & 1 : 0) ? "OF convention (SHR)" : NULL;
        case 7: return of ? "OF convention (SAR)" : NULL;
        default: return of != (cf ^ msb) ? "OF convention (left)" : NULL;
        }
    }
    return NULL;
}
static uint32_t operand_value(const Case *c, int modrm_at) {
    uint8_t m = c->code[modrm_at];
    int w = c->code[modrm_at - 1] & 1;
    if (m >= 0xC0) return w ? *reg(m & 7) : ((uint8_t *)&R)[(m & 3) * 2 + (m >> 2 & 1)];
    return w ? rd16(c->seg, c->off) : rd8(c->seg, c->off);
}

static bool memory_differs(const Case *c, const Cpu *in, char *why) {
    static uint32_t full;
    if (c->opnd && c->npos) {           /* operand that wraps: compare the copy, then bring the mirror up to date */
        for (int i = 0; i < c->opnd; i++) {
            uint32_t a = LIN(c->seg, (uint16_t)(c->off + i));
            if (c->npos != &N[LIN(c->seg, c->off)]) N[a] = c->npos[i];
        }
        for (int i = -4; i < c->opnd + 4; i++) {
            uint32_t a = LIN(c->seg, (uint16_t)(c->off + i));
            if (M[a] != N[a]) { sprintf(why, "memory at %04x:%04x interp %02x real %02x", c->seg, (uint16_t)(c->off + i), M[a], N[a]); return true; }
        }
    }
    for (int i = -80; i < 80; i++) {
        uint32_t a = LIN(in->ss, (uint16_t)(in->sp + i));
        if (c->stack && M[a] != N[a]) { sprintf(why, "stack at sp%+d interp %02x real %02x", i, M[a], N[a]); return true; }
    }
    for (int i = -c->span_di; i < c->span_di; i++) {
        uint32_t a = LIN(in->es, (uint16_t)(in->di + i));
        if (M[a] != N[a]) { sprintf(why, "ES:DI%+d interp %02x real %02x", i, M[a], N[a]); return true; }
    }
    if (++full % 5000 == 0 && memcmp(M, N, MEM_SIZE)) { strcpy(why, "stray write somewhere in the last 5000 cases"); return true; }
    return false;
}

static void run_case(Case *c, int modrm_at) {
    Cpu in = R;
    uint32_t before = modrm_at ? operand_value(c, modrm_at) : 0;
    const char *bad = NULL;
    char why[128];
    for (int i = 0; i < 8; i++) X.r[i] = c->base[i] + *reg(i);
    if (!c->base[SP]) X.r[SP] = (uint32_t)(uintptr_t)&N[LIN(R.ss, 0)] + R.sp;
    if (!c->base[BP]) X.r[BP] = (uint32_t)(uintptr_t)&N[LIN(R.ss, 0)] + R.bp;
    X.flags = (flags_get() & FALL) | 0x202;
    uint8_t scratch[8];
    if (c->opnd) {
        if (c->off + c->opnd > 0x10000 || LIN(c->seg, c->off) + c->opnd > MEM_SIZE) {
            for (int i = 0; i < c->opnd; i++) scratch[i] = rd8(c->seg, (uint16_t)(c->off + i));
            c->npos = scratch;
        } else c->npos = &N[LIN(c->seg, c->off)];
        for (int i = 0; i + 4 <= c->nlen; i++) if (!memcmp(c->nat + i, "\xEF\xBE\xAD\xDE", 4)) { emit32(c->nat + i, c->npos); break; }
    }
    g_cases++;
    g_countdown = 1; g_deadline = 1000;
    uint16_t next = (uint16_t)(R.ip + c->len);
    interp_run();
    if (c->may_fault && R.cs != TEST_CS) {                  /* the interpreter says divide error: so must the processor */
        uint32_t code = native_fault(c->nat, c->nlen);
        g_faults++;
        Cpu out = R; R = in; uint16_t fl = flags_get(); R = out;
        if (code != 0xC0000094 && code != 0xC0000095 && !(modrm_at && (c->code[modrm_at] & 0xC7) == 0xC4)) bad = "interp faults, the processor does not";
        else if (R.cs != rd16(0, 2) || R.ip != rd16(0, 0)) bad = "divide error: vector 0 not taken";
        else if (rd16(R.ss, R.sp) != in.ip || rd16(R.ss, (uint16_t)(R.sp + 2)) != in.cs || rd16(R.ss, (uint16_t)(R.sp + 4)) != fl || (uint16_t)(in.sp - 6) != R.sp) bad = "divide error: wrong frame";
        else if (memcmp(&in, &R, 8) || in.bp != R.bp || in.si != R.si || in.di != R.di || R.iF) bad = "divide error: registers changed";
        for (int i = -6; i < 0; i++) N[LIN(in.ss, (uint16_t)(in.sp + i))] = M[LIN(in.ss, (uint16_t)(in.sp + i))];
        if (bad) show(c, &in, bad);
        return;
    }
    if (c->may_fault) {
        /* no fault expected: the divide is executed on the test stack, so make sure first */
        uint32_t save[8]; memcpy(save, X.r, sizeof save); uint32_t f = X.flags;
        if (!(modrm_at && (c->code[modrm_at] & 0xC7) == 0xC4) && native_fault(c->nat, c->nlen)) { show(c, &in, "the processor faults, interp does not"); return; }
        memcpy(X.r, save, sizeof save); X.flags = f;
    }
    run_native(c->nat, c->nlen, false);
    for (int i = 0; i < 8; i++) if ((uint16_t)(X.r[i] - c->base[i]) != *reg(i)) bad = "register";
    unsigned d = (X.flags ^ flags_get()) & FALL;
    if (d & ~c->undef) bad = "flags";
    if (c->undef) { g_undef_cases++; g_undef_agree += !(d & c->undef); }
    if (c->jcc ? R.ip != (uint16_t)(next + (X.taken ? (int8_t)c->code[c->len - 1] : 0)) : R.ip != next) bad = "ip";
    if (R.cs != in.cs || R.ds != in.ds || R.es != in.es || R.ss != in.ss) bad = "segment register";
    if (memory_differs(c, &in, why)) bad = why;
    if (!bad) bad = convention(c, &in, before, modrm_at ? operand_value(c, modrm_at) : 0);
    if (bad) { show(c, &in, bad); memcpy(N, M, MEM_SIZE); }
}

static void put_code(Case *c) { for (int i = 0; i < c->len; i++) poke(R.cs, (uint16_t)(R.ip + i), c->code[i]); }

/* Undefined flags by instruction (SDM volume 2). */
static unsigned undefined_flags(uint8_t op, int group, int count) {
    if (op < 0x40 || (op >= 0x80 && op <= 0x83)) { int f = op < 0x40 ? op >> 3 : group; return f == 1 || f == 4 || f == 6 ? FA : 0; }
    if (op == 0x84 || op == 0x85 || op == 0xA8 || op == 0xA9) return FA;
    if (op == 0x69 || op == 0x6B) return FS | FZ | FA | FP;
    if ((op | 1) == 0xF7) return group < 2 ? FA : group < 4 ? 0 : group < 6 ? FS | FZ | FA | FP : FALL & ~FD;
    if ((op | 1) == 0xC1 || (op >= 0xD0 && op <= 0xD3)) return !count ? 0 : (group >= 4 ? FA : 0) | (count != 1 ? FO : 0);
    return 0;
}

static void test_modrm(uint8_t op, int m, int imm_bytes, int cases) {
    int group = m >> 3 & 7, w = op & 1, mod = m >> 6, rm = m & 7;
    for (int k = 0; k < cases; k++) {
        Case c = { 0 };
        sprintf(c.what, "op %02x modrm %02x", op, m);
        random_state();
        if (op == 0xD2 || op == 0xD3) R.c.b.l = (uint8_t)(rnd() % 4 ? rnd() % 20 : rnd());
        c.stack = op == 0x8F || (op == 0xFF && group == 6);
        if (c.stack) R.sp = (uint16_t)(0x100 + rnd() % 0xFE00);
        uint8_t *p = c.code;
        int ovr = rnd() % 3 ? -1 : (int)(rnd() % 4);
        if (ovr >= 0) *p++ = (uint8_t)(0x26 | ovr << 3);
        *p++ = op;
        int at = (int)(p - c.code);
        *p++ = (uint8_t)m;
        if (mod == 1) *p++ = (uint8_t)rnd16();
        if (mod == 2 || (mod == 0 && rm == 6)) { uint16_t d = rnd16(); memcpy(p, &d, 2); p += 2; }
        if (mod != 3) {                 /* the processor computes the effective address */
            uint8_t lea[8] = { 0x66, 0x67, 0x8D, (uint8_t)(m & 0xC7) };
            memcpy(lea + 4, c.code + at + 1, 2);
            for (int i = 0; i < 8; i++) X.r[i] = *reg(i);
            X.flags = 0x202;
            run_native(lea, (int)(4 + (p - (c.code + at + 1))), true);
            c.off = (uint16_t)X.r[AX];
            bool stack_based = rm == 2 || rm == 3 || (rm == 6 && mod);
            c.seg = ovr >= 0 ? ((uint16_t *)&R)[8 + ovr] : stack_based ? R.ss : R.ds;
            c.opnd = w ? 2 : 1;
            if (in_code(LIN(c.seg, c.off)) || in_code(LIN(c.seg, (uint16_t)(c.off + 1)))) { k--; continue; }
            uint16_t v = rnd16();
            poke(c.seg, c.off, (uint8_t)v);
            if (w) poke(c.seg, (uint16_t)(c.off + 1), (uint8_t)(v >> 8));
        }
        uint8_t *imm = p;
        for (int i = 0; i < imm_bytes; i += 2) { uint16_t v = rnd16(); memcpy(p + i, &v, 2); }
        if ((op | 1) == 0xC1 && rnd() % 4) *imm = (uint8_t)(rnd() % 20);
        p += imm_bytes;
        c.len = (int)(p - c.code);
        p = c.nat;
        if (w || op == 0x8F) *p++ = 0x66;
        *p++ = op;
        *p++ = (uint8_t)(mod == 3 ? m : group << 3 | 5);
        if (mod != 3) p = emit(p, "EFBEADDE");
        memcpy(p, imm, imm_bytes);
        c.nlen = (int)(p + imm_bytes - c.nat);
        if (op == 0x8D) {               /* the instruction itself with 16-bit addressing */
            memcpy(c.nat, "\x66\x67", 2);
            memcpy(c.nat + 2, c.code + at - 1, c.len - at + 1);
            c.nlen = c.len - at + 3;
        }
        c.undef = undefined_flags(op, group, ((op | 1) == 0xC1 ? *imm : op < 0xD2 ? 1 : R.c.b.l) & 31);
        c.may_fault = (op | 1) == 0xF7 && group >= 6;
        if (c.may_fault && rnd() % 3) { /* make most divisions succeed */
            if (w) R.d.x = (uint16_t)(rnd() % 16 ? (group == 7 && R.a.x & 0x8000 ? 0xFFFF : rnd() & 3) : rnd());
            else R.a.b.h = (uint8_t)(group == 7 && R.a.b.l & 0x80 ? 0xFF : rnd() & 3);
        } else if (c.may_fault && rnd() & 1) {      /* quotients at the edge of the range */
            static const int32_t edge[2][8] = { { 0x7F, 0x80, -0x7F, -0x80, -0x81, 0xFF, 0x100, 0x7E }, { 0x7FFF, 0x8000, -0x7FFF, -0x8000, -0x8001, 0xFFFF, 0x10000, 0x7FFE } };
            uint32_t v = c.opnd ? w ? rd16(c.seg, c.off) : rd8(c.seg, c.off) : w ? *reg(rm) : ((uint8_t *)&R)[(rm & 3) * 2 + (rm >> 2)];
            int32_t d = group == 7 ? w ? (int16_t)v : (int8_t)v : (int32_t)v;
            uint32_t n = (uint32_t)edge[w][rnd() % 8] * (uint32_t)d + (d ? rnd() % 3 ? (uint32_t)((int32_t)(rnd() % 7) - 3) : (uint32_t)(abs(d) - 1) : 0);
            R.a.x = (uint16_t)n;
            if (w) R.d.x = (uint16_t)(n >> 16);
        }
        if (c.may_fault) R.sp = (uint16_t)(0x100 + rnd() % 0xFE00);
        put_code(&c);
        run_case(&c, op == 0x8D ? 0 : at);
        covered[0][op][m] = 1;
    }
}

/* Instructions without ModRM. rep: 0, F2, F3 */
static void test_plain(uint8_t op, uint8_t rep, int imm_bytes, unsigned undef, int cases) {
    int w = op & 1;
    bool string = (op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF);
    for (int k = 0; k < cases; k++) {
        Case c = { 0 };
        sprintf(c.what, "op %02x", op);
        random_state();
        c.undef = undef;
        c.stack = (op >= 0x50 && op < 0x70) || op == 0x9C || op == 0x9D || op == 0xC8 || op == 0xC9;
        if (c.stack) { R.sp = (uint16_t)(0x400 + rnd() % 0xF800); R.bp = (uint16_t)(0x400 + rnd() % 0xF800); }
        for (int i = -40; c.stack && i < 40; i++) poke(R.ss, (uint16_t)(R.sp + i), (uint8_t)rnd16());
        uint8_t *p = c.code, *q = c.nat;
        int ovr = -1;
        bool memory = string || op == 0xD7 || (op >= 0xA0 && op <= 0xA3);
        if (memory && rnd() % 3 == 0) { ovr = (int)(rnd() % 4); *p++ = (uint8_t)(0x26 | ovr << 3); }
        uint16_t seg = ovr >= 0 ? ((uint16_t *)&R)[8 + ovr] : R.ds;
        if (rep) *p++ = *q++ = rep;
        *p++ = op;
        if ((op < 0x40 && w) || (op >= 0x40 && op <= 0x9D) || (op >= 0xA0 && op <= 0xAF && w) || (op >= 0xB8 && op <= 0xC9)) *q++ = 0x66;
        *q++ = op;
        if (string) {
            if (rep) R.c.x = (uint16_t)(rnd() % 24);
            R.si = (uint16_t)(0x100 + rnd() % 0xFE00); R.di = (uint16_t)(0x100 + rnd() % 0xFE00);
            uint8_t fill = (uint8_t)rnd();                  /* long equal runs for the compare loops */
            for (int i = -52; i < 52; i++) {
                if (in_code(LIN(seg, (uint16_t)(R.si + i))) || in_code(LIN(R.es, (uint16_t)(R.di + i)))) continue;
                poke(seg, (uint16_t)(R.si + i), rnd() % 16 ? fill : (uint8_t)rnd());
                poke(R.es, (uint16_t)(R.di + i), rnd() % 16 ? fill : (uint8_t)rnd());
            }
            if (rnd() & 1) R.a.b.l = fill;
            if (rnd() & 1) R.a.b.h = R.a.b.l;
            c.base[SI] = (uint32_t)(uintptr_t)&N[LIN(seg, 0)];
            c.base[DI] = (uint32_t)(uintptr_t)&N[LIN(R.es, 0)];
            c.span_di = 56;
        } else if (op == 0xD7) {
            R.b.x = (uint16_t)(rnd() % 0xFF00);
            c.base[BX] = (uint32_t)(uintptr_t)&N[LIN(seg, 0)];
            if (in_code(LIN(seg, (uint16_t)(R.b.x + R.a.b.l)))) { k--; continue; }
            poke(seg, (uint16_t)(R.b.x + R.a.b.l), (uint8_t)rnd());
        } else if (op >= 0xA0 && op <= 0xA3) {
            c.seg = seg; c.off = rnd16(); c.opnd = w + 1;
            if (in_code(LIN(c.seg, c.off)) || in_code(LIN(c.seg, (uint16_t)(c.off + 1)))) { k--; continue; }
            uint16_t v = rnd16();
            poke(c.seg, c.off, (uint8_t)v);
            if (w) poke(c.seg, (uint16_t)(c.off + 1), (uint8_t)(v >> 8));
            memcpy(p, &c.off, 2); p += 2;
            q = emit(q, "EFBEADDE");
        }
        for (int i = 0; i < imm_bytes; i++) { uint16_t v = rnd16(); *p++ = *q++ = (uint8_t)v; }
        if (op == 0xC8) { q[-1] = p[-1] = (uint8_t)(rnd() & 1 ? 0 : rnd() % 40); }
        if (op == 0xD4) { c.may_fault = true; R.sp = (uint16_t)(0x100 + rnd() % 0xFE00); if (rnd() % 4) q[-1] = p[-1] = 10; }
        if (op == 0x9D) { uint8_t hi = (uint8_t)(rnd() & 0x0C); poke(R.ss, (uint16_t)(R.sp + 1), hi); }    /* TF, IOPL and NT stay clear */
        c.len = (int)(p - c.code); c.nlen = (int)(q - c.nat);
        put_code(&c);
        Cpu in = R;
        if (op == 0x9C) {               /* the image has the real IF and reserved bits: compare the arithmetic flags, copy the rest */
            uint16_t at = (uint16_t)(R.sp - 2), want = flags_get();
            g_countdown = 1; g_deadline = 1000; g_cases++;
            interp_run();
            for (int i = 0; i < 8; i++) X.r[i] = 0;
            X.r[SP] = (uint32_t)(uintptr_t)&N[LIN(in.ss, 0)] + in.sp; X.flags = (want & FALL) | 0x202;
            run_native(c.nat, c.nlen, false);
            uint16_t real = (uint16_t)(N[LIN(in.ss, at)] | N[LIN(in.ss, (uint16_t)(at + 1))] << 8), got = rd16(in.ss, at);
            if (got != want || (got ^ real) & (FALL | 0x02A) || R.sp != at) show(&c, &in, "pushf");
            poke(in.ss, at, (uint8_t)got); poke(in.ss, (uint16_t)(at + 1), (uint8_t)(got >> 8));
        } else run_case(&c, 0);
        covered[rep ? rep - 0xF1 : 0][op][0] = 1;
    }
}

static void test_jump(uint8_t op, int cases) {
    for (int k = 0; k < cases; k++) {
        Case c = { 0 };
        sprintf(c.what, "op %02x", op);
        random_state();
        if (op >= 0xE0) R.c.x = (uint16_t)(rnd() % 4 ? rnd() % 3 : rnd16());
        c.jcc = true;
        c.code[0] = op; c.code[1] = (uint8_t)rnd16(); c.len = 2;
        uint8_t *q = c.nat;
        if (op >= 0xE0) *q++ = 0x67;    /* CX, not ECX */
        *q++ = op; *q++ = 10;
        c.nlen = (int)(q - c.nat);
        put_code(&c);
        run_case(&c, 0);
        covered[0][op][0] = 1;
    }
}

int main(int argc, char **argv) {
    g_program = &PROGRAM;
    int n = argc > 1 ? atoi(argv[1]) : 40;
    g_seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) | 1 : 12345;
    setvbuf(stdout, NULL, _IONBF, 0);
    N = VirtualAlloc(NULL, MEM_SIZE + 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    g_exec = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!N || !g_exec) { printf("no memory\n"); return 2; }
    for (uint32_t i = 0; i < MEM_SIZE; i++) M[i] = (uint8_t)rnd();
    wr16(0, 0, 0x1234); wr16(0, 2, 0xF123);                                 /* INT 0 */
    memcpy(N, M, MEM_SIZE);

    static const uint8_t both[] = { 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B };
    for (int m = 0; m < 256; m++) {
        int g = m >> 3 & 7, mem = m < 0xC0;
        for (int op = 0; op < 0x40; op++) if ((op & 7) < 4) test_modrm((uint8_t)op, m, 0, n);
        for (int i = 0; i < 8; i++) test_modrm(both[i], m, 0, n);
        if (mem) test_modrm(0x8D, m, 0, n);
        test_modrm(0x80, m, 1, n); test_modrm(0x81, m, 2, n); test_modrm(0x82, m, 1, n); test_modrm(0x83, m, 1, n);
        test_modrm(0x69, m, 2, n); test_modrm(0x6B, m, 1, n);
        test_modrm(0xC0, m, 1, n * 4); test_modrm(0xC1, m, 1, n * 4);
        test_modrm(0xD0, m, 0, n); test_modrm(0xD1, m, 0, n); test_modrm(0xD2, m, 0, n * 4); test_modrm(0xD3, m, 0, n * 4);
        test_modrm(0xF6, m, g < 2 ? 1 : 0, n * 4); test_modrm(0xF7, m, g < 2 ? 2 : 0, n * 4);
        if (g < 2) { test_modrm(0xFE, m, 0, n); test_modrm(0xFF, m, 0, n); }
        if (g == 6) test_modrm(0xFF, m, 0, n);
        if (g == 0) { test_modrm(0x8F, m, 0, n); test_modrm(0xC6, m, 1, n); test_modrm(0xC7, m, 2, n); }
    }
    int many = n * 50;
    for (int op = 4; op < 0x40; op += 8) { test_plain((uint8_t)op, 0, 1, undefined_flags((uint8_t)op, 0, 0), many); test_plain((uint8_t)(op + 1), 0, 2, undefined_flags((uint8_t)op, 0, 0), many); }
    test_plain(0x27, 0, 0, FO, many); test_plain(0x2F, 0, 0, FO, many);                                         /* DAA DAS */
    test_plain(0x37, 0, 0, FO | FS | FZ | FP, many); test_plain(0x3F, 0, 0, FO | FS | FZ | FP, many);           /* AAA AAS */
    test_plain(0xD4, 0, 1, FO | FA | FC, many); test_plain(0xD5, 0, 1, FO | FA | FC, many);                     /* AAM AAD */
    for (int op = 0x40; op <= 0x61; op++) test_plain((uint8_t)op, 0, 0, 0, many);
    test_plain(0x68, 0, 2, 0, many); test_plain(0x6A, 0, 1, 0, many);
    for (int op = 0x90; op <= 0x99; op++) test_plain((uint8_t)op, 0, 0, 0, many);
    for (int op = 0x9C; op <= 0xA7; op++) test_plain((uint8_t)op, 0, 0, 0, many);
    test_plain(0xA8, 0, 1, FA, many); test_plain(0xA9, 0, 2, FA, many);
    for (int op = 0xAA; op <= 0xAF; op++) test_plain((uint8_t)op, 0, 0, 0, many);
    for (int op = 0xA4; op <= 0xAF; op++) if (op != 0xA8 && op != 0xA9) { test_plain((uint8_t)op, 0xF3, 0, 0, many); test_plain((uint8_t)op, 0xF2, 0, 0, many); }
    for (int op = 0xB0; op <= 0xBF; op++) test_plain((uint8_t)op, 0, op < 0xB8 ? 1 : 2, 0, many);
    test_plain(0xC8, 0, 3, 0, many); test_plain(0xC9, 0, 0, 0, many);
    test_plain(0xD6, 0, 0, 0, many); test_plain(0xD7, 0, 0, 0, many);
    test_plain(0xF5, 0, 0, 0, many); test_plain(0xF8, 0, 0, 0, many); test_plain(0xF9, 0, 0, 0, many); test_plain(0xFC, 0, 0, 0, many); test_plain(0xFD, 0, 0, 0, many);
    for (int op = 0x70; op < 0x80; op++) test_jump((uint8_t)op, many);
    for (int op = 0xE0; op < 0xE4; op++) test_jump((uint8_t)op, many);

    if (memcmp(M, N, MEM_SIZE)) { printf("DIFF memory images differ at the end\n"); g_failures++; }
    printf("native: %llu cases, %llu differences; %llu divide errors confirmed; undefined flags: real processor equals the convention in %llu of %llu cases\n",
           g_cases, g_failures, g_faults, g_undef_agree, g_undef_cases);
    if (argc > 3) {
        FILE *f = fopen(argv[3], "w");
        if (!f) { printf("cannot write %s\n", argv[3]); return 2; }
        for (int r = 0; r < 3; r++) for (int op = 0; op < 256; op++) for (int m = 0; m < 256; m++)
            if (covered[r][op][m]) fprintf(f, "%s%02x %02x\n", r ? r == 1 ? "f2 " : "f3 " : "", op, m);
        fclose(f);
    }
    return g_failures != 0;
}
