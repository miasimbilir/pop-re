/* VGA: mode 13h (plain memory at A000), colour text mode (B800), DAC, status register, register files.
 *
 * Only what a colour VGA in modes 3 and 13h shows is modelled. The game also contains EGA, Tandy, CGA and Hercules
 * drivers; their registers are stored (3C4, 3CE, 3D4) or ignored (3B4-3BF, 3D8, 3DE) without any effect.
 *
 * Timing of both modes: 25.175 MHz dot clock, 800 dots per line, 449 lines, i.e. 31.469 kHz / 70.086 Hz. The picture is
 * 640 dots by 400 lines (200 doubled), the retrace pulse is lines 412 and 413. The beam position is a function of
 * cpu_now() alone, so status reads are the same in every run. */
#include "vga.h"
#include <stdlib.h>

#define DOT_HZ       25175000u
#define LINE_DOTS    800u
#define FRAME_LINES  449u
#define FRAME_DOTS   (LINE_DOTS * FRAME_LINES)
#define SHOWN_DOTS   640u
#define SHOWN_LINES  400u
#define SYNC_LINE    412u
#define SYNC_LINES   2u

#define GFX_MEM   (M + 0xA0000)
#define TEXT_MEM  (M + 0xB8000)
enum { TEXT_COLS = 80, TEXT_ROWS = 25, GLYPH_H = 16 };

static int g_mode = 3;

/* ---- register files: index port + data port ---- */
typedef struct { uint8_t index, count, reg[32]; } RegFile;
static RegFile g_seq = { 0, 5 }, g_gfx = { 0, 9 }, g_crtc = { 0, 25 }, g_attr = { 0, 21 };
static bool g_attr_data;                        /* attribute flip-flop: the next write to 3C0h is data */
static uint8_t g_misc;

static uint8_t regs_in(RegFile *f, bool data) { return !data ? f->index : f->index < f->count ? f->reg[f->index] : 0xFF; }
static void regs_out(RegFile *f, bool data, uint8_t v) {
    if (!data) f->index = v & 0x1F;
    else if (f->index < f->count) f->reg[f->index] = v;
}
static uint32_t display_start(void) { return (uint32_t)g_crtc.reg[0x0C] << 8 | g_crtc.reg[0x0D]; }

/* ---- DAC ---- */
static struct { uint8_t rgb[256 * 3], mask, read, write, step, state; } g_dac;     /* step: next component, 0..2 */

const uint8_t *vga_dac(void) { return g_dac.rgb; }

static uint8_t dac_in(uint16_t port) {
    switch (port) {
    case 0x3C6: return g_dac.mask;
    case 0x3C7: return g_dac.state;             /* 3 = reading, 0 = writing */
    case 0x3C8: return g_dac.write;
    }
    uint8_t v = g_dac.rgb[g_dac.read * 3 + g_dac.step];
    if (++g_dac.step == 3) { g_dac.step = 0; g_dac.read++; }
    return v;
}
static void dac_out(uint16_t port, uint8_t v) {
    switch (port) {
    case 0x3C6: g_dac.mask = v; return;
    case 0x3C7: g_dac.read = v; g_dac.write = (uint8_t)(v + 1); g_dac.step = 0; g_dac.state = 3; return;
    case 0x3C8: g_dac.write = v; g_dac.step = 0; g_dac.state = 0; return;
    }
    g_dac.rgb[g_dac.write * 3 + g_dac.step] = v & 63;
    if (++g_dac.step == 3) { g_dac.step = 0; g_dac.write++; }
}

