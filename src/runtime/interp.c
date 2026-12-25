/* Reference interpreter: the real-mode instruction set of the 8086, 80186 and 80286, semantics from the Intel manuals.
 * It referees the translated code (same machine state, same leader rule) and runs whatever was not translated:
 * the ROM stubs and unknown addresses. Checked against the host processor by tests/cpu_native.c. */
#include "machine.h"
#include <stdlib.h>

/* ---- decoder state of the current instruction ---- */
static uint16_t s_ip;                   /* its address (first prefix byte) */
static int      s_credit;               /* instructions of the current block that are already paid for */
static bool     s_shadow;               /* previous instruction was MOV SS / POP SS / STI: no interrupt before the next one */
static bool     s_quit;                 /* leave interp_run after this instruction */
static bool     s_entered;              /* control arrived here in a way static analysis may not see (fallback log) */
static bool     s_has_seg;
static uint16_t s_seg;                  /* segment override */
static uint8_t  s_rep;                  /* 0, F2 or F3 */
static uint8_t  s_mod, s_reg, s_rm;     /* ModRM */
static uint16_t s_mseg, s_moff;         /* memory operand (s_mod != 3) */

static uint32_t *s_leader;              /* linear address -> index + 1 of the first leader there (sorted by address, then cs) */
static HookFn   *s_hook;                /* per leader */
static uint8_t  *s_known;               /* linear address: already logged, or a place where interrupted code goes on */
static inline void mark_return(uint16_t ip) { s_known[LIN(R.cs, ip)] = 1; }

/* The register file is laid out in instruction encoding order (see Cpu). */
#define REG16(i) (((uint16_t *)&R)[(i) & 7])
#define SREG(i)  (((uint16_t *)&R)[8 + ((i) & 3)])
#define REG8(i)  (((uint8_t *)&R)[((i) & 3) * 2 + ((i) >> 2 & 1)])
#define AL R.a.b.l
#define AH R.a.b.h
#define AX R.a.x
#define DX R.d.x

static inline uint8_t  fetch8(void)  { return M[LIN(R.cs, R.ip++)]; }
static inline uint16_t fetch16(void) { uint16_t v = fetch8(); return (uint16_t)(v | fetch8() << 8); }
static inline uint16_t fetch8s(void) { return (uint16_t)(int8_t)fetch8(); }
static inline uint16_t data_seg(uint16_t normal) { return s_has_seg ? s_seg : normal; }

static void jump(uint16_t cs, uint16_t ip) { R.cs = cs; R.ip = ip; s_credit = 0; }
static void jump_dyn(uint16_t cs, uint16_t ip) { jump(cs, ip); s_entered = true; }
static void interrupt(uint8_t n, uint16_t ret_ip) { mark_return(ret_ip); s_credit = 0; s_entered = true; cpu_int(n, ret_ip); }

static void bad_opcode(const char *what) {
    uint8_t b[6];
    for (int i = 0; i < 6; i++) b[i] = rd8(R.cs, (uint16_t)(s_ip + i));
    R.ip = s_ip;
    fatal("%s at %04x:%04x (%02x %02x %02x %02x %02x %02x)", what, R.cs, s_ip, b[0], b[1], b[2], b[3], b[4], b[5]);
}

static void modrm(void) {
    uint8_t m = fetch8();
    s_mod = m >> 6; s_reg = m >> 3 & 7; s_rm = m & 7;
    if (s_mod == 3) return;
    uint16_t seg = R.ds, off;
    switch (s_rm) {
    case 0:  off = (uint16_t)(R.b.x + R.si); break;
    case 1:  off = (uint16_t)(R.b.x + R.di); break;
    case 2:  off = (uint16_t)(R.bp + R.si); seg = R.ss; break;
    case 3:  off = (uint16_t)(R.bp + R.di); seg = R.ss; break;
    case 4:  off = R.si; break;
    case 5:  off = R.di; break;
    case 6:  if (s_mod) { off = R.bp; seg = R.ss; } else off = fetch16(); break;
    default: off = R.b.x; break;
    }
    if (s_mod == 1) off += fetch8s();
    else if (s_mod == 2) off += fetch16();
    s_mseg = data_seg(seg);
    s_moff = off;
}
static void need_memory(void) { if (s_mod == 3) bad_opcode("register form of a memory-only instruction"); }

