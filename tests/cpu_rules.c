/* Interpreter rules that cannot be compared with the host processor: segment registers, control transfer, interrupts, ports, HLT,
 * the C trap, 64 KB wrapping, the leader rule and hooks. Expected values are written down here from the manuals.
 * Usage: cpu_rules [speed] */
#include "support.h"
#include <time.h>

static int g_bad, g_checks;
#define CHECK(c) do { g_checks++; if (!(c)) { g_bad++; printf("cpu_rules.c:%d: %s\n", __LINE__, #c); cpu_dump(); } } while (0)

/* ---- "translated" area at 9000: block 0 = inc ax, inc ax, jmp 4; block 4 = inc bx, jmp 0; 10 = hooked; 20 = div in the middle ---- */
static int g_hook_calls, g_hook_result, g_chunk_calls;
static uint64_t g_hook_time;
static int test_hook(void) {
    g_hook_calls++;
    g_hook_time = cpu_now();
    if (g_hook_result == HOOK_JUMP) R.ip = 0x100;
    return g_hook_result;
}
static void test_chunk(void) { g_chunk_calls++; g_quit = true; }
static const GenLeader LEADERS[] = { { 0x9000, 0, 3, 0 }, { 0x9000, 4, 2, 0 }, { 0x9000, 0x10, 2, 0 }, { 0x9000, 0x20, 4, 0 }, { 0x9000, 0x30, 1, 0 } };
static const GenChunk CHUNKS[] = { test_chunk };
static const HookEntry HOOKS[] = { { 0x9000, 0x10, test_hook, "test", { 0x41, 0x42, 0x90, 0x90 } } };
static const GenProgram PROGRAM = { "test", "", LEADERS, 5, CHUNKS, HOOKS, 1 };

static void code(uint16_t cs, uint16_t ip, const char *hex) {
    for (; *hex; hex += 2) {
        unsigned v;
        while (*hex == ' ') hex++;
        sscanf(hex, "%2x", &v);
        wr8(cs, ip++, (uint8_t)v);
    }
}
static void clock_set(uint64_t now, int32_t left) { g_deadline = now + left; g_countdown = left; }
/* Load the code at cs:ip and execute n instructions from there. */
static void run(int n, const char *hex) {
    uint16_t cs = R.cs, ip = R.ip;
    code(cs, ip, hex);
    clock_set(1000, n);
    interp_run();
}
static void reset(void) {
    memset(&R, 0, sizeof R);
    R.cs = 0x1000; R.ip = 0x0100; R.ss = 0x2000; R.sp = 0x1000; R.ds = 0x3000; R.es = 0x4000;
    R.a.x = 0x1122; R.c.x = 0x3344; R.d.x = 0x5566; R.b.x = 0x7788; R.bp = 0x0800; R.si = 0x0040; R.di = 0x0060;
    g_engine = ENGINE_INTERP;
    g_quit = false;
}
static bool is_fatal(const char *hex) {
    reset();
    g_fatal_armed = true;
    bool hit = setjmp(g_fatal_jmp) != 0;
    if (!hit) run(1, hex);
    g_fatal_armed = false;
    return hit;
}

