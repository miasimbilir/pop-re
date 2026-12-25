/* BIOS services: INT 8 and 9 (called from the stubs in rom.c), 10h, 11h, 12h, 15h, 16h, 1Ah, and the BIOS data area.
 * PRINCE.EXE uses INT 10h AH=00 0B 10 12 1A, 15h AH=C0, 1Ah AH=00, and 16h behind its own hook. */
#include "bios.h"
#include <SDL3/SDL_time.h>
#include <SDL3/SDL_timer.h>
#include <stdlib.h>

#define AH R.a.b.h
#define AL R.a.b.l
#define BH R.b.b.h
#define BL R.b.b.l

static uint8_t  bda8(uint16_t o)  { return rd8(BDA, o); }
static uint16_t bda16(uint16_t o) { return rd16(BDA, o); }

/* Log a missing function once per (interrupt, AH). */
static int missing(uint8_t n) {
    static uint32_t seen[256][8];
    if (!(seen[n][AH >> 5] >> (AH & 31) & 1)) {
        seen[n][AH >> 5] |= 1u << (AH & 31);
        log_msg("unhandled int %02xh AH=%02x (AX=%04x BX=%04x CX=%04x DX=%04x) from %04x:%04x", n, AH, R.a.x, R.b.x, R.c.x, R.d.x,
                rd16(R.ss, (uint16_t)(R.sp + 2)), rd16(R.ss, R.sp));
    }
    return HLE_DONE;
}

/* ---- clock ---- */
#define TICKS_PER_DAY 0x1800B0u
static int64_t g_clock_base;                    /* local time in ms since 1970 when cpu_now() was g_clock_start */
static uint64_t g_clock_start;

bool bios_fixed_clock(void) {                   /* the time of day seeds the game's random numbers: tests need a fixed one */
    const char *v = getenv("POP_CLOCK");
    return g_automated || (v && !strcmp(v, "fixed"));
}
static void clock_init(void) {
    g_clock_start = cpu_now();
    g_clock_base = 654955200000LL;              /* Wednesday 1990-10-03 12:00:00 */
    SDL_Time now;
    SDL_DateTime dt;
    if (bios_fixed_clock() || !SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &dt, true)) return;
    dt.utc_offset = 0;                          /* local calendar fields taken as UTC (the offset SDL reports can be 1 s off) */
    if (SDL_DateTimeToTime(&dt, &now)) g_clock_base = SDL_NS_TO_MS(now);
}
void bios_clock(PcClock *c) {
    int64_t ms = g_clock_base + (int64_t)((cpu_now() - g_clock_start) * 1000 / ICOUNT_HZ);
    SDL_DateTime dt = { 0 };
    SDL_TimeToDateTime(SDL_MS_TO_NS(ms), &dt, false);
    *c = (PcClock){ dt.year, dt.month, dt.day, dt.day_of_week, dt.hour, dt.minute, dt.second, dt.nanosecond / 10000000 };
}

static int int08_tick(void) {
    uint32_t t = (bda16(0x6C) | (uint32_t)bda16(0x6E) << 16) + 1;
    if (t >= TICKS_PER_DAY) { t = 0; wr8(BDA, 0x70, 1); }
    wr16(BDA, 0x6C, (uint16_t)t);
    wr16(BDA, 0x6E, (uint16_t)(t >> 16));
    return HLE_DONE;
}