/* ---- beam position ---- */
static uint64_t scale(uint64_t v, uint64_t mul, uint64_t div, bool up) {       /* v * mul / div without overflow */
    return v / div * mul + (v % div * mul + (up ? div - 1 : 0)) / div;
}
uint64_t vga_next_vblank(uint64_t after) {
    const uint32_t blank = SHOWN_LINES * LINE_DOTS;
    uint64_t frame = scale(after, DOT_HZ, ICOUNT_HZ, false) / FRAME_DOTS;
    for (;; frame++) {
        uint64_t t = scale(frame * FRAME_DOTS + blank, ICOUNT_HZ, DOT_HZ, true);
        if (t > after) return t;
    }
}
static uint8_t status_in(void) {                /* bit 0: not displaying, bit 3: vertical retrace */
    uint32_t dot = (uint32_t)(scale(cpu_now(), DOT_HZ, ICOUNT_HZ, false) % FRAME_DOTS), line = dot / LINE_DOTS;
    g_attr_data = false;
    return (uint8_t)((line >= SHOWN_LINES || dot % LINE_DOTS >= SHOWN_DOTS) | (line >= SYNC_LINE && line < SYNC_LINE + SYNC_LINES) << 3);
}

/* ---- ports ---- */
static uint8_t vga_in(uint16_t port) {
    switch (port) {
    case 0x3C0: return g_attr.index;
    case 0x3C1: return g_attr.index % 32 < g_attr.count ? g_attr.reg[g_attr.index % 32] : 0xFF;
    case 0x3C4: case 0x3C5: return regs_in(&g_seq, port & 1);
    case 0x3C6: case 0x3C7: case 0x3C8: case 0x3C9: return dac_in(port);
    case 0x3CC: return g_misc;
    case 0x3CE: case 0x3CF: return regs_in(&g_gfx, port & 1);
    case 0x3D4: case 0x3D5: return regs_in(&g_crtc, port & 1);
    case 0x3DA: return status_in();
    default: return 0xFF;                       /* nothing there on a colour VGA */
    }
}
static void vga_out(uint16_t port, uint8_t v) {
    switch (port) {
    case 0x3C0:
        if (!g_attr_data) g_attr.index = v & 0x3F;                  /* bit 5: display enable */
        else if (g_attr.index % 32 < g_attr.count) g_attr.reg[g_attr.index % 32] = v;
        g_attr_data = !g_attr_data;
        break;
    case 0x3C2: g_misc = v; break;
    case 0x3C4: case 0x3C5: regs_out(&g_seq, port & 1, v); break;
    case 0x3C6: case 0x3C7: case 0x3C8: case 0x3C9: dac_out(port, v); break;
    case 0x3CE: case 0x3CF: regs_out(&g_gfx, port & 1, v); break;
    case 0x3D4: case 0x3D5: regs_out(&g_crtc, port & 1, v); break;
    }
}

/* ---- mode set ---- */
static void dac_set(int i, int r, int g, int b) {
    g_dac.rgb[i * 3] = (uint8_t)r; g_dac.rgb[i * 3 + 1] = (uint8_t)g; g_dac.rgb[i * 3 + 2] = (uint8_t)b;
}
static void dac_ega(int i, int c) {             /* c: rgbRGB, one 1/3 and one 2/3 bit per component */
#define PART(hi, lo) ((c >> (hi) & 1) * 42 + (c >> (lo) & 1) * 21)
    dac_set(i, PART(2, 5), PART(1, 4), PART(0, 3));
#undef PART
}
static uint8_t ega_index(int colour) { return (uint8_t)(colour == 6 ? 0x14 : colour < 8 ? colour : colour + 0x30); }