static void segments(void) {
    reset(); run(4, "06 0E 16 1E");                         /* push es cs ss ds */
    CHECK(R.sp == 0x0FF8 && rd16(R.ss, 0xFFE) == 0x4000 && rd16(R.ss, 0xFFC) == 0x1000 && rd16(R.ss, 0xFFA) == 0x2000 && rd16(R.ss, 0xFF8) == 0x3000);
    reset(); push16(0xABCD); push16(0x1357); run(2, "07 1F"); CHECK(R.es == 0x1357 && R.ds == 0xABCD && R.sp == 0x1000);
    reset(); push16(0x2222); run(1, "17 90"); CHECK(R.ss == 0x2222 && R.sp == 0x1000);
    reset(); run(1, "8C D8"); CHECK(R.a.x == 0x3000);
    reset(); run(1, "8C 0E 10 00"); CHECK(rd16(0x3000, 0x10) == 0x1000);
    reset(); run(1, "8E C3"); CHECK(R.es == 0x7788);
    reset(); wr16(0x3000, 0x10, 0x4321); run(1, "8E 1E 10 00"); CHECK(R.ds == 0x4321);
    reset(); wr16(0x3000, 0x40, 0x1111); wr16(0x3000, 0x42, 0x2222); run(1, "C4 1C"); CHECK(R.b.x == 0x1111 && R.es == 0x2222);
    reset(); wr16(0x3000, 0x40, 0x1111); wr16(0x3000, 0x42, 0x2222); run(1, "C5 34"); CHECK(R.si == 0x1111 && R.ds == 0x2222);
    reset(); R.si = 0xFFFD; wr16(0x3000, 0xFFFD, 0x1111); wr16(0x3000, 0xFFFF, 0x2222); run(1, "C4 1C"); CHECK(R.b.x == 0x1111 && R.es == 0x2222 && rd8(0x3000, 0) == 0x22);
    /* BP based operands use SS, an override wins; [disp16] uses DS */
    reset(); wr8(0x2000, 0x810, 0xA1); wr8(0x3000, 0x810, 0xA2); wr8(0x4000, 0x810, 0xA3);
    run(4, "8A 46 10 8A 66 10 3E 8A 4E 10 26 8A 6E 10"); CHECK(R.a.x == 0xA1A1 && R.c.b.l == 0xA2 && R.c.b.h == 0xA3);
    reset(); wr8(0x2000, 0x840, 0xB1); wr8(0x2000, 0x860, 0xB2); wr8(0x3000, 0x800, 0xB3); run(3, "8A 02 8A 23 8A 0E 00 08"); CHECK(R.a.x == 0xB2B1 && R.c.b.l == 0xB3);
    reset(); wr8(0x1000, 0x40, 0xC1); run(1, "2E 8A 04"); CHECK(R.a.b.l == 0xC1);
    reset(); wr8(0x3000, 0x40, 0xC2); run(1, "26 3E 8A 04"); CHECK(R.a.b.l == 0xC2);        /* the last override counts */
    /* offsets and words wrap at 64 KB; addresses wrap at 1 MB */
    reset(); R.b.x = 0xFFF0; R.si = 0x20; wr8(0x3000, 0x10, 0x77); run(1, "8A 00"); CHECK(R.a.b.l == 0x77);
    reset(); wr8(0x3000, 0xFFFF, 0x34); wr8(0x3000, 0, 0x12); run(1, "A1 FF FF"); CHECK(R.a.x == 0x1234);
    reset(); run(1, "A3 FF FF"); CHECK(rd8(0x3000, 0xFFFF) == 0x22 && rd8(0x3000, 0) == 0x11);
    reset(); R.ds = 0xFFFF; M[0x00010] = 0x5A; run(1, "A0 20 00"); CHECK(R.a.b.l == 0x5A);
    reset(); R.sp = 1; run(1, "50"); CHECK(R.sp == 0xFFFF && rd8(0x2000, 0xFFFF) == 0x22 && rd8(0x2000, 0) == 0x11);
    reset(); R.sp = 0xFFFF; run(1, "5B"); CHECK(R.b.x == 0x1122 && R.sp == 1);
    reset(); R.ip = 0xFFFE; run(1, "B8 CD AB"); CHECK(R.a.x == 0xABCD && R.ip == 1);        /* the code wraps too */
    reset(); run(2, "54 5B"); CHECK(R.b.x == 0x1000);                                       /* PUSH SP pushes the old value */
    reset(); run(2, "68 34 12 5C"); CHECK(R.sp == 0x1234);
    reset(); run(1, "6A 80"); CHECK(rd16(R.ss, R.sp) == 0xFF80);
}