static uint8_t bcd(int v) { return (uint8_t)(v / 10 % 10 << 4 | v % 10); }
static int int1a_time(void) {
    PcClock c;
    switch (AH) {
    case 0x00:                                  /* tick counter; AL = midnight passed since the last call */
        R.c.x = bda16(0x6E); R.d.x = bda16(0x6C);
        AL = bda8(0x70); wr8(BDA, 0x70, 0);
        return HLE_DONE;
    case 0x01: wr16(BDA, 0x6E, R.c.x); wr16(BDA, 0x6C, R.d.x); wr8(BDA, 0x70, 0); return HLE_DONE;
    case 0x02: bios_clock(&c); R.c.x = (uint16_t)(bcd(c.hour) << 8 | bcd(c.minute)); R.d.x = (uint16_t)(bcd(c.second) << 8); ret_cf(false); return HLE_DONE;
    case 0x04: bios_clock(&c); R.c.x = (uint16_t)(bcd(c.year / 100) << 8 | bcd(c.year)); R.d.x = (uint16_t)(bcd(c.month) << 8 | bcd(c.day)); ret_cf(false); return HLE_DONE;
    }
    ret_cf(true);
    return missing(0x1A);
}

/* ---- keyboard ---- */
enum { KB_HEAD = 0x1A, KB_TAIL = 0x1C, KB_START = 0x80, KB_END = 0x82, KB_FLAGS = 0x17, KB_FLAGS2 = 0x18, KB_FLAGS3 = 0x96 };
enum { F_RSHIFT = 1, F_LSHIFT = 2, F_CTRL = 4, F_ALT = 8, F_SCROLL = 16, F_NUM = 32, F_CAPS = 64, F_INSERT = 128 };

static uint16_t next_slot(uint16_t p) { p += 2; return p == bda16(KB_END) ? bda16(KB_START) : p; }
static bool put_key(uint16_t key) {
    uint16_t tail = bda16(KB_TAIL), next = next_slot(tail);
    if (next == bda16(KB_HEAD)) return false;                   /* full: the real machine beeps */
    wr16(BDA, tail, key);
    wr16(BDA, KB_TAIL, next);
    return true;
}
static bool raw_key(uint16_t *key, bool remove) {
    uint16_t head = bda16(KB_HEAD);
    if (head == bda16(KB_TAIL)) return false;
    *key = bda16(head);
    if (remove) wr16(BDA, KB_HEAD, next_slot(head));
    return true;
}
/* What the functions of the 84-key keyboard see: grey keys look like the keypad, F11/F12 and other new codes are dropped. */
bool bios_key(uint16_t *key, bool remove) {
    while (raw_key(key, false)) {
        uint8_t scan = (uint8_t)(*key >> 8), ch = (uint8_t)*key;
        bool grey = ch == 0xE0 && scan, hidden = scan == 0xE0 ? false : scan > 0x84 && (ch == 0 || grey);
        if (hidden) { raw_key(key, true); continue; }
        if (remove) raw_key(key, true);
        if (scan == 0xE0) *key = (uint16_t)((ch == '/' ? 0x3500 : 0x1C00) | ch);            /* keypad Enter and '/' */
        else if (grey) *key &= 0xFF00;
        return true;
    }
    return false;
}
void bios_flush_keys(void) { wr16(BDA, KB_HEAD, bda16(KB_TAIL)); }