static inline uint8_t  get8(void)  { return s_mod == 3 ? REG8(s_rm) : rd8(s_mseg, s_moff); }
static inline uint16_t get16(void) { return s_mod == 3 ? REG16(s_rm) : rd16(s_mseg, s_moff); }
static inline void put8(uint8_t v)   { if (s_mod == 3) REG8(s_rm) = v; else wr8(s_mseg, s_moff, v); }
static inline void put16(uint16_t v) { if (s_mod == 3) REG16(s_rm) = v; else wr16(s_mseg, s_moff, v); }
static inline uint16_t get(int w) { return w ? get16() : get8(); }
static inline void put(int w, uint16_t v) { if (w) put16(v); else put8((uint8_t)v); }

/* ---- arithmetic; w = 0 byte, 1 word ---- */
static inline uint8_t even_parity(uint8_t v) { v ^= v >> 4; return 0x9669 >> (v & 15) & 1; }
static inline void set_szp(uint16_t v, int w) {
    R.zf = v == 0;
    R.sf = v >> (w ? 15 : 7) & 1;
    R.pf = even_parity((uint8_t)v);
}
static inline uint16_t add(uint16_t a, uint16_t b, uint8_t carry, int w) {
    int bits = w ? 16 : 8;
    uint32_t full = (uint32_t)a + b + carry;
    uint16_t r = (uint16_t)(w ? full : full & 0xFF);
    R.cf = full >> bits & 1;
    R.af = (a ^ b ^ r) >> 4 & 1;
    R.of = ((a ^ r) & (b ^ r)) >> (bits - 1) & 1;
    set_szp(r, w);
    return r;
}
static inline uint16_t sub(uint16_t a, uint16_t b, uint8_t borrow, int w) {
    int bits = w ? 16 : 8;
    uint32_t full = (uint32_t)a - b - borrow;
    uint16_t r = (uint16_t)(w ? full : full & 0xFF);
    R.cf = full >> bits & 1;
    R.af = (a ^ b ^ r) >> 4 & 1;
    R.of = ((a ^ b) & (a ^ r)) >> (bits - 1) & 1;
    set_szp(r, w);
    return r;
}
static inline uint16_t logic(uint16_t r, int w) { R.cf = R.of = R.af = 0; set_szp(r, w); return r; }

static inline uint16_t alu(int op, uint16_t a, uint16_t b, int w) {     /* op 7 (CMP): the caller drops the result */
    switch (op) {
    case 0:  return add(a, b, 0, w);
    case 1:  return logic(a | b, w);
    case 2:  return add(a, b, R.cf, w);
    case 3:  return sub(a, b, R.cf, w);
    case 4:  return logic(a & b, w);
    case 6:  return logic(a ^ b, w);
    default: return sub(a, b, 0, w);
    }
}
static uint16_t inc(uint16_t v, int w) { uint8_t cf = R.cf; v = add(v, 1, 0, w); R.cf = cf; return v; }
static uint16_t dec(uint16_t v, int w) { uint8_t cf = R.cf; v = sub(v, 1, 0, w); R.cf = cf; return v; }