static void transfers(void) {
    reset(); run(1, "E8 10 00"); CHECK(R.ip == 0x113 && rd16(R.ss, 0xFFE) == 0x103 && R.sp == 0xFFE);
    reset(); R.ip = 0xFFF0; run(1, "E8 20 00"); CHECK(R.ip == 0x13 && rd16(R.ss, 0xFFE) == 0xFFF3);
    reset(); run(1, "E9 FD FF"); CHECK(R.ip == 0x100);
    reset(); run(1, "EB 80"); CHECK(R.ip == 0x82);
    reset(); run(1, "EA 34 12 78 56"); CHECK(R.cs == 0x5678 && R.ip == 0x1234 && R.sp == 0x1000);
    reset(); run(1, "9A 34 12 78 56"); CHECK(R.cs == 0x5678 && R.ip == 0x1234 && rd16(R.ss, 0xFFE) == 0x1000 && rd16(R.ss, 0xFFC) == 0x105);
    reset(); run(1, "FF D3"); CHECK(R.ip == 0x7788 && rd16(R.ss, R.sp) == 0x102);
    reset(); run(1, "FF D4"); CHECK(R.ip == 0x1000 && rd16(R.ss, R.sp) == 0x102);           /* CALL SP: the target is read first */
    reset(); wr16(0x3000, 0x40, 0x2468); run(1, "FF 14"); CHECK(R.ip == 0x2468 && R.sp == 0xFFE);
    reset(); wr16(0x3000, 0x40, 0x2468); wr16(0x3000, 0x42, 0x1357); run(1, "FF 1C"); CHECK(R.ip == 0x2468 && R.cs == 0x1357 && rd16(R.ss, 0xFFE) == 0x1000 && rd16(R.ss, 0xFFC) == 0x102);
    reset(); run(1, "FF E1"); CHECK(R.ip == 0x3344 && R.sp == 0x1000);
    reset(); wr16(0x3000, 0x40, 0x2468); run(1, "FF 24"); CHECK(R.ip == 0x2468 && R.cs == 0x1000);
    reset(); wr16(0x3000, 0x40, 0x2468); wr16(0x3000, 0x42, 0x1357); run(1, "FF 2C"); CHECK(R.ip == 0x2468 && R.cs == 0x1357 && R.sp == 0x1000);
    reset(); push16(0x4444); run(1, "C3"); CHECK(R.ip == 0x4444 && R.cs == 0x1000 && R.sp == 0x1000);
    reset(); push16(0x4444); run(1, "C2 06 00"); CHECK(R.ip == 0x4444 && R.sp == 0x1006);
    reset(); push16(0x5555); push16(0x4444); run(1, "CB"); CHECK(R.ip == 0x4444 && R.cs == 0x5555 && R.sp == 0x1000);
    reset(); push16(0x5555); push16(0x4444); run(1, "CA 08 00"); CHECK(R.ip == 0x4444 && R.cs == 0x5555 && R.sp == 0x1008);
}

static void interrupts(void) {
    wr16(0, 0x21 * 4, 0x0011); wr16(0, 0x21 * 4 + 2, 0xF021);
    wr16(0, 3 * 4, 0x0003); wr16(0, 3 * 4 + 2, 0xF003); wr16(0, 4 * 4, 0x0004); wr16(0, 4 * 4 + 2, 0xF004); wr16(0, 5 * 4, 0x0005); wr16(0, 5 * 4 + 2, 0xF005);
    wr16(0, 0, 0x0000); wr16(0, 2, 0xF000);
    reset(); R.iF = R.cf = R.df = 1; run(1, "CD 21");
    CHECK(R.cs == 0xF021 && R.ip == 0x11 && rd16(R.ss, 0xFFE) == 0x0603 && rd16(R.ss, 0xFFC) == 0x1000 && rd16(R.ss, 0xFFA) == 0x102 && !R.iF && !R.tf && R.df && R.cf);
    reset(); run(1, "CC"); CHECK(R.cs == 0xF003 && rd16(R.ss, 0xFFA) == 0x101);
    reset(); run(1, "CE"); CHECK(R.cs == 0x1000 && R.ip == 0x101 && R.sp == 0x1000);
    reset(); R.of = 1; run(1, "CE"); CHECK(R.cs == 0xF004 && rd16(R.ss, 0xFFA) == 0x101);
    reset(); push16(0xFFFF); push16(0x5555); push16(0x4444); run(1, "CF"); CHECK(R.cs == 0x5555 && R.ip == 0x4444 && R.sp == 0x1000 && flags_get() == 0x0FD7);
    reset(); push16(0); push16(0x5555); push16(0x4444); R.iF = R.zf = 1; run(1, "CF"); CHECK(flags_get() == 0x0002);
    reset(); push16(0xFFFF); run(1, "9D 9C"); clock_set(1001, 1); interp_run(); CHECK(rd16(R.ss, R.sp) == 0x0FD7);            /* bits 12-15 read 0 as on a 286 in real mode */
    /* BOUND: signed, faults with the address of the instruction */
    reset(); R.b.x = 0xFFFE; wr16(0x3000, 0x40, 0xFFFE); wr16(0x3000, 0x42, 5); run(1, "62 1C"); CHECK(R.cs == 0x1000 && R.ip == 0x102);
    reset(); R.b.x = 6; run(1, "62 1C"); CHECK(R.cs == 0xF005 && rd16(R.ss, 0xFFA) == 0x100);
    reset(); R.b.x = 0xFFFD; run(1, "62 1C"); CHECK(R.cs == 0xF005);
    /* divide error: address of the instruction including its prefix */
    reset(); wr8(0x4000, 0x40, 0); run(1, "26 F6 34"); CHECK(R.cs == 0xF000 && rd16(R.ss, 0xFFA) == 0x100 && R.a.x == 0x1122);
}