/* Scancode -> scancode << 8 | character, 0 = nothing. */
static uint16_t translate(uint8_t sc, uint8_t flags, bool e0) {
    static const char plain[] = "\0\x1b" "1234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char upper[] = "\0\x1b" "!@#$%^&*()_+\b\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    static const char pad[] = "789-456+1230.";
    /* codes for Ctrl + 47h..53h */
    static const uint8_t ctrl_pad[] = { 0x77, 0x8D, 0x84, 0x8E, 0x73, 0x8F, 0x74, 0x90, 0x75, 0x91, 0x76, 0x92, 0x93 };
    bool shift = flags & (F_LSHIFT | F_RSHIFT), ctrl = flags & F_CTRL, alt = flags & F_ALT;
    uint16_t hi = (uint16_t)(sc << 8);

    if (sc >= 0x3B && sc <= 0x44) return (uint16_t)((sc + (alt ? 0x2D : ctrl ? 0x23 : shift ? 0x19 : 0)) << 8);             /* F1-F10 */
    if (sc == 0x57 || sc == 0x58) return (uint16_t)((sc - 0x57 + (alt ? 0x8B : ctrl ? 0x89 : shift ? 0x87 : 0x85)) << 8);   /* F11, F12 */
    if (e0 && (sc == 0x1C || sc == 0x35)) {                                                 /* keypad Enter, '/' */
        if (alt) return (uint16_t)((sc == 0x1C ? 0xA6 : 0xA4) << 8);
        return (uint16_t)(sc == 0x1C ? (ctrl ? 0xE00A : 0xE00D) : (ctrl ? 0x9500 : 0xE02F));
    }
    if (sc >= 0x47 && sc <= 0x53) {
        char digit = pad[sc - 0x47];
        bool sign = digit == '-' || digit == '+';
        if (alt) return (uint16_t)(e0 ? (sc + 0x50) << 8 : sign ? hi : 0);
        if (ctrl) return (uint16_t)(ctrl_pad[sc - 0x47] << 8 | (e0 ? 0xE0 : 0));
        if (sign) return (uint16_t)(hi | digit);
        if (!e0 && shift != !!(flags & F_NUM)) return (uint16_t)(hi | digit);
        return (uint16_t)(hi | (e0 ? 0xE0 : 0));
    }
    if (sc == 0x56) return (uint16_t)(alt || ctrl ? 0 : hi | (shift ? '|' : '\\'));
    if (sc >= sizeof plain - 1 || !(plain[sc])) return 0;

    char c = plain[sc];
    bool letter = c >= 'a' && c <= 'z';
    if (alt) {
        if (sc >= 0x02 && sc <= 0x0D) return (uint16_t)((sc + 0x76) << 8);                  /* 1234567890-= */
        return c == ' ' ? hi | ' ' : hi;
    }
    if (ctrl) {
        if (letter) return (uint16_t)(hi | (c & 31));
        switch (c) {
        case '2': return 0x0300;
        case '6': return hi | 0x1E;
        case '-': return hi | 0x1F;
        case '[': return hi | 0x1B;
        case '\\': return hi | 0x1C;
        case ']': return hi | 0x1D;
        case '\r': return hi | 0x0A;
        case '\b': return hi | 0x7F;
        case '\t': return 0x9400;
        case '*': return 0x9600;
        case ' ': case 0x1B: return (uint16_t)(hi | c);
        }
        return 0;
    }
    if (letter && (flags & F_CAPS)) shift = !shift;
    return (uint16_t)(hi | (uint8_t)(shift ? upper[sc] : c));
}

static void set_flag(uint16_t at, uint8_t bit, bool on) { wr8(BDA, at, (uint8_t)(on ? bda8(at) | bit : bda8(at) & ~bit)); }