/* Shifts and rotates one bit at a time, which is how the manual defines them; the count is masked to 5 bits (80186 and later). */
static uint16_t shift(int op, uint16_t v, uint8_t count, int w) {
    int n = count & 31, top = w ? 15 : 7;
    uint16_t mask = w ? 0xFFFF : 0xFF;
    if (!n) return v;
    uint8_t before = 0;                 /* top bit before the last step */
    while (n--) {
        uint8_t hi = v >> top & 1, lo = v & 1, cf = R.cf;
        before = hi;
        switch (op) {
        case 0:  v = (uint16_t)(v << 1 | hi); R.cf = hi; break;                             /* ROL */
        case 1:  v = (uint16_t)(v >> 1 | lo << top); R.cf = lo; break;                      /* ROR */
        case 2:  v = (uint16_t)(v << 1 | cf); R.cf = hi; break;                             /* RCL */
        case 3:  v = (uint16_t)(v >> 1 | cf << top); R.cf = lo; break;                      /* RCR */
        case 5:  v = v >> 1; R.cf = lo; break;                                              /* SHR */
        case 7:  v = (uint16_t)(v >> 1 | hi << top); R.cf = lo; break;                      /* SAR */
        default: v = (uint16_t)(v << 1); R.cf = hi; break;                                  /* SHL, SAL */
        }
        v &= mask;
    }
    uint8_t msb = v >> top & 1;
    switch (op) {
    case 1: case 3: R.of = msb ^ (v >> (top - 1) & 1); break;
    case 5: R.of = before; break;
    case 7: R.of = 0; break;
    default: R.of = R.cf ^ msb; break;
    }
    if (op >= 4) { R.af = 0; set_szp(v, w); }
    return v;
}

static void divide_error(void) { mark_return(s_ip); s_credit = 0; s_entered = true; cpu_divide_error(s_ip); }

static void group_f6(int w) {           /* TEST NOT NEG MUL IMUL DIV IDIV */
    modrm();
    uint16_t v = get(w);
    switch (s_reg) {
    case 0: case 1: logic(v & (w ? fetch16() : fetch8()), w); break;
    case 2: put(w, (uint16_t)~v); break;
    case 3: put(w, sub(0, v, 0, w)); break;
    case 4:
        if (w) { uint32_t p = (uint32_t)AX * v; AX = (uint16_t)p; DX = (uint16_t)(p >> 16); R.cf = R.of = DX != 0; }
        else { AX = (uint16_t)(AL * v); R.cf = R.of = AH != 0; }
        break;
    case 5:
        if (w) { int32_t p = (int32_t)(int16_t)AX * (int16_t)v; AX = (uint16_t)p; DX = (uint16_t)((uint32_t)p >> 16); R.cf = R.of = p != (int16_t)p; }
        else { int p = (int8_t)AL * (int8_t)v; AX = (uint16_t)p; R.cf = R.of = p != (int8_t)p; }
        break;
    case 6:
        if (w) {
            uint32_t n = (uint32_t)DX << 16 | AX;
            if (!v || n / v > 0xFFFF) { divide_error(); return; }
            AX = (uint16_t)(n / v); DX = (uint16_t)(n % v);
        } else {
            uint16_t n = AX;
            if (!v || n / v > 0xFF) { divide_error(); return; }
            AL = (uint8_t)(n / v); AH = (uint8_t)(n % v);
        }
        break;
    default:                            /* the quotient truncates toward zero, the remainder has the sign of the dividend, as in C */
        if (w) {
            int64_t n = (int32_t)((uint32_t)DX << 16 | AX), d = (int16_t)v;
            if (!d || n / d != (int16_t)(n / d)) { divide_error(); return; }
            AX = (uint16_t)(n / d); DX = (uint16_t)(n % d);
        } else {
            int n = (int16_t)AX, d = (int8_t)v;
            if (!d || n / d != (int8_t)(n / d)) { divide_error(); return; }
            AL = (uint8_t)(n / d); AH = (uint8_t)(n % d);
        }
    }
}

static uint16_t imul16(uint16_t a, uint16_t b) {
    int32_t p = (int32_t)(int16_t)a * (int16_t)b;
    R.cf = R.of = p != (int16_t)p;
    return (uint16_t)p;
}

