/* The game's own font. The glyphs are read from the player's PRINCE.EXE in emulated memory (image 1a13:0000); the letters with
 * accents and a few signs are drawn here in the same style: stems 2 pixels, bars 1 pixel.
 * Font block: u8 first, last; u16 ascent, descent, line gap, letter gap; u16 offset per glyph. Glyph: u16 height, width, bytes per row; rows, 1 bit
 * per pixel, most significant bit left. The built-in font has 20h..83h, ascent 7, descent 2; 80h is a check mark, 81h..83h are key caps. */
#include "lang.h"

enum { FIRST = 0x20, LAST = 0x83, GAP = 1, PITCH = 10, ROWS = 10 };

/* Own glyphs: 10 rows, the first one above the capitals, the last two below the base line. One line per letter is all a new language needs.
 * LETTER = also in the font for the game's text engine, BOTTOM = its shape on the bottom line, where nothing below the base line is visible,
 * SIGN = only for the menus. Accented capitals are one row lower, so that an accent of two rows can stand on them. */
enum { LETTER, BOTTOM, SIGN };
static const struct { uint16_t ch; uint8_t kind; const char *rows; } OWN[] = {
    { 0x00C7, LETTER, "...... .####. ##..## ##.... ##.... ##.... ##..## .####. ..##.. .##..." },  /* C cedilla */
    { 0x00E7, LETTER, "...... ...... ...... .####. ##..## ##.... ##..## .####. ..##.. .##..." },
    { 0x011E, LETTER, "#....# .####. ...... .####. ##.... ##.### ##..## .####. ...... ......" },  /* G breve */
    { 0x011F, LETTER, "#....# .####. ...... .####. ##..## ##..## ##..## .##### ....## .####." },
    { 0x0130, LETTER, ".##. .... #### .##. .##. .##. .##. #### .... ...." },                    /* I with a dot */
    { 0x0131, LETTER, ".. .. .. ## ## ## ## ## .. .." },                                        /* i without a dot */
    { 0x00D6, LETTER, "##..## ...... .####. ##..## ##..## ##..## ##..## .####. ...... ......" },  /* O diaeresis */
    { 0x00F6, LETTER, "...... ##..## ...... .####. ##..## ##..## ##..## .####. ...... ......" },
    { 0x015E, LETTER, "...... .####. ##..## ##.... .####. ....## ##..## .####. ..##.. .##..." },  /* S cedilla */
    { 0x015F, LETTER, "...... ...... ...... .####. ##.... .####. ....## #####. ..##.. .##..." },
    { 0x00DC, LETTER, "##..## ...... ##..## ##..## ##..## ##..## ##..## .##### ...... ......" },  /* U diaeresis */
    { 0x00FC, LETTER, "...... ##..## ...... ##..## ##..## ##..## ##..## .##### ...... ......" },
    { 0x00E1, LETTER, "...##. ..##.. ...... .####. ....## .##### ##..## .##### ...... ......" },  /* a: acute, grave, circumflex, tilde, diaeresis */
    { 0x00E0, LETTER, ".##... ..##.. ...... .####. ....## .##### ##..## .##### ...... ......" },
    { 0x00E2, LETTER, "..##.. .#..#. ...... .####. ....## .##### ##..## .##### ...... ......" },
    { 0x00E3, LETTER, ".##..# #..##. ...... .####. ....## .##### ##..## .##### ...... ......" },
    { 0x00E4, LETTER, "...... ##..## ...... .####. ....## .##### ##..## .##### ...... ......" },
    { 0x00E9, LETTER, "...##. ..##.. ...... .####. ##..## ###### ##.... .##### ...... ......" },  /* e */
    { 0x00E8, LETTER, ".##... ..##.. ...... .####. ##..## ###### ##.... .##### ...... ......" },
    { 0x00EA, LETTER, "..##.. .#..#. ...... .####. ##..## ###### ##.... .##### ...... ......" },
    { 0x00EB, LETTER, "...... ##..## ...... .####. ##..## ###### ##.... .##### ...... ......" },
    { 0x00ED, LETTER, ".## ##. ... ##. ##. ##. ##. ##. ... ..." },                              /* i */
    { 0x00EC, LETTER, "##. .## ... .## .## .## .## .## ... ..." },
    { 0x00EE, LETTER, ".##. #..# .... .##. .##. .##. .##. .##. .... ...." },
    { 0x00EF, LETTER, ".... #..# .... .##. .##. .##. .##. .##. .... ...." },
    { 0x00F1, LETTER, ".##..# #..##. ...... #####. ##..## ##..## ##..## ##..## ...... ......" },  /* n */
    { 0x00F3, LETTER, "...##. ..##.. ...... .####. ##..## ##..## ##..## .####. ...... ......" },  /* o */
    { 0x00F2, LETTER, ".##... ..##.. ...... .####. ##..## ##..## ##..## .####. ...... ......" },
    { 0x00F4, LETTER, "..##.. .#..#. ...... .####. ##..## ##..## ##..## .####. ...... ......" },
    { 0x00F5, LETTER, ".##..# #..##. ...... .####. ##..## ##..## ##..## .####. ...... ......" },
    { 0x00FA, LETTER, "...##. ..##.. ...... ##..## ##..## ##..## ##..## .##### ...... ......" },  /* u */
    { 0x00F9, LETTER, ".##... ..##.. ...... ##..## ##..## ##..## ##..## .##### ...... ......" },
    { 0x00FB, LETTER, "..##.. .#..#. ...... ##..## ##..## ##..## ##..## .##### ...... ......" },
    { 0x0153, LETTER, ".......... .......... .......... .###.####. ##..##..## ##..###### ##..##.... .###.##### .......... .........." },  /* oe */
    { 0x00DF, LETTER, "...... .####. ##..## ##..## ##.##. ##..## ##..## ##.##. ...... ......" },  /* sharp s */
    { 0x00C1, LETTER, "...##. ..##.. .####. ##..## ##..## ###### ##..## ##..## ...... ......" },  /* A */
    { 0x00C0, LETTER, ".##... ..##.. .####. ##..## ##..## ###### ##..## ##..## ...... ......" },
    { 0x00C2, LETTER, "..##.. .#..#. .####. ##..## ##..## ###### ##..## ##..## ...... ......" },
    { 0x00C3, LETTER, ".##.#. #.##.. .####. ##..## ##..## ###### ##..## ##..## ...... ......" },
    { 0x00C4, LETTER, "##..## ...... .####. ##..## ##..## ###### ##..## ##..## ...... ......" },
    { 0x00C9, LETTER, "..##. .##.. ##### ##... ####. ##... ##... ##### ..... ....." },          /* E */
    { 0x00C8, LETTER, ".##.. ..##. ##### ##... ####. ##... ##... ##### ..... ....." },
    { 0x00CA, LETTER, "..#.. .#.#. ..... ##### ##... ####. ##... ##### ..... ....." },
    { 0x00CB, LETTER, "##.## ..... ##### ##... ####. ##... ##... ##### ..... ....." },
    { 0x00CD, LETTER, "..## .##. .... #### .##. .##. .##. #### .... ...." },                    /* I */
    { 0x00CC, LETTER, "##.. .##. .... #### .##. .##. .##. #### .... ...." },
    { 0x00CE, LETTER, ".##. #..# .... #### .##. .##. .##. #### .... ...." },
    { 0x00CF, LETTER, "#..# .... #### .##. .##. .##. .##. #### .... ...." },
    { 0x00D1, LETTER, ".##.#. #.##.. ##..## ###.## ###### ##.### ##..## ##..## ...... ......" },  /* N */
    { 0x00D3, LETTER, "...##. ..##.. .####. ##..## ##..## ##..## ##..## .####. ...... ......" },  /* O */
    { 0x00D2, LETTER, ".##... ..##.. .####. ##..## ##..## ##..## ##..## .####. ...... ......" },
    { 0x00D4, LETTER, "..##.. .#..#. .####. ##..## ##..## ##..## ##..## .####. ...... ......" },
    { 0x00D5, LETTER, ".##.#. #.##.. .####. ##..## ##..## ##..## ##..## .####. ...... ......" },
    { 0x00DA, LETTER, "...##. ..##.. ##..## ##..## ##..## ##..## ##..## .##### ...... ......" },  /* U */
    { 0x00D9, LETTER, ".##... ..##.. ##..## ##..## ##..## ##..## ##..## .##### ...... ......" },
    { 0x00DB, LETTER, "..##.. .#..#. ...... ##..## ##..## ##..## ##..## .##### ...... ......" },
    { 0x0152, LETTER, ".......... .######### ##..##.... ##..##.... ##..#####. ##..##.... ##..##.... .######### .......... .........." },  /* OE */
    { 0x1E9E, LETTER, "....... .#####. ##...## ##..##. ##.###. ##...## ##...## ##.###. ....... ......." },  /* capital sharp s */
    { 0x00A1, LETTER, ".. .. .. ## .. ## ## ## ## ##" },                                        /* inverted ! and ?, hanging below the base line */
    { 0x00BF, LETTER, "...... ...... ...... ..##.. ...... ..##.. .##... ##.... ##..## .####." },
    { 0x00C7, BOTTOM, ".####. ##..## ##.... ##.... ##..## .####. ..#... .##... ...... ......" },
    { 0x015E, BOTTOM, ".####. ##..## .##... ...##. ##..## .####. ..#... .##... ...... ......" },
    { 0x00A1, BOTTOM, ".. ## .. ## ## ## ## ## .. .." },
    { 0x00BF, BOTTOM, "...... ..##.. ...... ..##.. .##... ##.... ##..## .####. ...... ......" },
    { 0x2026, SIGN, "........ ........ ........ ........ ........ ........ ##.##.## ##.##.## ........ ........" },  /* ellipsis */
    { 0x00B7, SIGN, ".. .. .. .. ## ## .. .. .. .." },                                          /* middle dot, bullet */
    { 0x2022, SIGN, ".... .... .... .##. #### #### .##. .... .... ...." },
    { 0x2014, SIGN, "........ ........ ........ ........ ........ ######## ........ ........ ........ ........" },  /* dash */
    { 0x00D7, SIGN, "...... ...... ...... ##..## .####. ..##.. .####. ##..## ...... ......" },  /* multiplication sign */
    { 0x00B0, SIGN, ".... .##. #..# .##. .... .... .... .... .... ...." },                      /* degree */
    { 0x25B2, SIGN, "....... ....... ....... ...#... ..###.. .#####. ####### ....... ....... ......." },  /* triangles: up, right, down, left */
    { 0x25BA, SIGN, "..... ##... ###.. ####. ##### ####. ###.. ##... ..... ....." },
    { 0x25BC, SIGN, "....... ....... ....... ####### .#####. ..###.. ...#... ....... ....... ......." },
    { 0x25C4, SIGN, "..... ...## ..### .#### ##### .#### ..### ...## ..... ....." },
    { 0x2191, SIGN, "...... ..##.. .####. ###### ..##.. ..##.. ..##.. ..##.. ...... ......" },  /* arrows: up, right, down, left */
    { 0x2192, SIGN, "........ ........ ....##.. .....##. ######## .....##. ....##.. ........ ........ ........" },
    { 0x2193, SIGN, "...... ..##.. ..##.. ..##.. ..##.. ###### .####. ..##.. ...... ......" },
    { 0x2190, SIGN, "........ ........ ..##.... .##..... ######## .##..... ..##.... ........ ........ ........" },
};
/* the same signs as built-in glyphs */
static const struct { uint16_t ch; uint8_t code; } SAME[] = {
    { 0x2018, '`' }, { 0x2019, '\'' }, { 0x201C, '"' }, { 0x201D, '"' }, { 0x2013, '-' }, { 0x2212, '-' }, { 0x00A0, ' ' }, { 0x2713, 0x80 },
    { 0x2387, 0x81 }, { 0x2303, 0x82 }, { 0x238B, 0x83 },       /* the signs for the Alt, Ctrl and Esc keys: key caps */
};
#define COUNT(a) ((int)(sizeof (a) / sizeof *(a)))
enum { BUILT_IN = LAST - FIRST + 1 };