static int int09_key(void) {                    /* in: AL = byte from port 60h; out: AL = what the stub does next */
    uint8_t code = AL, sc = code & 0x7F, f3 = bda8(KB_FLAGS3);
    bool down = !(code & 0x80), e0 = f3 & 2;
    AL = 0;
    if (code == 0xE0) { wr8(BDA, KB_FLAGS3, f3 | 2); return HLE_DONE; }
    if (code == 0xE1) { wr8(BDA, KB_FLAGS3, f3 | 1); return HLE_DONE; }
    wr8(BDA, KB_FLAGS3, (uint8_t)(f3 & ~((f3 & 1) && sc == 0x1D ? 0 : 3)));
    if (f3 & 1) return HLE_DONE;                                /* Pause: E1 1D 45, E1 9D C5; the 45 clears the state */
    if (code == 0xFA || code == 0xFE) return HLE_DONE;          /* replies of the keyboard */

    static const struct { uint8_t sc, bit; } modifier[] = { { 0x36, F_RSHIFT }, { 0x2A, F_LSHIFT }, { 0x1D, F_CTRL }, { 0x38, F_ALT } };
    static const struct { uint8_t sc, bit; } lock[] = { { 0x46, F_SCROLL }, { 0x45, F_NUM }, { 0x3A, F_CAPS }, { 0x52, F_INSERT } };
    uint8_t flags = bda8(KB_FLAGS);
    for (int i = 0; i < 4; i++) if (modifier[i].sc == sc) {
        if (e0 && i < 2) return HLE_DONE;                       /* fake shifts around the grey keys */
        if (i >= 2) {                                           /* left and right key counted separately */
            uint8_t left = i == 2 ? 1 : 2, right = i == 2 ? 4 : 8;
            if (e0) set_flag(KB_FLAGS3, right, down); else set_flag(KB_FLAGS2, left, down);
            down = (bda8(KB_FLAGS2) & left) || (bda8(KB_FLAGS3) & right);
        }
        set_flag(KB_FLAGS, modifier[i].bit, down);
        return HLE_DONE;
    }
    if (sc == 0x46 && down && (flags & F_CTRL)) {               /* Ctrl-Break */
        bios_flush_keys();
        put_key(0);
        wr8(BDA, 0x71, 0x80);
        AL = 1;
        return HLE_DONE;
    }
    if (sc == 0x37 && down && (e0 || (flags & (F_LSHIFT | F_RSHIFT)))) { AL = 2; return HLE_DONE; }     /* Print Screen */
    for (int i = 0; i < 4; i++) if (lock[i].sc == sc) {
        bool insert = lock[i].bit == F_INSERT;
        if (insert && !e0 && ((flags & F_NUM) != 0) != ((flags & (F_LSHIFT | F_RSHIFT)) != 0)) break;   /* keypad 0 */
        if (insert && (flags & (F_CTRL | F_ALT))) break;
        if (down && !(bda8(KB_FLAGS2) & lock[i].bit)) wr8(BDA, KB_FLAGS, flags ^ lock[i].bit);          /* not on repeat */
        set_flag(KB_FLAGS2, lock[i].bit, down);
        if (insert) break;
        return HLE_DONE;
    }
    if (!down) return HLE_DONE;
    uint16_t key = translate(sc, bda8(KB_FLAGS), e0);
    if (key) put_key(key);
    return HLE_DONE;
}

static int int16_keyboard(void) {
    uint16_t k = 0;
    bool enhanced = AH >= 0x10;
    switch (AH) {
    case 0x00: case 0x10:
        if (!(enhanced ? raw_key(&k, true) : bios_key(&k, true))) return HLE_WAIT;
        R.a.x = k;
        return HLE_DONE;
    case 0x01: case 0x11: {
        bool any = enhanced ? raw_key(&k, false) : bios_key(&k, false);
        if (any) R.a.x = k;
        ret_zf(!any);
        return HLE_DONE;
    }
    case 0x02: AL = bda8(KB_FLAGS); return HLE_DONE;
    case 0x12: AL = bda8(KB_FLAGS); AH = bda8(KB_FLAGS2); return HLE_DONE;
    case 0x03: return HLE_DONE;                 /* typematic rate: the host repeats keys */
    case 0x05: AL = put_key(R.c.x) ? 0 : 1; return HLE_DONE;
    }
    return missing(0x16);
}