static void bcd_adjust(uint8_t op) {
    uint8_t al = AL, cf = R.cf;
    bool low = (al & 15) > 9 || R.af;
    switch (op) {
    case 0x27: case 0x2F: {             /* DAA, DAS */
        bool high = al > 0x99 || cf, minus = op == 0x2F;
        R.cf = high;
        if (low) { if (minus && al < 6) R.cf = 1; AL = (uint8_t)(minus ? AL - 6 : AL + 6); }
        if (high) AL = (uint8_t)(minus ? AL - 0x60 : AL + 0x60);
        R.af = low;
        set_szp(AL, 0);
        break;
    }
    case 0x37: if (low) AX += 0x106; R.af = R.cf = low; AL &= 15; break;                    /* AAA */
    default:   if (low) { AX -= 6; AH--; } R.af = R.cf = low; AL &= 15; break;              /* AAS */
    }
}

/* ---- string instructions: one element, or the whole REP loop as one instruction ---- */
static void string_op(uint8_t op) {
    int w = op & 1, step = R.df ? -(w + 1) : w + 1;
    uint16_t src = data_seg(R.ds);
    bool compare = op == 0xA6 || op == 0xA7 || op >= 0xAE;
    for (;;) {
        if (s_rep) { if (!R.c.x) return; R.c.x--; }
        switch (op & 0xFE) {
        case 0x6C: if (w) wr16(R.es, R.di, io_in16(DX)); else wr8(R.es, R.di, io_in8(DX)); R.di += step; break;         /* INS */
        case 0x6E: if (w) io_out16(DX, rd16(src, R.si)); else io_out8(DX, rd8(src, R.si)); R.si += step; break;         /* OUTS */
        case 0xA4: if (w) wr16(R.es, R.di, rd16(src, R.si)); else wr8(R.es, R.di, rd8(src, R.si)); R.si += step; R.di += step; break;
        case 0xA6: if (w) sub(rd16(src, R.si), rd16(R.es, R.di), 0, 1); else sub(rd8(src, R.si), rd8(R.es, R.di), 0, 0); R.si += step; R.di += step; break;
        case 0xAA: if (w) wr16(R.es, R.di, AX); else wr8(R.es, R.di, AL); R.di += step; break;
        case 0xAC: if (w) AX = rd16(src, R.si); else AL = rd8(src, R.si); R.si += step; break;
        default:   if (w) sub(AX, rd16(R.es, R.di), 0, 1); else sub(AL, rd8(R.es, R.di), 0, 0); R.di += step; break;    /* SCAS */
        }
        if (!s_rep || (compare && R.zf != (s_rep == 0xF3))) return;
    }
}

static bool condition(int cc) {
    bool r;
    switch (cc >> 1) {
    case 0:  r = R.of; break;
    case 1:  r = R.cf; break;
    case 2:  r = R.zf; break;
    case 3:  r = R.cf || R.zf; break;
    case 4:  r = R.sf; break;
    case 5:  r = R.pf; break;
    case 6:  r = R.sf != R.of; break;
    default: r = R.zf || R.sf != R.of; break;
    }
    return r != (cc & 1);
}
static void jump_short(bool taken) { uint16_t d = fetch8s(); if (taken) jump(R.cs, (uint16_t)(R.ip + d)); }

static void load_far(uint16_t *seg) {   /* LES, LDS */
    modrm(); need_memory();
    uint16_t off = get16();
    *seg = rd16(s_mseg, (uint16_t)(s_moff + 2));
    REG16(s_reg) = off;
}

static void enter(void) {
    uint16_t size = fetch16();
    int level = fetch8() & 31;
    push16(R.bp);
    uint16_t frame = R.sp;
    if (level) {
        for (int i = 1; i < level; i++) { R.bp -= 2; push16(rd16(R.ss, R.bp)); }
        push16(frame);
    }
    R.bp = frame;
    R.sp -= size;
}