typedef struct { uint8_t w, h; int8_t top; uint32_t row[ROWS]; } Glyph;     /* bit 31 = leftmost pixel; top = first row relative to the capitals */
static Glyph g_glyphs[BUILT_IN + sizeof OWN / sizeof *OWN];
static uint8_t g_code[COUNT(OWN)];              /* in the font for the game's text engine; 0 = not there */
static int g_last;                              /* the last code */
static bool g_ready;

static bool is_font(uint32_t at) {
    static const uint8_t head[10] = { FIRST, LAST, 7, 0, 2, 0, 1, 0, GAP, 0 };
    return !memcmp(M + at, head, sizeof head);
}
static uint32_t find_font(void) {               /* linear address, 0 = none */
    uint32_t at = LIN((uint16_t)(IMAGE_SEG + AT(FONT_SEG)), 0);
    if (is_font(at)) return at;
    for (at = LIN(IMAGE_SEG, 0); at < 0x9F000; at++) if (is_font(at)) return at;    /* another version of the game */
    return 0;
}
static uint16_t at16(uint32_t a) { return (uint16_t)(M[a] | M[a + 1] << 8); }
bool font_ready(void) {
    if (g_ready) return true;
    uint32_t font = find_font();
    if (!font) return false;                    /* the program is not in memory yet */
    for (int i = 0; i < BUILT_IN; i++) {
        Glyph *g = &g_glyphs[i];
        uint32_t at = font + at16(font + 10 + 2 * i), stride = at16(at + 4);
        g->h = (uint8_t)at16(at); g->w = (uint8_t)at16(at + 2);
        for (uint32_t y = 0; y < g->h && y < ROWS; y++)
            for (uint32_t x = 0; x < stride && x < 4; x++) g->row[y] |= (uint32_t)M[at + 6 + y * stride + x] << (24 - 8 * x);
    }
    g_last = LAST;
    for (int i = 0; i < COUNT(OWN); i++) {
        if (OWN[i].kind != SIGN && g_last < 0xFF) g_code[i] = (uint8_t)++g_last;
        Glyph *g = &g_glyphs[BUILT_IN + i];
        const char *p = OWN[i].rows;
        g->w = (uint8_t)strcspn(p + strcspn(p, " ") + 1, " "); g->h = ROWS; g->top = -1;
        for (int y = 0; y < ROWS; y++, p += *p == ' ') for (int x = 0; *p && *p != ' '; x++, p++) if (*p == '#') g->row[y] |= 0x80000000u >> x;
    }
    return g_ready = true;
}