/* ---- video ---- */
static void attr_out(uint8_t index, uint8_t v) {
    io_in8(0x3DA);                              /* flip-flop to "index" */
    io_out8(0x3C0, index);
    io_out8(0x3C0, v);
    io_in8(0x3DA);
    io_out8(0x3C0, 0x20);                       /* display on */
}
static void dac_block(uint8_t first, uint16_t count, uint16_t seg, uint16_t off) {
    io_out8(0x3C8, first);
    for (uint32_t i = 0; i < count * 3u; i++) io_out8(0x3C9, rd8(seg, (uint16_t)(off + i)));
}
static void set_mode(uint8_t mode) {
    uint8_t m = mode & 0x7F;
    bool text = m <= 3 || m == 7;
    vga_set_mode(mode);
    wr8(BDA, 0x49, m);
    wr16(BDA, 0x4A, m == 0x13 || m < 2 || m == 4 || m == 5 || m == 0x0D ? 40 : 80);
    wr16(BDA, 0x4C, text ? (m < 2 ? 0x0800 : 0x1000) : m == 0x13 ? 0xFA00 : 0x4000);
    wr16(BDA, 0x4E, 0);                         /* page offset */
    for (uint16_t i = 0; i < 8; i++) wr16(BDA, 0x50 + i * 2, 0);
    wr16(BDA, 0x60, text ? 0x0D0E : 0);         /* cursor shape */
    wr8(BDA, 0x62, 0);
    wr16(BDA, 0x63, 0x3D4);
    wr8(BDA, 0x84, 24);                         /* rows - 1 */
    wr16(BDA, 0x85, text ? 16 : 8);             /* character height */
}
static void scroll_text(void) {
    memmove(&M[0xB8000], &M[0xB8000 + 160], 160 * 24);
    for (int i = 0; i < 80; i++) M[0xB8000 + 160 * 24 + i * 2] = ' ';
}
void bios_tty(uint8_t ch) {
    if (vga_mode() > 3) return;                 /* no characters in graphics modes */
    uint8_t col = bda8(0x50), row = bda8(0x51);
    if (ch == '\r') col = 0;
    else if (ch == '\n') row++;
    else if (ch == '\b') { if (col) col--; }
    else if (ch != 7) {
        M[0xB8000 + (row * 80 + col) * 2] = ch;
        if (++col == 80) { col = 0; row++; }
    }
    if (row > 24) { scroll_text(); row = 24; }
    wr8(BDA, 0x50, col); wr8(BDA, 0x51, row);
}

static int int10_video(void) {
    switch (AH) {
    case 0x00: set_mode(AL); return HLE_DONE;
    case 0x01: wr16(BDA, 0x60, R.c.x); return HLE_DONE;
    case 0x02: wr16(BDA, 0x50 + (BH & 7) * 2, R.d.x); return HLE_DONE;
    case 0x03: R.d.x = bda16(0x50 + (BH & 7) * 2); R.c.x = bda16(0x60); return HLE_DONE;
    case 0x0B: if (BH == 0) attr_out(0x11, BL); return HLE_DONE;        /* border; BH=1 (CGA palette) means nothing here */
    case 0x0E: bios_tty(AL); return HLE_DONE;
    case 0x0F: AL = bda8(0x49); AH = (uint8_t)bda16(0x4A); BH = bda8(0x62); return HLE_DONE;
    case 0x10:
        switch (AL) {
        case 0x00: attr_out(BL & 0x1F, BH); return HLE_DONE;
        case 0x01: attr_out(0x11, BH); return HLE_DONE;
        case 0x02:                              /* 16 palette registers + border */
            for (uint8_t i = 0; i < 17; i++) attr_out(i < 16 ? i : 0x11, rd8(R.es, (uint16_t)(R.d.x + i)));
            return HLE_DONE;
        case 0x03: return HLE_DONE;             /* blink or bright background */
        case 0x10: io_out8(0x3C8, BL); io_out8(0x3C9, R.d.b.h); io_out8(0x3C9, R.c.b.h); io_out8(0x3C9, R.c.b.l); return HLE_DONE;
        case 0x12: dac_block(BL, R.c.x, R.es, R.d.x); return HLE_DONE;
        case 0x15: io_out8(0x3C7, BL); R.d.b.h = io_in8(0x3C9); R.c.b.h = io_in8(0x3C9); R.c.b.l = io_in8(0x3C9); return HLE_DONE;
        case 0x17:
            io_out8(0x3C7, BL);
            for (uint32_t i = 0; i < R.c.x * 3u; i++) wr8(R.es, (uint16_t)(R.d.x + i), io_in8(0x3C9));
            return HLE_DONE;
        }
        return missing(0x10);
    case 0x12:
        if (BL == 0x10) { R.b.x = 0x0003; R.c.x = 0x0009; return HLE_DONE; }        /* colour, 256 KB */
        if (R.a.x == 0x1210) return HLE_DONE;   /* the game loads 16 DAC colours with a mistyped 1012h: no effect on a real VGA, too */
        return missing(0x10);
    case 0x1A:
        if (AL == 0) { AL = 0x1A; R.b.x = 0x0008; }                                 /* VGA with analog colour display */
        else if (AL == 1) AL = 0x1A;
        return HLE_DONE;
    }
    return missing(0x10);
}