static void ports(void) {
    reset(); run(1, "E4 60"); CHECK(g_io_last[0] == (0x01006000u | R.a.b.l) && R.a.b.h == 0x11);
    reset(); run(1, "E5 60"); CHECK(g_io_last[1] == (0x01006000u | R.a.b.l) && g_io_last[0] == (0x01006100u | R.a.b.h));
    reset(); R.d.x = 0x3DA; run(1, "EC"); CHECK(g_io_last[0] == (0x0103DA00u | R.a.b.l));
    reset(); R.d.x = 0x3DA; run(1, "ED"); CHECK(g_io_last[1] == (0x0103DA00u | R.a.b.l) && g_io_last[0] == (0x0103DB00u | R.a.b.h));
    reset(); run(1, "E6 43"); CHECK(g_io_last[0] == 0x02004322u);
    reset(); run(1, "E7 43"); CHECK(g_io_last[1] == 0x02004322u && g_io_last[0] == 0x02004411u);
    reset(); R.d.x = 0x3C4; run(1, "EE"); CHECK(g_io_last[0] == 0x0203C422u);
    reset(); R.d.x = 0x3C4; run(1, "EF"); CHECK(g_io_last[1] == 0x0203C422u && g_io_last[0] == 0x0203C511u);
    reset(); R.d.x = 0x3C9; R.c.x = 3; wr16(0x3000, 0x40, 0x0201); wr8(0x3000, 0x42, 3); run(1, "F3 6E"); CHECK(R.si == 0x43 && !R.c.x && g_io_last[0] == 0x0203C903u && g_io_last[1] == 0x0203C902u);
    reset(); R.d.x = 0x3C9; R.df = 1; run(1, "6F"); CHECK(R.si == 0x3E);
    reset(); R.d.x = 0x3C9; R.c.x = 2; run(1, "F3 6C"); CHECK(R.di == 0x62 && rd8(0x4000, 0x61) == (uint8_t)g_io_last[0] && rd8(0x4000, 0x60) == (uint8_t)g_io_last[1]);
    reset(); R.d.x = 0x3C9; run(1, "6D"); CHECK(R.di == 0x62 && rd8(0x4000, 0x61) == (uint8_t)g_io_last[0]);
}