static int own_index(uint32_t ch, bool bottom) {        /* bottom: a shape for the bottom line, if there is one */
    int found = -1;
    for (int i = 0; i < COUNT(OWN); i++) if (OWN[i].ch == ch) { if ((OWN[i].kind == BOTTOM) == bottom) return i; if (bottom) found = i; }
    return found;
}
static uint32_t same_sign(uint32_t ch) {
    for (int i = 0; i < COUNT(SAME); i++) if (SAME[i].ch == ch) return SAME[i].code;
    return ch >= 0x7F ? 0 : ch;
}
static const Glyph *glyph(uint32_t ch) {        /* never NULL; unknown characters are question marks */
    int own = own_index(ch, false);
    uint32_t code = same_sign(ch);
    return &g_glyphs[own >= 0 ? BUILT_IN + own : (code >= FIRST ? code : '?') - FIRST];
}

uint32_t utf8_next(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    if (!*p) return 0;
    int more = *p < 0x80 ? 0 : *p >= 0xF0 ? 3 : *p >= 0xE0 ? 2 : *p >= 0xC0 ? 1 : -1;
    uint32_t ch = more > 0 ? *p & (0x3Fu >> more) : *p;
    p++;
    for (int i = 0; i < more; i++) { if ((*p & 0xC0) != 0x80) { more = -1; break; } ch = ch << 6 | (*p++ & 0x3F); }
    *s = (const char *)p;
    return more < 0 ? '?' : ch;
}