/* ---- the rest ---- */
static int int11_equipment(void) { R.a.x = bda16(0x10); return HLE_DONE; }
static int int12_memory(void) { R.a.x = bda16(0x13); return HLE_DONE; }
static int int15_system(void) {
    switch (AH) {
    case 0x84:                                  /* joystick */
        if (!g_joy.present) break;
        if (R.d.x == 0) AL = (uint8_t)(!g_joy.b1 << 4 | !g_joy.b2 << 5 | 0xC0);
        else { R.a.x = (uint16_t)(128 + g_joy.x * 120); R.b.x = (uint16_t)(128 + g_joy.y * 120); R.c.x = R.d.x = 0; }
        ret_cf(false);
        return HLE_DONE;
    case 0x88: R.a.x = 0; ret_cf(false); return HLE_DONE;                           /* no extended memory */
    case 0x91: AH = 0; ret_cf(false); return HLE_DONE;                              /* device ready: the sound drivers of 1.3 and 1.4 tell */
    case 0xC0: R.es = ROM_SEG; R.b.x = 0xE6F5; AH = 0; ret_cf(false); return HLE_DONE;
    default: missing(0x15);
    }
    AH = 0x86;
    ret_cf(true);
    return HLE_DONE;
}

void bios_init(void) {
    memset(&M[LIN(BDA, 0)], 0, 0x100);
    wr16(BDA, 0x00, 0x3F8);                     /* COM1 */
    wr16(BDA, 0x08, 0x378);                     /* LPT1 */
    wr16(BDA, 0x10, 0x5221);                    /* diskette, 80x25 colour, 1 serial, 1 parallel, game port; no FPU */
    wr16(BDA, 0x13, 640);
    wr16(BDA, KB_HEAD, 0x1E); wr16(BDA, KB_TAIL, 0x1E);
    wr16(BDA, KB_START, 0x1E); wr16(BDA, KB_END, 0x3E);
    wr8(BDA, KB_FLAGS3, 0x10);                  /* 101-key keyboard */
    set_mode(3);
    wr8(BDA, 0x87, 0x60);                       /* EGA/VGA active, 256 KB */
    wr8(BDA, 0x88, 0x09);
    wr8(BDA, 0x89, 0x11);
    wr8(BDA, 0x8A, 0x0B);                       /* display combination table index */

    clock_init();
    PcClock c;
    bios_clock(&c);
    uint32_t ms = (uint32_t)(((c.hour * 60 + c.minute) * 60 + c.second) * 1000 + c.hundredth * 10);
    uint32_t ticks = (uint32_t)((uint64_t)ms * PIT_HZ / 1000 / 65536);
    wr16(BDA, 0x6C, (uint16_t)ticks);
    wr16(BDA, 0x6E, (uint16_t)(ticks >> 16));

    hle_register(0x08, int08_tick);
    hle_register(0x09, int09_key);
    hle_register(0x10, int10_video);
    hle_register(0x11, int11_equipment);
    hle_register(0x12, int12_memory);
    hle_register(0x15, int15_system);
    hle_register(0x16, int16_keyboard);
    hle_register(0x1A, int1a_time);
}