static void strings(void) {
    /* wrap inside the segment */
    reset(); R.si = 0xFFFE; R.di = 0xFFFF; R.c.x = 4; wr16(0x3000, 0xFFFE, 0x0201); wr16(0x3000, 0, 0x0403); run(1, "F3 A4");
    CHECK(R.si == 2 && R.di == 3 && rd8(0x4000, 0xFFFF) == 1 && rd8(0x4000, 0) == 2 && rd8(0x4000, 2) == 4 && !R.c.x && R.ip == 0x102);
    reset(); R.di = 0xFFFF; run(1, "AB"); CHECK(rd8(0x4000, 0xFFFF) == 0x22 && rd8(0x4000, 0) == 0x11 && R.di == 1);
    reset(); R.si = 0; R.df = 1; run(1, "AD"); CHECK(R.si == 0xFFFE);
    /* CX = 0 does nothing, flags stay */
    reset(); R.c.x = 0; R.zf = R.cf = 1; run(1, "F3 A6"); CHECK(R.si == 0x40 && R.di == 0x60 && R.zf && R.cf && !R.c.x);
    /* the destination cannot be overridden; the prefix order does not matter */
    reset(); wr8(0x1000, 0x40, 0x99); wr8(0x3000, 0x60, 0); R.c.x = 1; run(1, "F3 2E A4"); CHECK(rd8(0x4000, 0x60) == 0x99);
    reset(); wr8(0x1000, 0x40, 0x9A); R.c.x = 1; run(1, "2E F3 A4"); CHECK(rd8(0x4000, 0x60) == 0x9A);
    /* a long REP is one instruction on the clock; REP in front of anything else is ignored */
    reset(); R.c.x = 0x7000; run(2, "F3 AB 41"); CHECK(R.c.x == 1 && R.ip == 0x103 && cpu_now() == 1002);
    reset(); run(1, "F3 40"); CHECK(R.a.x == 0x1123 && R.c.x == 0x3344);
}

static void system_ops(void) {
    reset(); run(4, "9B D9 06 34 12 DB E3 F0 40"); CHECK(R.ip == 0x109 && R.a.x == 0x1123);     /* no coprocessor: ESC does nothing */
    reset(); run(1, "0F 01 E0"); CHECK(!(R.a.x & 1));
    reset(); wr16(0x3000, 0x40, 0x03FF); wr16(0x3000, 0x42, 0x1234); wr16(0x3000, 0x44, 0x0056); run(2, "0F 01 1C 0F 01 0D"); CHECK(rd16(0x3000, 0x60) == 0x03FF && rd16(0x3000, 0x62) == 0x1234 && rd16(0x3000, 0x64) == 0xFF56);
    reset(); R.iF = 1; run(1, "FA"); CHECK(!R.iF);
    static const char *bad[] = { "0F 05", "0F 00 C0", "0F 01 F8", "0F 20 C0", "63 C0", "64 90", "65 90", "66 90", "67 90", "F1", "8D C0", "C4 C0", "C5 C0", "62 C0",
                                 "8E C8", "8E E0", "8C E0", "8F C8", "C6 C8", "C7 C8", "FE D0", "FE F8", "FF D8", "FF E8", "FF F8" };
    for (int i = 0; i < (int)(sizeof bad / sizeof *bad); i++) { bool hit = is_fatal(bad[i]); if (!hit) printf("not rejected: %s\n", bad[i]); CHECK(hit && R.ip == 0x100); }
}

/* ---- clock, events, HLT, trap ---- */
static int g_event_runs, g_raise_at_run;
static void on_event(uint64_t when) {
    if (++g_event_runs == g_raise_at_run) g_pic_vector = 0x21;
    event_at(EV_PIT0, when + 100);
}
static int g_trap_calls;
static uint8_t g_trap_number;
static int on_trap(uint8_t n) { g_trap_number = n; return ++g_trap_calls < 3 ? HLE_WAIT : HLE_DONE; }