/* ---- text of the user interface ---- */
int font_width(const char *s) {                 /* the widest line */
    int x = 0, widest = 0;
    if (!font_ready()) return 0;
    for (uint32_t ch; (ch = utf8_next(&s));) {
        x = ch == '\n' ? 0 : x + glyph(ch)->w + GAP;
        if (x - GAP > widest) widest = x - GAP;
    }
    return widest;
}
static void draw(VgaFrame *f, int x, int y, const char *s, uint32_t argb, bool on_key) {    /* always opaque; '\n' starts a new line at x */
    enum { BOWL = 4 };                          /* rows of g, j, p, q, y from here on can be left out */
    int left = x;
    if (!font_ready()) return;
    for (uint32_t ch; (ch = utf8_next(&s));) {
        if (ch == '\n') { x = left; y += PITCH; continue; }
        const Glyph *g = glyph(ch);
        int cut = !on_key ? 0 : ch == 'y' ? 2 : ch == 'g' || ch == 'j' || ch == 'p' || ch == 'q';
        for (int j = 0; j < g->h - cut; j++)
            for (int i = 0; i < g->w; i++) {
                int px = x + i, py = y + g->top + j;
                if (g->row[j < BOWL ? j : j + cut] << i & 0x80000000u && px >= 0 && px < f->w && py >= 0 && py < f->h) f->px[py * f->w + px] = argb | 0xFF000000u;
            }
        x += g->w + GAP;
    }
}
void font_draw(VgaFrame *f, int x, int y, const char *s, uint32_t argb) { draw(f, x, y, s, argb, false); }
void font_draw_key(VgaFrame *f, int x, int y, const char *s, uint32_t argb) { draw(f, x, y, s, argb, true); }