static void group_ff(int w) {           /* INC DEC CALL CALLF JMP JMPF PUSH */
    modrm();
    if (!w && s_reg > 1) bad_opcode("invalid opcode");
    uint16_t v = get(w), seg;
    switch (s_reg) {
    case 0: put(w, inc(v, w)); break;
    case 1: put(w, dec(v, w)); break;
    case 2: mark_return(R.ip); push16(R.ip); jump_dyn(R.cs, v); break;
    case 3: need_memory(); seg = rd16(s_mseg, (uint16_t)(s_moff + 2)); mark_return(R.ip); push16(R.cs); push16(R.ip); jump_dyn(seg, v); break;
    case 4: jump_dyn(R.cs, v); break;
    case 5: need_memory(); jump_dyn(rd16(s_mseg, (uint16_t)(s_moff + 2)), v); break;
    case 6: push16(v); break;
    default: bad_opcode("invalid opcode");
    }
}

static void two_byte(void) {            /* 0F xx: the trap into C and the 80286 system instructions that exist in real mode */
    static uint8_t table_reg[2][6];     /* GDTR, IDTR: only stored and read back */
    uint8_t op = fetch8();
    if (op == 0xFF) {
        uint8_t n = fetch8();
        if (hle_trap(n) == HLE_WAIT) { R.ip = s_ip; cpu_idle(); }
        s_credit = 0;
        s_entered = true;
        s_quit = g_quit;
    } else if (op == 0x06) {            /* CLTS */
    } else if (op == 0x01) {
        modrm();
        if (s_reg < 4) {                /* SGDT SIDT LGDT LIDT */
            need_memory();
            uint8_t *t = table_reg[s_reg & 1];
            for (int i = 0; i < 6; i++)
                if (s_reg < 2) wr8(s_mseg, (uint16_t)(s_moff + i), i == 5 ? 0xFF : t[i]);
                else t[i] = rd8(s_mseg, (uint16_t)(s_moff + i));
        } else if (s_reg == 4) put16(0xFFF0);                                               /* SMSW: real mode, no coprocessor bits */
        else if (s_reg == 6) { if (get16() & 1) bad_opcode("switch to protected mode"); }   /* LMSW */
        else bad_opcode("invalid opcode");
    } else bad_opcode("invalid opcode");
}