static void clock_rules(void) {
    event_bind(EV_PIT0, on_event);
    /* HLT sleeps through events without an interrupt and resumes with the address behind it on the stack */
    reset(); code(R.cs, R.ip, "F4 40"); R.iF = 1; clock_set(5000, 50); event_at(EV_PIT0, 5020); g_event_runs = 0; g_raise_at_run = 3;
    interp_run();
    CHECK(R.cs == 0xF021 && g_event_runs == 3 && cpu_now() == 5220 && rd16(R.ss, R.sp) == 0x101);
    /* with IF = 0 a pending interrupt waits; STI delays it by one instruction */
    reset(); code(R.cs, R.ip, "40 40 FB 40 40 40"); g_pic_vector = 0x21; clock_set(6000, 1); event_at(EV_PIT0, 9000);
    interp_run(); CHECK(R.ip == 0x101 && cpu_now() == 6001);
    interp_run(); CHECK(R.cs == 0xF021 && R.a.x == 0x1125 && rd16(R.ss, R.sp) == 0x104 && cpu_now() == 6004);
    /* MOV SS / POP SS keep the next instruction together with them */
    reset(); code(R.cs, R.ip, "8E D3 BC 00 02 90"); g_pic_vector = 0x21; R.iF = 1; clock_set(6000, 1);
    interp_run(); CHECK(R.cs == 0xF021 && R.ss == 0x7788 && R.sp == 0x1FA && rd16(R.ss, R.sp) == 0x105);
    /* POPF and IRET that set IF ask for a poll at the next instruction */
    reset(); push16(0x0200); code(R.cs, R.ip, "9D 40 40"); g_pic_vector = 0x21; clock_set(6000, 100);
    interp_run(); CHECK(R.cs == 0xF021 && R.a.x == 0x1122 && rd16(R.ss, R.sp) == 0x101 && cpu_now() == 6001);
    /* the trap: waits are repeated after the next event, interrupts are delivered in between */
    g_hle = on_trap; g_trap_calls = 0;
    reset(); R.cs = 0xF000; code(R.cs, R.ip, "0F FF 7B 40"); clock_set(7000, 50); event_cancel(EV_PIT0); event_at(EV_PIT0, 7050); g_event_runs = 0; g_raise_at_run = 0;
    interp_run(); CHECK(R.ip == 0x100 && g_trap_calls == 1 && g_trap_number == 0x7B && cpu_now() == 7050 && g_event_runs == 1);
    interp_run(); CHECK(R.ip == 0x100 && g_trap_calls == 2 && cpu_now() == 7150);
    interp_run(); CHECK(g_trap_calls == 3 && R.cs == 0xF000 && cpu_now() == 7250);
    g_hle = NULL;
    event_cancel(EV_PIT0);
}