/* ---- font for the game's text engine ---- */
int font_code(uint32_t ch, bool bottom) {
    int i = own_index(ch, bottom);
    if (i >= 0 && g_code[i]) return g_code[i];
    uint32_t code = same_sign(ch);
    return code ? (int)code : ch == 0x2014 ? '-' : '?';
}
unsigned font_write(uint16_t seg) {             /* metrics 8 + 2 rows, no line gap: the line pitch and the base line of bottom-aligned text stay */
    if (!font_ready()) return 0;
    uint16_t at = 10, out = (uint16_t)(at + 2 * (g_last - FIRST + 1));
    wr8(seg, 0, FIRST); wr8(seg, 1, (uint8_t)g_last);
    wr16(seg, 2, 8); wr16(seg, 4, 2); wr16(seg, 6, 0); wr16(seg, 8, GAP);
    for (int i = 0; i < COUNT(g_glyphs); i++) {
        if (i >= BUILT_IN && !g_code[i - BUILT_IN]) continue;
        const Glyph *g = &g_glyphs[i];
        int blank = i < BUILT_IN && g->h;       /* the space has no rows and stays so */
        wr16(seg, at, out); at += 2;
        wr16(seg, out, (uint16_t)(g->h + blank)); wr16(seg, (uint16_t)(out + 2), g->w); wr16(seg, (uint16_t)(out + 4), g->w);
        out += 6;
        for (int y = -blank; y < g->h; y++) for (int x = 0; x < g->w; x++) wr8(seg, out++, y >= 0 && g->row[y] << x & 0x80000000u ? 0xFF : 0);
    }
    return out;
}