/* BIOS default palette of mode 13h: 16 EGA colours, 16 greys, 9 colour wheels of 24 hues, 8 blacks. */
static void dac_default_256(void) {
    static const uint8_t grey[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
    static const uint8_t level[9][5] = {
        { 0, 16, 31, 47, 63 }, { 31, 39, 47, 55, 63 }, { 45, 49, 54, 58, 63 },
        { 0,  7, 14, 21, 28 }, { 14, 17, 21, 24, 28 }, { 20, 22, 24, 26, 28 },
        { 0,  4,  8, 12, 16 }, {  8, 10, 12, 14, 16 }, { 11, 12, 13, 15, 16 } };
    static const uint8_t blue[24] = { 4, 4, 4, 4, 4, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 4, 4, 4 };
    memset(g_dac.rgb, 0, sizeof g_dac.rgb);
    for (int i = 0; i < 16; i++) { dac_ega(i, ega_index(i)); dac_set(16 + i, grey[i], grey[i], grey[i]); }
    for (int w = 0; w < 9; w++)
        for (int h = 0; h < 24; h++)
            dac_set(32 + w * 24 + h, level[w][blue[(h + 16) % 24]], level[w][blue[(h + 8) % 24]], level[w][blue[h]]);
}

int vga_mode(void) { return g_mode; }

void vga_set_mode(int mode) {                   /* bit 7: keep the video memory */
    static const uint8_t seq13[5] = { 3, 1, 15, 0, 14 }, gfx13[9] = { 0, 0, 0, 0, 0, 0x40, 5, 15, 255 };
    static const uint8_t crtc13[25] = { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0, 0x41, 0, 0, 0, 0, 0, 0,
                                        0x9C, 0x8E, 0x8F, 0x28, 0x40, 0x96, 0xB9, 0xA3, 0xFF };
    static const uint8_t seq3[5] = { 3, 0, 3, 0, 2 }, gfx3[9] = { 0, 0, 0, 0, 0, 0x10, 14, 0, 255 };
    static const uint8_t crtc3[25] = { 0x5F, 0x4F, 0x50, 0x82, 0x55, 0x81, 0xBF, 0x1F, 0, 0x4F, 0x0D, 0x0E, 0, 0, 0, 0,
                                       0x9C, 0x8E, 0x8F, 0x28, 0x1F, 0x96, 0xB9, 0xA3, 0xFF };
    bool keep = mode & 0x80, gfx = (mode & 0x7F) == 0x13;
    g_mode = mode & 0x7F;
    if (!gfx && g_mode > 3) log_msg("vga: mode %02xh is not supported", g_mode);
    memcpy(g_seq.reg, gfx ? seq13 : seq3, sizeof seq3);
    memcpy(g_gfx.reg, gfx ? gfx13 : gfx3, sizeof gfx3);
    memcpy(g_crtc.reg, gfx ? crtc13 : crtc3, sizeof crtc3);
    g_misc = gfx ? 0x63 : 0x67;
    memset(g_attr.reg, 0, sizeof g_attr.reg);
    for (int i = 0; i < 16; i++) g_attr.reg[i] = gfx ? (uint8_t)i : ega_index(i);
    g_attr.reg[0x10] = gfx ? 0x41 : 0x0C;
    g_attr.reg[0x12] = 0x0F;
    g_attr.reg[0x13] = gfx ? 0 : 8;
    g_attr.index = 0x20;
    g_attr_data = false;
    if (gfx) dac_default_256();
    else for (int i = 0; i < 256; i++) dac_ega(i, i & 63);
    g_dac.mask = 0xFF;
    g_dac.read = g_dac.write = g_dac.step = g_dac.state = 0;
    if (keep) return;
    if (gfx) memset(GFX_MEM, 0, 0x10000);
    else if (g_mode <= 3) for (int i = 0; i < 0x8000; i += 2) { TEXT_MEM[i] = ' '; TEXT_MEM[i + 1] = 7; }
}

void vga_init(void) {
    vga_set_mode(3);
    io_register(0x3B0, 0x3BB, vga_in, vga_out);     /* 3BC-3BE belongs to a printer port */
    io_register(0x3BF, 0x3DF, vga_in, vga_out);
}

/* ---- picture ---- */
/* Own 5x8 letters, one 5-bit row after the other from the top bits down; drawn 6 pixels wide and 16 high. */
static const uint64_t FONT[96] = {
    0x0000000000, 0x2108420080, 0x5294000000, 0x52BEAFA940, 0x23E8E2F880, 0xCE44444E60,
    0x64A88AC9A0, 0x2110000000, 0x1110841040, 0x4104211100, 0x012AEA9000, 0x0109F21000,
    0x00000018CC, 0x0001F00000, 0x0000003180, 0x0844444200, 0x74675CC5C0, 0x23084211C0,
    0x74422223E0, 0x744260C5C0, 0x11952F8840, 0xFC3C10C5C0, 0x3221E8C5C0, 0xF844442100,
    0x7462E8C5C0, 0x7462F08980, 0x0318003180, 0x0318003188, 0x1111041040, 0x003E0F8000,
    0x4104111100, 0x7442220080, 0x746F5BC1E0, 0x7463F8C620, 0xF463E8C7C0, 0x74610845C0,
    0xF46318C7C0, 0xFC21E843E0, 0xFC21E84200, 0x746178C5E0, 0x8C63F8C620, 0x71084211C0,
    0x3884214980, 0x8CA98A4A20, 0x84210843E0, 0x8EEB58C620, 0x8E7359CE20, 0x746318C5C0,
    0xF463E84200, 0x74631AC9A0, 0xF463EA4A20, 0x7C20E087C0, 0xF908421080, 0x8C6318C5C0,
    0x8C63152880, 0x8C635AEE20, 0x8C54454620, 0x8C54421080, 0xF8444443E0, 0x72108421C0,
    0x8410410420, 0x70842109C0, 0x22A2000000, 0x000000001F, 0x4104000000, 0x001C17C5E0,
    0x843D18C7C0, 0x001D0841E0, 0x085F18C5E0, 0x001D1FC1E0, 0x323C842100, 0x001F18BC2E,
    0x843D18C620, 0x20184211C0, 0x100C21084C, 0x84254C5240, 0x61084211C0, 0x00355AD6A0,
    0x003D18C620, 0x001D18C5C0, 0x003D18FA10, 0x001F18BC21, 0x002D984200, 0x001F0707C0,
    0x423C8424C0, 0x002318C5E0, 0x002318A880, 0x00235AD540, 0x0022A22A20, 0x002318BC2E,
    0x003E2223E0, 0x1108821040, 0x2108421084, 0x4108221100, 0x0013600000, 0x011518FC00,
};
/* 16 rows of a code page 437 character (letters, plus the line and block characters that DOS programs draw boxes with) */
static void glyph(uint8_t c, uint8_t out[GLYPH_H]) {
    memset(out, 0, GLYPH_H);
    if (c >= 32 && c < 128) {
        for (int y = 0; y < GLYPH_H; y++) {
            unsigned r = (unsigned)(FONT[c - 32] >> (35 - y / 2 * 5)) & 31;
            out[y] = (uint8_t)(r << 2 | r << 1);
        }
    } else if (c >= 0xB0 && c <= 0xDF) {
        /* lines to the left, right, top, bottom: 0 none, 1 single, 2 double; one digit each for B3h..DAh */
        static const uint16_t line[40] = { 0x0011, 0x1011, 0x2011, 0x1022, 0x1002, 0x2001, 0x2022, 0x0022, 0x2002, 0x2020, 0x1020, 0x2010, 0x1001,
            0x0110, 0x1110, 0x1101, 0x0111, 0x1100, 0x1111, 0x0211, 0x0122, 0x0220, 0x0202, 0x2220, 0x2202, 0x0222, 0x2200, 0x2222,
            0x2210, 0x1120, 0x2201, 0x1102, 0x0120, 0x0210, 0x0201, 0x0102, 0x1122, 0x2211, 0x1010, 0x0101 };
        for (int y = 0; y < GLYPH_H; y++) {
            if (c < 0xB3) out[y] = c == 0xB0 ? (y & 1 ? 0x22 : 0x88) : c == 0xB1 ? (y & 1 ? 0x55 : 0xAA) : (y & 1 ? 0xDD : 0x77);
            else if (c > 0xDA) out[y] = c == 0xDB ? 0xFF : c == 0xDC ? (y > 7 ? 0xFF : 0) : c == 0xDD ? 0xF0 : c == 0xDE ? 0x0F : (y < 8 ? 0xFF : 0);
            else {
                int l = line[c - 0xB3], left = l >> 12, right = l >> 8 & 15, part = y < 8 ? l >> 4 & 15 : l & 15;
                out[y] = part == 1 ? 0x18 : part == 2 ? 0x24 : 0;
                if ((y == 7 && (left == 1 || right == 1)) || ((y == 6 || y == 9) && (left == 2 || right == 2)))
                    out[y] |= (uint8_t)((left ? 0xF8 : 0) | (right ? 0x1F : 0));
            }
        }
    }
}

const uint8_t *vga_pixels(void) { return g_mode == 0x13 && !display_start() ? GFX_MEM : NULL; }
static uint32_t dac_argb(int i) {
    const uint8_t *c = g_dac.rgb + (i & g_dac.mask) * 3;
#define WIDE(v) ((uint32_t)((v) << 2 | (v) >> 4))
    return 0xFF000000u | WIDE(c[0]) << 16 | WIDE(c[1]) << 8 | WIDE(c[2]);
#undef WIDE
}

void vga_render(VgaFrame *f) {
    uint32_t start = display_start();
    if (g_mode == 0x13) {
        uint32_t lut[256];
        for (int i = 0; i < 256; i++) lut[i] = dac_argb(i);
        f->w = 320; f->h = 200;
        for (uint32_t i = 0; i < 320 * 200; i++) f->px[i] = lut[GFX_MEM[(start * 4 + i) & 0xFFFF]];
        return;
    }
    f->w = TEXT_COLS * 8; f->h = TEXT_ROWS * GLYPH_H;
    if (g_mode > 3) { for (int i = 0; i < f->w * f->h; i++) f->px[i] = 0xFF000000u; return; }
    for (int cell = 0; cell < TEXT_COLS * TEXT_ROWS; cell++) {
        const uint8_t *t = TEXT_MEM + ((start + (uint32_t)cell) * 2 & 0x7FFF);
        uint32_t fg = dac_argb(g_attr.reg[t[1] & 15]), bg = dac_argb(g_attr.reg[t[1] >> 4 & 7]);
        uint32_t *d = f->px + cell / TEXT_COLS * GLYPH_H * f->w + cell % TEXT_COLS * 8;
        uint8_t rows[GLYPH_H];
        glyph(t[0], rows);
        for (int y = 0; y < GLYPH_H; y++, d += f->w) for (int x = 0; x < 8; x++) d[x] = rows[y] >> (7 - x) & 1 ? fg : bg;
    }
}

bool vga_snapshot(VgaFrame *f) {
    static struct { int mode; uint32_t start; uint8_t mask, attr[16], dac[768], mem[320 * 200]; } last = { -1 };
    const uint8_t *mem = g_mode == 0x13 ? GFX_MEM : TEXT_MEM;
    size_t n = g_mode == 0x13 ? sizeof last.mem : 0x8000;
    bool wrapped = g_mode == 0x13 && display_start();           /* then the last 1536 bytes can be visible, too */
    if (!wrapped && last.mode == g_mode && last.start == display_start() && last.mask == g_dac.mask && !memcmp(last.attr, g_attr.reg, 16)
        && !memcmp(last.dac, g_dac.rgb, 768) && !memcmp(last.mem, mem, n)) return false;
    last.mode = g_mode; last.start = display_start(); last.mask = g_dac.mask;
    memcpy(last.attr, g_attr.reg, 16);
    memcpy(last.dac, g_dac.rgb, 768);
    memcpy(last.mem, mem, n);
    vga_render(f);
    return true;
}

int vga_text_line(int row, char *out, int n) {
    int len = 0;
    if (g_mode > 3) { out[0] = 0; return 0; }
    for (int x = 0; x < TEXT_COLS && x < n - 1; x++) {
        uint8_t c = TEXT_MEM[((display_start() + (uint32_t)(row * TEXT_COLS + x)) * 2) & 0x7FFF];
        out[x] = c >= 32 && c < 127 ? (char)c : ' ';
        if (out[x] != ' ') len = x + 1;
    }
    out[len] = 0;
    return len;
}