static void leader_rules(void) {
    code(0x9000, 0, "40 40 EB 00 43 EB F9"); code(0x9000, 0x10, "41 42 90 90"); code(0x9000, 0x100, "46 47 90 90");
    reset(); R.cs = 0x9000; R.ip = 0; clock_set(100, 5); interp_run();
    CHECK(R.ip == 0 && R.a.x == 0x1124 && R.b.x == 0x7789 && cpu_now() == 105);
    reset(); R.cs = 0x9000; R.ip = 0; clock_set(100, 1); interp_run();                      /* a whole block is paid at once */
    CHECK(R.ip == 4 && R.a.x == 0x1124 && R.b.x == 0x7788 && cpu_now() == 103);
    reset(); R.cs = 0x9000; R.ip = 1; clock_set(100, 3); interp_run();                      /* entered in the middle: one by one, then the leader */
    CHECK(R.ip == 0 && R.a.x == 0x1123 && R.b.x == 0x7789 && cpu_now() == 104);
    reset(); R.cs = 0x8FFF; R.ip = 0x10; clock_set(100, 2); interp_run();                   /* same bytes through another segment: no leader */
    CHECK(R.ip == 0x12 && R.a.x == 0x1124 && cpu_now() == 102);
    /* divide error inside a paid block, IRET into its middle */
    code(0x9000, 0x20, "40 F7 F1 43 EB DA"); wr16(0, 0, 0x200); wr16(0, 2, 0xF000); code(0xF000, 0x200, "B9 01 00 CF");
    reset(); R.cs = 0x9000; R.ip = 0x20; R.c.x = R.d.x = 0; clock_set(100, 9); interp_run();
    CHECK(R.cs == 0x9000 && R.ip == 0 && R.c.x == 1 && R.b.x == 0x7789 && R.a.x == 0x1123 && cpu_now() == 109);
    /* STI at the end of a block: the translated code knows no shadow, so there is none here either */
    code(0x9000, 0x30, "FB 40 40");
    reset(); R.cs = 0x9000; R.ip = 0x30; g_pic_vector = 0x21; clock_set(100, 50); interp_run();
    CHECK(R.cs == 0xF021 && R.a.x == 0x1122 && rd16(R.ss, R.sp) == 0x31);
    /* hooks run after the charge, before the instruction */
    reset(); R.cs = 0x9000; R.ip = 0x10; g_hook_result = HOOK_CONTINUE; clock_set(100, 2); interp_run();
    CHECK(g_hook_calls == 1 && g_hook_time == 102 && R.c.x == 0x3345 && R.d.x == 0x5567 && R.ip == 0x12);
    reset(); R.cs = 0x9000; R.ip = 0x10; g_hook_result = HOOK_JUMP; clock_set(100, 4); interp_run();
    CHECK(g_hook_calls == 2 && R.c.x == 0x3344 && R.si == 0x41 && R.di == 0x61 && R.ip == 0x102 && cpu_now() == 104);
    reset(); R.cs = 0x9000; R.ip = 0x10; clock_set(100, 0); interp_run();                   /* poll before the hook */
    CHECK(g_hook_calls == 2 && R.ip == 0x10);
    /* default engine: stop at leaders without polling, log each unknown start address once */
    reset(); g_engine = ENGINE_GEN; R.cs = 0x9000; R.ip = 1; g_log_count = 0; clock_set(100, 2); interp_run();
    CHECK(R.ip == 4 && R.a.x == 0x1123 && cpu_now() == 102 && g_log_count == 1 && !strcmp(g_log_last, "interp fallback at 87f0:0001"));
    R.ip = 1; clock_set(100, 2); interp_run(); CHECK(R.ip == 4 && g_log_count == 1);
    code(0x9000, 0x300, "40 E8 0C 00 40 40 E9 F3 FC"); code(0x9000, 0x310, "43 C3");        /* a call inside unknown code: only its start is news */
    R.ip = 0x300; clock_set(100, 3); interp_run(); CHECK(R.ip == 0x311 && g_log_count == 2 && !strcmp(g_log_last, "interp fallback at 87f0:0300"));
    clock_set(100, 50); interp_run(); CHECK(R.ip == 0 && g_log_count == 2);
    reset(); g_engine = ENGINE_GEN; R.cs = ROM_SEG; R.ip = 0x500; run(1, "40"); CHECK(g_log_count == 2);
    reset(); g_engine = ENGINE_GEN; R.cs = 0x9000; R.ip = 1; clock_set(100, 50); g_chunk_calls = 0; cpu_run(); CHECK(g_chunk_calls == 1 && R.ip == 4);
    g_engine = ENGINE_INTERP;
}

static void speed(void) {
    static const struct { const char *name, *hex; int per_round; uint16_t cs; } t[] = {
        { "memory and arithmetic", "8B 04 03 C3 89 05 83 C6 02 81 E6 FF 0F 3B C2 75 02 33 C0 47 49 EB E9", 12, 0x1000 },
        { "calls and stack", "50 53 E8 07 00 5B 58 8B D8 40 EB F4 55 8B EC 8B 46 04 5D C3", 13, 0x1000 },
        { "shifts and bytes", "D1 E0 D0 EB 8A E3 F6 C4 01 74 01 43 22 C3 EB F0", 8, 0x1000 },
        { "translated blocks", "40 40 EB 00 43 EB F9", 5, 0x9000 },
    };
    for (int i = 0; i < 4; i++) {
        reset(); R.cs = t[i].cs; R.ip = 0; code(R.cs, 0, t[i].hex);
        clock_set(0, 200000000);
        clock_t a = clock();
        interp_run();
        double s = (double)(clock() - a) / CLOCKS_PER_SEC;
        printf("speed: %-22s %6.0f MIPS\n", t[i].name, 200 / (s > 0 ? s : 1e-3));
    }
}

int main(int argc, char **argv) {
    g_program = &PROGRAM;
    (void)argv;
    segments(); transfers(); interrupts(); ports(); strings(); system_ops(); clock_rules(); leader_rules();
    printf("rules: %d checks, %d failed\n", g_checks, g_bad);
    if (argc > 1) speed();
    return g_bad != 0;
}