/* ---- one instruction ---- */
static void step(void) {
    uint8_t op;
    uint16_t v, u;
    s_ip = R.ip; s_has_seg = false; s_rep = 0; s_shadow = false;
prefix:
    op = fetch8();
    int w = op & 1;
    if (op < 0x40 && (op & 7) < 6) {    /* ADD OR ADC SBB AND SUB XOR CMP in six operand forms */
        int f = op >> 3;
        switch (op & 7) {
        case 0: case 1: modrm(); u = w ? REG16(s_reg) : REG8(s_reg); v = alu(f, get(w), u, w); if (f != 7) put(w, v); return;
        case 2: modrm(); v = alu(f, REG8(s_reg), get8(), 0); if (f != 7) REG8(s_reg) = (uint8_t)v; return;
        case 3: modrm(); v = alu(f, REG16(s_reg), get16(), 1); if (f != 7) REG16(s_reg) = v; return;
        case 4: v = alu(f, AL, fetch8(), 0); if (f != 7) AL = (uint8_t)v; return;
        default: v = alu(f, AX, fetch16(), 1); if (f != 7) AX = v; return;
        }
    }
    switch (op) {
    case 0x26: s_seg = R.es; s_has_seg = true; goto prefix;
    case 0x2E: s_seg = R.cs; s_has_seg = true; goto prefix;
    case 0x36: s_seg = R.ss; s_has_seg = true; goto prefix;
    case 0x3E: s_seg = R.ds; s_has_seg = true; goto prefix;
    case 0xF2: case 0xF3: s_rep = op; goto prefix;
    case 0xF0: goto prefix;             /* LOCK */

    case 0x06: case 0x0E: case 0x16: case 0x1E: push16(SREG(op >> 3)); break;
    case 0x07: case 0x1F: v = pop16(); SREG(op >> 3) = v; break;
    case 0x17: v = pop16(); R.ss = v; s_shadow = true; break;
    case 0x0F: two_byte(); break;
    case 0x27: case 0x2F: case 0x37: case 0x3F: bcd_adjust(op); break;

    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: REG16(op) = inc(REG16(op), 1); break;
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: REG16(op) = dec(REG16(op), 1); break;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: v = REG16(op); push16(v); break;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: v = pop16(); REG16(op) = v; break;
    case 0x60: u = R.sp; for (int i = 0; i < 8; i++) push16(i == 4 ? u : REG16(i)); break;                      /* PUSHA */
    case 0x61: for (int i = 7; i >= 0; i--) { v = pop16(); if (i != 4) REG16(i) = v; } break;                   /* POPA */
    case 0x62:                                                                                                  /* BOUND */
        modrm(); need_memory();
        v = REG16(s_reg);
        if ((int16_t)v < (int16_t)get16() || (int16_t)v > (int16_t)rd16(s_mseg, (uint16_t)(s_moff + 2))) {
            interrupt(5, s_ip);
        }
        break;
    case 0x68: v = fetch16(); push16(v); break;
    case 0x6A: v = fetch8s(); push16(v); break;
    case 0x69: modrm(); v = get16(); u = fetch16(); REG16(s_reg) = imul16(v, u); break;
    case 0x6B: modrm(); v = get16(); u = fetch8s(); REG16(s_reg) = imul16(v, u); break;
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: string_op(op); break;

    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: jump_short(condition(op & 15)); break;

    case 0x80: case 0x81: case 0x82: case 0x83:
        modrm();
        u = op == 0x81 ? fetch16() : fetch8s();
        if (!w) u &= 0xFF;
        v = alu(s_reg, get(w), u, w);
        if (s_reg != 7) put(w, v);
        break;
    case 0x84: modrm(); logic(get8() & REG8(s_reg), 0); break;
    case 0x85: modrm(); logic(get16() & REG16(s_reg), 1); break;
    case 0x86: modrm(); v = get8(); put8(REG8(s_reg)); REG8(s_reg) = (uint8_t)v; break;
    case 0x87: modrm(); v = get16(); put16(REG16(s_reg)); REG16(s_reg) = v; break;
    case 0x88: modrm(); put8(REG8(s_reg)); break;
    case 0x89: modrm(); put16(REG16(s_reg)); break;
    case 0x8A: modrm(); REG8(s_reg) = get8(); break;
    case 0x8B: modrm(); REG16(s_reg) = get16(); break;
    case 0x8C: modrm(); if (s_reg > 3) bad_opcode("invalid segment register"); put16(SREG(s_reg)); break;
    case 0x8D: modrm(); need_memory(); REG16(s_reg) = s_moff; break;
    case 0x8E: modrm(); if (s_reg > 3 || s_reg == 1) bad_opcode("invalid segment register"); SREG(s_reg) = get16(); s_shadow = s_reg == 2; break;
    case 0x8F: modrm(); if (s_reg) bad_opcode("invalid opcode"); v = pop16(); put16(v); break;

    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: v = AX; AX = REG16(op); REG16(op) = v; break;
    case 0x98: AX = (uint16_t)(int8_t)AL; break;
    case 0x99: DX = AX & 0x8000 ? 0xFFFF : 0; break;
    case 0x9A: v = fetch16(); u = fetch16(); mark_return(R.ip); push16(R.cs); push16(R.ip); jump(u, v); break;
    case 0x9B: break;                                                                                           /* WAIT */
    case 0x9C: push16(flags_get()); break;
    case 0x9D: flags_set(pop16()); break;
    case 0x9E: R.cf = AH & 1; R.pf = AH >> 2 & 1; R.af = AH >> 4 & 1; R.zf = AH >> 6 & 1; R.sf = AH >> 7; break;   /* SAHF */
    case 0x9F: AH = (uint8_t)flags_get(); break;
    case 0xA0: v = fetch16(); AL = rd8(data_seg(R.ds), v); break;
    case 0xA1: v = fetch16(); AX = rd16(data_seg(R.ds), v); break;
    case 0xA2: v = fetch16(); wr8(data_seg(R.ds), v, AL); break;
    case 0xA3: v = fetch16(); wr16(data_seg(R.ds), v, AX); break;
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: string_op(op); break;
    case 0xA8: logic(AL & fetch8(), 0); break;
    case 0xA9: logic(AX & fetch16(), 1); break;
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: REG8(op) = fetch8(); break;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: REG16(op) = fetch16(); break;

    case 0xC0: case 0xC1: modrm(); u = fetch8(); put(w, shift(s_reg, get(w), (uint8_t)u, w)); break;
    case 0xD0: case 0xD1: modrm(); put(w, shift(s_reg, get(w), 1, w)); break;
    case 0xD2: case 0xD3: modrm(); put(w, shift(s_reg, get(w), R.c.b.l, w)); break;
    case 0xC2: u = fetch16(); v = pop16(); R.sp += u; jump_dyn(R.cs, v); break;
    case 0xC3: v = pop16(); jump_dyn(R.cs, v); break;
    case 0xC4: load_far(&R.es); break;
    case 0xC5: load_far(&R.ds); break;
    case 0xC6: modrm(); if (s_reg) bad_opcode("invalid opcode"); put8(fetch8()); break;
    case 0xC7: modrm(); if (s_reg) bad_opcode("invalid opcode"); put16(fetch16()); break;
    case 0xC8: enter(); break;
    case 0xC9: R.sp = R.bp; R.bp = pop16(); break;
    case 0xCA: u = fetch16(); v = pop16(); R.cs = pop16(); R.sp += u; jump_dyn(R.cs, v); break;
    case 0xCB: v = pop16(); R.cs = pop16(); jump_dyn(R.cs, v); break;
    case 0xCC: interrupt(3, R.ip); break;
    case 0xCD: v = fetch8(); interrupt((uint8_t)v, R.ip); break;
    case 0xCE: if (R.of) interrupt(4, R.ip); break;
    case 0xCF: v = pop16(); R.cs = pop16(); u = pop16(); jump_dyn(R.cs, v); flags_set(u); break;

    case 0xD4: u = fetch8(); if (!u) { divide_error(); break; } AH = (uint8_t)(AL / u); AL = (uint8_t)(AL % u); logic(AL, 0); break;   /* AAM */
    case 0xD5: u = fetch8(); AX = (uint8_t)(AL + AH * u); logic(AL, 0); break;                                                        /* AAD */
    case 0xD6: AL = R.cf ? 0xFF : 0; break;                                                                     /* SALC, undocumented */
    case 0xD7: AL = rd8(data_seg(R.ds), (uint16_t)(R.b.x + AL)); break;                                         /* XLAT */
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: modrm(); break;     /* no coprocessor: no effect */

    case 0xE0: R.c.x--; jump_short(R.c.x && !R.zf); break;
    case 0xE1: R.c.x--; jump_short(R.c.x && R.zf); break;
    case 0xE2: R.c.x--; jump_short(R.c.x != 0); break;
    case 0xE3: jump_short(R.c.x == 0); break;
    case 0xE4: AL = io_in8(fetch8()); break;
    case 0xE5: AX = io_in16(fetch8()); break;
    case 0xE6: io_out8(fetch8(), AL); break;
    case 0xE7: io_out16(fetch8(), AX); break;
    case 0xE8: v = fetch16(); mark_return(R.ip); push16(R.ip); jump(R.cs, (uint16_t)(R.ip + v)); break;
    case 0xE9: v = fetch16(); jump(R.cs, (uint16_t)(R.ip + v)); break;
    case 0xEA: v = fetch16(); u = fetch16(); jump(u, v); break;
    case 0xEB: jump_short(true); break;
    case 0xEC: AL = io_in8(DX); break;
    case 0xED: AX = io_in16(DX); break;
    case 0xEE: io_out8(DX, AL); break;
    case 0xEF: io_out16(DX, AX); break;

    case 0xF4:                          /* HLT: jump from event to event until an interrupt is taken */
        for (u = R.cs, v = R.ip; !g_quit && R.cs == u && R.ip == v;) { cpu_idle(); cpu_poll(); }
        s_quit = true;
        break;
    case 0xF5: R.cf ^= 1; break;
    case 0xF6: case 0xF7: group_f6(w); break;
    case 0xF8: R.cf = 0; break;
    case 0xF9: R.cf = 1; break;
    case 0xFA: R.iF = 0; break;
    case 0xFB: if (!R.iF) { R.iF = 1; s_shadow = true; cpu_irq_hint(); } break;
    case 0xFC: R.df = 0; break;
    case 0xFD: R.df = 1; break;
    case 0xFE: case 0xFF: group_ff(w); break;
    default: bad_opcode("invalid opcode");
    }
}

