/* ROM at F000: interrupt stubs in real x86 code, the vector table, and the trap dispatcher.
 *
 *   F000:0000 + 4n   0F FF FE / IRET            interrupts that nobody serves (logged once)
 *   F000:0400 ...    the stubs below
 *   F000:E6F5        system configuration table (INT 15h AH=C0h)
 *   F000:FFF0        reset vector, BIOS date, model byte */
#include "bios.h"

static HleFn g_trap[256];
static uint16_t g_pos;                          /* next free offset */
static uint16_t g_first[256];                   /* original vector offsets */

void hle_register(uint8_t trap, HleFn fn) { g_trap[trap] = fn; }
int hle_trap(uint8_t trap) {
    if (g_trap[trap]) return g_trap[trap]();
    log_msg("rom: trap %02x has no handler (%04x:%04x)", trap, R.cs, R.ip);
    return HLE_DONE;
}

/* The trap runs with the INT frame on top of the stack: SP+0 IP, +2 CS, +4 FLAGS. */
static void frame_flag(uint16_t mask, bool v) {
    uint16_t at = (uint16_t)(R.sp + 4), f = rd16(R.ss, at);
    wr16(R.ss, at, (uint16_t)(v ? f | mask : f & ~mask));
}
void ret_cf(bool v) { frame_flag(0x0001, v); }
void ret_zf(bool v) { frame_flag(0x0040, v); }

static int unhandled(void) {                    /* the stub address tells which interrupt it was */
    static uint32_t logged[8];
    unsigned n = R.ip >> 2 & 0xFF;
    if (!(logged[n >> 5] >> (n & 31) & 1)) {
        logged[n >> 5] |= 1u << (n & 31);
        log_msg("unhandled int %02xh AX=%04x BX=%04x CX=%04x DX=%04x from %04x:%04x", n, R.a.x, R.b.x, R.c.x, R.d.x,
                rd16(R.ss, (uint16_t)(R.sp + 2)), rd16(R.ss, R.sp));
    }
    return HLE_DONE;
}

static uint16_t emit(const void *code, unsigned n) {
    uint16_t at = g_pos;
    memcpy(&M[LIN(ROM_SEG, at)], code, n);
    g_pos = (uint16_t)(g_pos + n);
    return at;
}
static void set_vector(int n, uint16_t off) {
    wr16(0, (uint16_t)(n * 4), off);
    wr16(0, (uint16_t)(n * 4 + 2), ROM_SEG);
    g_first[n] = off;
}
bool rom_owns_vector(uint8_t n) { return rd16(0, (uint16_t)(n * 4 + 2)) == ROM_SEG && rd16(0, (uint16_t)(n * 4)) == g_first[n]; }

void rom_init(void) {
    static const uint8_t iret[] = { 0xCF };
    static const uint8_t int08[] = {
        0xFB, 0x50, 0x52,                       /* sti; push ax; push dx */
        0x0F, 0xFF, 0x08,                       /* count the tick */
        0xCD, 0x1C,                             /* int 1Ch: user timer hook */
        0xFA, 0xB0, 0x20, 0xE6, 0x20,           /* cli; mov al,20h; out 20h,al */
        0x5A, 0x58, 0xCF };                     /* pop dx; pop ax; iret */
    static const uint8_t int09[] = {
        0x50, 0xE4, 0x60,                       /* push ax; in al,60h */
        0x0F, 0xFF, 0x09,                       /* translate AL; returns AL: 1 = Ctrl-Break, 2 = Print Screen */
        0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58,     /* push ax; mov al,20h; out 20h,al; pop ax */
        0x3C, 0x01, 0x75, 0x02, 0xCD, 0x1B,     /* cmp al,1; jne +2; int 1Bh */
        0x3C, 0x02, 0x75, 0x02, 0xCD, 0x05,     /* cmp al,2; jne +2; int 5 */
        0x58, 0xCF };                           /* pop ax; iret */
    static const uint8_t eoi1[] = { 0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF };
    static const uint8_t eoi2[] = { 0x50, 0xB0, 0x20, 0xE6, 0xA0, 0xE6, 0x20, 0x58, 0xCF };
    static const uint8_t int24[] = { 0xB0, 0x03, 0xCF };                                    /* critical error: fail the call */
    static const uint8_t served[] = { 0x00, 0x10, 0x11, 0x12, 0x15, 0x16, 0x1A, 0x20, 0x21, 0x27 };
    static const uint8_t silent[] = { 0x05, 0x1B, 0x1C, 0x23, 0x28, 0x2A, 0x2F, 0x33 };     /* nobody there: plain IRET */
    static const uint8_t config[] = { 8, 0, 0xFC, 0x01, 0x00, 0x70, 0, 0, 0, 0 };           /* AT, second PIC, real-time clock */
    static const uint8_t reset[] = { 0xEA, 0x5B, 0xE0, 0x00, 0xF0, '0', '1', '/', '0', '1', '/', '9', '2', 0, 0xFC, 0 };

    memset(&M[LIN(ROM_SEG, 0)], 0, 0x10000);
    g_pos = 0;
    for (int n = 0; n < 256; n++) {
        const uint8_t stub[] = { 0x0F, 0xFF, TRAP_UNHANDLED, 0xCF };
        set_vector(n, emit(stub, sizeof stub));
    }
    hle_register(TRAP_UNHANDLED, unhandled);

    uint16_t off = emit(iret, sizeof iret);
    for (unsigned i = 0; i < sizeof silent; i++) set_vector(silent[i], off);
    for (unsigned i = 0; i < sizeof served; i++) {
        const uint8_t stub[] = { 0xFB, 0x0F, 0xFF, served[i], 0xCF };                       /* sti; trap; iret */
        set_vector(served[i], emit(stub, sizeof stub));
    }
    set_vector(0x08, emit(int08, sizeof int08));
    set_vector(0x09, emit(int09, sizeof int09));
    set_vector(0x24, emit(int24, sizeof int24));
    off = emit(eoi1, sizeof eoi1);
    for (int n = 0x0A; n < 0x10; n++) set_vector(n, off);
    off = emit(eoi2, sizeof eoi2);
    for (int n = 0x70; n < 0x78; n++) set_vector(n, off);

    memcpy(&M[LIN(ROM_SEG, 0xE6F5)], config, sizeof config);
    memcpy(&M[LIN(ROM_SEG, 0xFFF0)], reset, sizeof reset);
}