/* ---- leaders, hooks, fallback log ---- */
static void tables_build(void) {
    s_leader = calloc(0x100000, sizeof *s_leader);
    s_hook = calloc(gen_leader_count + 1, sizeof *s_hook);
    s_known = calloc(0x100000, 1);
    if (!s_leader || !s_hook || !s_known) fatal("out of memory");
    for (unsigned i = gen_leader_count; i-- > 0;) {
        s_leader[LIN(gen_leaders[i].cs, gen_leaders[i].ip)] = i + 1;
        s_hook[i] = hook_find(gen_leaders[i].cs, gen_leaders[i].ip);
    }
}
static inline int leader_find(uint32_t lin) {   /* index of the leader at R.cs:R.ip, or -1 */
    for (unsigned i = s_leader[lin]; i && i <= gen_leader_count; i++) {
        const GenLeader *l = &gen_leaders[i - 1];
        if (l->cs == R.cs && l->ip == R.ip) return (int)i - 1;
        if (LIN(l->cs, l->ip) != lin) break;
    }
    return -1;
}
/* Untranslated game code: tell the recompiler where control entered it. */
static void log_fallback(uint32_t lin) {
    s_entered = false;
    if (g_engine != ENGINE_GEN || R.cs == ROM_SEG || !gen_leader_count || s_known[lin]) return;
    s_known[lin] = 1;
    if (R.cs >= IMAGE_SEG) log_msg("interp fallback at %04x:%04x", R.cs - IMAGE_SEG, R.ip);
    else log_msg("interp fallback at %04x:%04x (absolute, below the program image)", R.cs, R.ip);
}

void interp_run(void) {
    if (!s_leader) tables_build();
    s_credit = 0;
    s_shadow = s_quit = false;
    s_entered = true;
    bool alone = false;                 /* the previous instruction was charged alone; blocks behave as in the translated code */
    while (!s_quit) {
        uint32_t lin = LIN(R.cs, R.ip);
        int i = s_leader[lin] ? leader_find(lin) : -1;
        if (i >= 0) {
            if (g_engine == ENGINE_GEN) return;
            if (g_countdown <= 0) { cpu_poll(); return; }
            g_countdown -= gen_leaders[i].ninsn;
            s_credit = gen_leaders[i].ninsn;
            alone = false;
            if (s_hook[i] && hooks_fit() && s_hook[i]() == HOOK_JUMP) { s_credit = 0; s_quit = g_quit; continue; }
        } else {
            if (s_entered) log_fallback(lin);
            if (!s_credit) {
                if (g_countdown <= 0 && !(s_shadow && alone)) { s_known[lin] = 1; cpu_poll(); return; }
                g_countdown--;
                s_credit = 1;
                alone = true;
            }
        }
        s_entered = false;
        s_credit--;
        step();
    }
}
