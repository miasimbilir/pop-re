/* Title and story pages in the player's language, and the credit of the recompilation. The game shows them as pictures (TITLE.DAT 42-45, 52, 53), and their serif letters exist nowhere else. So the
 * letters are cut out of the player's own pictures at run time and set again; letters that do not occur there are derived from others or
 * drawn here. LARGE is the type of the pictures 42 and 43, SMALL that of the others. Rows are counted from the base line (0 = standing on it). */
#include "text.h"
#include "../host/host.h"
#include "../ui/run.h"

enum { LARGE, SMALL, MAX_ROWS = 40 };
typedef struct { int w, h, top; uint64_t row[MAX_ROWS]; } Shape;       /* bit 63 = left */
#define LEFT (1ull << 63)

/* Boxes around letters that touch no other letter: picture, x, y, width, height, top row */
typedef struct { uint8_t ch, pic, x, y, w, h; int8_t top; } Box;
static const Box LARGE_BOXES[] = {
    { '\'', 42, 147, 3, 3, 4, -10 }, { '.', 42, 85, 72, 3, 2, -1 }, { ':', 42, 109, 108, 3, 6, -5 }, { 'A', 42, 197, 23, 13, 11, -10 },
    { 'F', 42, 211, 23, 9, 11, -10 }, { 'G', 42, 71, 23, 13, 11, -10 }, { 'J', 42, 190, 23, 6, 14, -10 }, { 'L', 43, 74, 84, 10, 11, -10 },
    { 'O', 42, 98, 61, 14, 13, -12 }, { 'P', 43, 48, 42, 10, 11, -10 }, { 'R', 42, 243, 23, 11, 11, -10 }, { 'S', 42, 90, 3, 9, 11, -10 },
    { 'V', 42, 133, 23, 13, 11, -10 }, { 'a', 42, 124, 7, 10, 7, -6 }, { 'b', 42, 175, 3, 10, 11, -10 }, { 'c', 42, 215, 7, 8, 7, -6 },
    { 'd', 42, 117, 23, 10, 11, -10 }, { 'e', 42, 74, 7, 8, 7, -6 }, { 'f', 42, 191, 43, 6, 11, -10 }, { 'g', 42, 146, 127, 10, 12, -6 },
    { 'h', 42, 62, 3, 11, 11, -10 }, { 'i', 42, 147, 23, 5, 11, -10 }, { 'k', 43, 209, 84, 10, 11, -10 }, { 'l', 42, 111, 3, 5, 11, -10 },
    { 'm', 42, 34, 87, 17, 7, -6 }, { 'n', 42, 39, 7, 11, 7, -6 }, { 'o', 42, 163, 47, 9, 7, -6 }, { 'p', 43, 161, 46, 10, 11, -6 },
    { 'r', 42, 85, 27, 8, 7, -6 }, { 's', 42, 150, 7, 7, 7, -6 }, { 't', 42, 55, 4, 6, 10, -9 }, { 'u', 42, 99, 7, 11, 7, -6 },
    { 'v', 43, 144, 67, 9, 7, -6 }, { 'w', 42, 65, 47, 15, 7, -6 }, { 'y', 42, 23, 67, 9, 12, -6 }, { 'z', 42, 153, 27, 7, 7, -6 }, { 0 }
};
static const Box SMALL_BOXES[] = {
    { ',', 44, 220, 13, 2, 4, -1 }, { '-', 44, 233, 28, 4, 1, -3 }, { '.', 44, 163, 30, 2, 2, -1 }, { 'A', 44, 241, 125, 10, 9, -8 },
    { 'B', 45, 179, 20, 8, 9, -8 }, { 'C', 44, 156, 125, 8, 9, -8 }, { 'D', 45, 51, 128, 9, 9, -8 }, { 'E', 44, 165, 125, 7, 9, -8 },
    { 'F', 44, 189, 125, 7, 9, -8 }, { 'G', 45, 186, 0, 9, 9, -8 }, { 'H', 45, 180, 34, 10, 9, -8 }, { 'I', 44, 139, 125, 4, 9, -8 },
    { 'J', 44, 120, 6, 5, 11, -8 }, { 'L', 45, 204, 48, 7, 9, -8 }, { 'M', 45, 4, 88, 12, 9, -8 }, { 'N', 44, 148, 91, 11, 9, -8 },
    { 'O', 44, 179, 125, 9, 9, -8 }, { 'P', 44, 10, 57, 8, 9, -8 }, { 'R', 44, 129, 125, 9, 9, -8 }, { 'S', 44, 228, 125, 7, 9, -8 },
    { 'T', 44, 175, 23, 8, 9, -8 }, { 'a', 44, 94, 9, 7, 6, -5 }, { 'b', 44, 10, 74, 7, 9, -8 }, { 'c', 44, 156, 60, 6, 6, -5 },
    { 'd', 44, 188, 6, 7, 9, -8 }, { 'e', 44, 64, 9, 6, 6, -5 }, { 'f', 44, 133, 6, 5, 9, -8 }, { 'g', 44, 215, 26, 8, 10, -5 },
    { 'h', 44, 55, 6, 8, 9, -8 }, { 'i', 44, 166, 6, 4, 9, -8 }, { 'k', 44, 96, 91, 9, 9, -8 }, { 'l', 44, 161, 6, 4, 9, -8 },
    { 'm', 44, 213, 77, 12, 6, -5 }, { 'n', 44, 102, 9, 8, 6, -5 }, { 'o', 44, 63, 26, 6, 6, -5 }, { 'p', 44, 55, 26, 7, 10, -5 },
    { 'r', 44, 88, 9, 6, 6, -5 }, { 's', 44, 178, 9, 5, 6, -5 }, { 't', 44, 74, 7, 5, 8, -7 }, { 'u', 44, 207, 26, 8, 6, -5 },
    { 'v', 44, 31, 77, 8, 6, -5 }, { 'w', 44, 70, 26, 12, 6, -5 }, { 'y', 44, 79, 9, 8, 9, -5 }, { 0 }
};
/* The same letters in picture 45 of the releases 1.3 and 1.4 */
static const Box LATER_BOXES[] = {
    { 'B', 45, 138, 113, 8, 9, -8 }, { 'D', 45, 47, 131, 9, 9, -8 }, { 'G', 45, 182, 0, 9, 9, -8 }, { 'H', 45, 176, 32, 10, 9, -8 },
    { 'L', 45, 200, 46, 7, 9, -8 }, { 'M', 45, 0, 95, 12, 9, -8 }, { 0 }
};
/* Own drawings: letters, and marks (codes below 20h). Those up to TAIL are put under a letter, the others over it. */
enum { CEDILLA = 1, TAIL, DOTS, BREVE, DOT, ACUTE, GRAVE, CIRCUMFLEX, TILDE };
static const struct { uint8_t type, ch; int8_t top; const char *rows; } DRAWN[] = {
    { LARGE, ',', -1, "### ### .## ##." }, { LARGE, ';', -5, "### ### ... ... ### ### .## ##." },
    { LARGE, 'B', -10, "#########.. .###...###. .###...###. .###...###. .###..###.. .#######... .###..####. .###....### .###....### .###...###. #########.." },
    { SMALL, '\'', -8, "## ## .# #." }, { SMALL, ':', -5, "## ## .. .. ## ##" }, { SMALL, ';', -5, "## ## .. .. ## ## .# #." },
    { SMALL, 'z', -5, "###### #...## ...##. ..##.. ##...# ######" },
    { SMALL, 'U', -8, "####..### .##....#. .##....#. .##....#. .##....#. .##....#. .##....#. .##...##. ..####..." },
    { SMALL, 'Y', -8, "####..### .##....#. ..##..#.. ..##..#.. ...###... ...##.... ...##.... ...##.... ..####..." },
    { LARGE, DOTS, 0, "##...## ##...##" }, { LARGE, BREVE, 0, "#....# .####." }, { LARGE, CEDILLA, 1, ".##. ..## ###." },
    { SMALL, DOTS, 0, "##.## ##.##" }, { SMALL, BREVE, 0, "#...# .###." }, { SMALL, CEDILLA, 1, ".## ##." }, { SMALL, DOT, 0, "##" },
    { LARGE, ACUTE, 0, "..### .###. ##..." }, { LARGE, GRAVE, 0, "###.. .###. ...##" }, { LARGE, CIRCUMFLEX, 0, "..#.. .###. ##.##" },
    { LARGE, TILDE, 0, ".###..# #..###." }, { LARGE, TAIL, 1, "....###...... ......#######" },
    { SMALL, ACUTE, 0, "..## .##." }, { SMALL, GRAVE, 0, "##.. .##." }, { SMALL, CIRCUMFLEX, 0, ".##. #..#" },
    { SMALL, TILDE, 0, ".##..# #..##." }, { SMALL, TAIL, 1, "..##.. ...###" },
    { LARGE, '-', -4, "##### #####" },
    { LARGE, 'M', -10, "####.......#### .####.....####. .####.....####. .#.###...#.###. .#.###...#.###. .#..###.#..###. .#..###.#..###. .#...###...###. .#...###...###. .#....#....###. ###...#...#####" },
    { LARGE, 'N', -10, "####......### .####......#. .#####.....#. .#.####....#. .#..####...#. .#...####..#. .#....####.#. .#.....#####. .#......####. .#.......###. ###.......##." },
    { LARGE, 'T', -10, "########### #...###...# ....###.... ....###.... ....###.... ....###.... ....###.... ....###.... ....###.... ....###.... ...#####..." },
    { LARGE, 'U', -10, "#####...### .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###....##. ..######..." },
    { LARGE, 'Z', -10, "########## ##.....### #.....###. .....####. ....####.. ...####... ..####.... .####..... .###.....# ###.....## ##########" },
    { LARGE, 0xDF, -10, "..######.. .###..###. .###..###. .###..##.. ####.##... .###..##.. .###..###. .###...### .###...### .###.#.### ####.####." },
    { SMALL, 'V', -8, "####...### .##.....#. .##.....#. ..##...#.. ..##...#.. ...##.#... ...##.#... ....##.... ....##...." },
    { SMALL, 'Z', -8, "######## #....### .....##. ....##.. ...##... ..##.... .##..... ###....# ########" },
    { SMALL, 0xDF, -8, "..###.. .##.##. .##.##. ###.#.. .##.##. .##..## .##..## .##..## ###.##." },
    /* not in today's texts */
    { LARGE, 'D', -10, "#########... .###...###.. .###....###. .###....#### .###....#### .###....#### .###....#### .###....#### .###....###. .###...###.. #########..." },
    { LARGE, 'H', -10, "#####...##### .###.....###. .###.....###. .###.....###. .###.....###. .###########. .###.....###. .###.....###. .###.....###. .###.....###. #####...#####" },
    { LARGE, 'I', -10, "##### .###. .###. .###. .###. .###. .###. .###. .###. .###. #####" },
    { LARGE, 'K', -10, "#####..####. .###....##.. .###...##... .###..##.... .###.##..... .######..... .###.###.... .###..###... .###...###.. .###....###. #####..#####" },
    { LARGE, 'W', -10, "#####..#####..### .###....###....#. .###....###....#. ..###..####...#.. ..###..#.###..#.. ..###..#.###..#.. ...###.#..###.#.. ...####...####... ...####...####... ....###....###... ....###....###..." },
    { LARGE, 'X', -10, "#####...### .###.....#. ..###...#.. ..####.#... ...####.... ....###.... ....####... ...#.####.. ..#...###.. .#.....###. ###...#####" },
    { LARGE, 'Y', -10, "#####....### .###......#. ..###....#.. ..###....#.. ...###..#... ....####.... ....###..... ....###..... ....###..... ....###..... ...#####...." },
    { LARGE, 'x', -6, "#####.### .###...#. ..###.#.. ...###... ..#.###.. .#...###. ###.#####" },
    { SMALL, 'K', -8, "####..###. .##...#... .##..#.... .##.##.... .#####.... .##.##.... .##..##... .##...##.. ####..####" },
    { SMALL, 'W', -8, "####..###..### .##....##...#. .##....##...#. ..##..###..#.. ..##..#.##.#.. ..##..#.##.#.. ...###...##... ...##....##... ...##....##..." },
    { SMALL, 'X', -8, "####..### .##....#. ..##..#.. ...###... ...###... ...###... ..#..##.. .#....##. ###..####" },
    { SMALL, 'x', -5, "####.### .##...#. ..##.#.. ..#.##.. .#...##. ###.####" },
};
/* Letters made of rows of other letters: rows first..last of the letter 'from' (counted from the base line), moved right by dx */
enum { MIRRORED = -1 };
static const struct { uint8_t type; uint16_t ch; uint8_t from; int8_t first, last, dx; } PARTS[] = {
    { LARGE, 'E', 'F', -10, -2, 0 }, { LARGE, 'E', 'L', -1, 0, 0 },
    { LARGE, 'j', 'i', -10, -1, 1 }, { LARGE, 'j', 'J', 0, 3, 0 }, { SMALL, 'j', 'i', -8, -1, 1 }, { SMALL, 'j', 'J', 0, 2, 0 },
    { LARGE, 'q', 'p', -6, 4, MIRRORED }, { SMALL, 'q', 'p', -5, 4, MIRRORED },
    { LARGE, 0x153, 'o', -6, 0, 0 }, { LARGE, 0x153, 'e', -6, 0, 6 }, { SMALL, 0x153, 'o', -5, 0, 0 }, { SMALL, 0x153, 'e', -5, 0, 4 },
};
/* Letters with a mark; the base can be the i without its dot */
static const struct { uint16_t ch, base; uint8_t mark; } MARKED[] = {
    { 0xC7, 'C', CEDILLA }, { 0xE7, 'c', CEDILLA }, { 0x15E, 'S', CEDILLA }, { 0x15F, 's', CEDILLA }, { 0x11F, 'g', BREVE }, { 0x130, 'I', DOT },
    { 0xD6, 'O', DOTS }, { 0xF6, 'o', DOTS }, { 0xDC, 'U', DOTS }, { 0xFC, 'u', DOTS },
    { 0xE1, 'a', ACUTE }, { 0xE0, 'a', GRAVE }, { 0xE2, 'a', CIRCUMFLEX }, { 0xE3, 'a', TILDE }, { 0xE4, 'a', DOTS },
    { 0xE9, 'e', ACUTE }, { 0xE8, 'e', GRAVE }, { 0xEA, 'e', CIRCUMFLEX }, { 0xEB, 'e', DOTS },
    { 0xED, 0x131, ACUTE }, { 0xEC, 0x131, GRAVE }, { 0xEE, 0x131, CIRCUMFLEX }, { 0xEF, 0x131, DOTS },
    { 0xF3, 'o', ACUTE }, { 0xF2, 'o', GRAVE }, { 0xF4, 'o', CIRCUMFLEX }, { 0xF5, 'o', TILDE }, { 0xF1, 'n', TILDE },
    { 0xFA, 'u', ACUTE }, { 0xF9, 'u', GRAVE }, { 0xFB, 'u', CIRCUMFLEX },
    { 0xC1, 'A', ACUTE }, { 0xC0, 'A', GRAVE }, { 0xC2, 'A', CIRCUMFLEX }, { 0xC3, 'A', TILDE }, { 0xC4, 'A', DOTS },
    { 0xC9, 'E', ACUTE }, { 0xC8, 'E', GRAVE }, { 0xCA, 'E', CIRCUMFLEX }, { 0xCB, 'E', DOTS },
    { 0xCD, 'I', ACUTE }, { 0xCC, 'I', GRAVE }, { 0xCE, 'I', CIRCUMFLEX }, { 0xCF, 'I', DOTS },
    { 0xD3, 'O', ACUTE }, { 0xD2, 'O', GRAVE }, { 0xD4, 'O', CIRCUMFLEX }, { 0xD5, 'O', TILDE }, { 0xD1, 'N', TILDE },
    { 0xDA, 'U', ACUTE }, { 0xD9, 'U', GRAVE }, { 0xDB, 'U', CIRCUMFLEX }, { 'Q', 'O', TAIL },
};
/* Large initials that the pictures do not have, drawn for this project with a simulated broad nib like the original ones; bit 0 = right */
static const struct { char ch; uint8_t w, h; uint64_t row[MAX_ROWS]; } INITIALS[] = {
    { 'S', 26, 34, {
        0xFC0, 0x1FFF0, 0x1FFFF8, 0x7FE3FC, 0xFF007E, 0x1FE001E, 0x3FE000F, 0x3FC0007, 0x3FC0007, 0x3FC0000, 0x3FE0000, 0x3FF0000,
        0x1FFC000, 0x1FFF000, 0xFFFC00, 0x7FFF80, 0x1FFFE0, 0x7FFF0, 0xFFFC, 0x3FFE, 0xFFE, 0x3FF, 0x1FF, 0x1FF, 0x30000FF, 0x38000FF,
        0x3C000FF, 0x1C001FF, 0x1F003FE, 0x1F807FC, 0xFFCFF8, 0x7FFFE0, 0x3FFE00, 0x7C000 } },
    { 'Z', 33, 32, {
        0x3FFFFFF8, 0x3FFFFFFC, 0xFFFFFFF8, 0xF8001FF8, 0x1F0003FF0, 0x1F0007FE0, 0x1F0007FE0, 0x1E000FFC0, 0x1E001FF80, 0x18003FF80,
        0x3FF00, 0x7FE00, 0xFFC00, 0x1FF800, 0x1FF800, 0x3FF000, 0x7FE000, 0xFFC000, 0x1FF8000, 0x1FF8000, 0x3FF0000, 0x7FE0002, 0xFFC001F,
        0x1FF8001F, 0x1FF8001F, 0x3FF0001F, 0x7FE0003E, 0xFFC0003E, 0xFFFFFFFC, 0x1FFFFFFFC, 0xFFFFFFF0, 0x7FF00 } },
};
#define EACH(i, table) for (int i = 0; i < (int)(sizeof (table) / sizeof *(table)); i++)

/* The pictures 42 to 45 exist in two editions: releases 1.0 and 1.1, releases 1.3 and 1.4 (one full stop less on 43, other names on 45). */
enum { UNKNOWN = -1, FIRST, LATER, EDITIONS };
static int edition(void);

/* ---- letters ---- */
static bool source(int id, Picture *p) { return picture_load("TITLE.DAT", id, 40, p); }

static bool cut(int pic, int x, int y, int w, int h, Shape *s) {
    Picture p;
    if (!source(pic, &p) || x + w > p.w || y + h > p.h) return false;
    *s = (Shape){ .w = w, .h = h };
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) if (p.px[(y + j) * p.w + x + i]) s->row[j] |= LEFT >> i;
    return true;
}
static bool drawn(int type, int ch, Shape *s) {
    EACH(k, DRAWN) if (DRAWN[k].type == type && DRAWN[k].ch == ch) {
        const char *p = DRAWN[k].rows;
        *s = (Shape){ .w = (int)strcspn(p, " "), .top = DRAWN[k].top };
        s->w = s->w ? s->w : (int)strlen(p);
        for (; *p; s->h++, p += *p == ' ') for (int i = 0; *p && *p != ' '; i++, p++) if (*p == '#') s->row[s->h] |= LEFT >> i;
        return true;
    }
    return false;
}
static bool letter(int type, uint32_t ch, Shape *s) {
    if (ch == 0x131) {                                          /* i without its dot */
        if (!letter(type, 'i', s)) return false;
        int skip = (type == LARGE ? -6 : -5) - s->top;
        memmove(s->row, s->row + skip, (size_t)(s->h -= skip) * sizeof *s->row);
        s->top += skip;
        return true;
    }
    if (type == LARGE && ch == 'C') {                           /* the upper half of G and its reflection */
        if (!letter(type, 'G', s)) return false;
        for (int j = 6; j < 11; j++) s->row[j] = s->row[10 - j];
        return true;
    }
    int parts = 0;
    EACH(k, PARTS) if (PARTS[k].type == type && PARTS[k].ch == ch) {
        Shape m;
        if (!letter(type, PARTS[k].from, &m)) return false;
        if (!parts++) *s = (Shape){ .top = m.top };             /* the first part is the highest one */
        s->h = PARTS[k].last + 1 - s->top;
        for (int y = PARTS[k].first; y <= PARTS[k].last; y++) for (int x = 0; x < m.w; x++) if (m.row[y - m.top] << x & LEFT) {
            int to = PARTS[k].dx == MIRRORED ? m.w - 1 - x : x + PARTS[k].dx;
            s->row[y - s->top] |= LEFT >> to;
            if (to >= s->w) s->w = to + 1;
        }
    }
    if (parts) return true;
    EACH(k, MARKED) if (MARKED[k].ch == ch) {
        Shape m;
        if (!letter(type, MARKED[k].base, s) || !drawn(type, MARKED[k].mark, &m)) return false;
        int wider = SDL_max(m.w - s->w, 0), up = 0;             /* a narrow letter becomes as wide as its mark */
        for (int j = 0; j < s->h; j++) s->row[j] >>= wider / 2;
        s->w += wider;
        int shift = (s->w - m.w) / 2;
        if (MARKED[k].mark > TAIL) {                            /* above: one free row, then the mark */
            up = m.h + 1;
            memmove(s->row + up, s->row, (size_t)s->h * sizeof *s->row);
            memset(s->row, 0, (size_t)up * sizeof *s->row);
            s->top -= up; s->h += up;
        } else s->h = 1 - s->top + m.h;
        if (MARKED[k].mark == BREVE) shift = 1;                 /* g leans to the left */
        for (int j = 0; j < m.h; j++) s->row[up ? j : 1 - s->top + j] |= m.row[j] >> shift;
        return true;
    }
    const Box *b = type == LARGE ? LARGE_BOXES : SMALL_BOXES;
    while (b->ch && b->ch != ch) b++;
    if (b->pic == 45 && edition() == LATER) for (b = LATER_BOXES; b->ch && b->ch != ch;) b++;
    if (b->ch) { bool ok = cut(b->pic, b->x, b->y, b->w, b->h, s); s->top = b->top; return ok; }
    return ch > ' ' && drawn(type, (int)ch, s);
}

/* ---- setting ---- */
typedef struct { uint8_t *px; int w, h; bool bad; } Page;       /* 1 = letter */

static void draw(Page *p, const Shape *s, int x, int y) {
    for (int j = 0; j < s->h; j++) for (int i = 0; i < s->w; i++) if (s->row[j] << i & LEFT) {
        if (x + i < 0 || x + i >= p->w || y + j < 0 || y + j >= p->h) p->bad = true; else p->px[(y + j) * p->w + x + i] = 1;
    }
}
/* Draws the text up to 'end' with its base line at y, or only measures it (page NULL). Returns the width. */
static int line(Page *p, int type, int x, int y, const char *s, const char *end) {
    int left = x;
    Shape g;
    while (s < end) {
        uint32_t ch = utf8_next(&s);
        if (ch == ' ') { x += type == LARGE ? 7 : 5; continue; }
        if (ch == 0x2026) {                                     /* ellipsis: three wide-set dots as in the originals */
            for (int i = 0; i < 3 && letter(type, '.', &g); i++, x += g.w + (type == LARGE ? 7 : 3)) if (p) draw(p, &g, x, y + g.top);
            x -= type == LARGE ? 6 : 2;
            continue;
        }
        if (!letter(type, ch, &g)) { if (p) { p->bad = true; log_msg("story: no letter U+%04X", ch); } continue; }
        if (p) draw(p, &g, x, y + g.top);
        x += g.w + 1;
    }
    return x - left - 1;
}
#define LINE(p, type, x, y, s) line(p, type, x, y, s, (s) + strlen(s))
/* The base line y, or a higher one if the text (small type) has letters that hang out of a page h rows high */
static int fitting(const char *s, int y, int h) {
    int low = 0;
    Shape g;
    for (uint32_t ch; (ch = utf8_next(&s));) if (ch != ' ' && letter(SMALL, ch, &g)) low = SDL_max(low, g.top + g.h - 1);
    return SDL_min(y, h - 1 - low);
}

/* Large initial of a page; bottom left corner at (x, y), lower if there is no room above. Returns its width, 0 = no such initial. */
static int initial(Page *p, uint32_t ch, int x, int y) {
    Shape s;
    bool ok = false;
    if (ch == 'm') ok = cut(43, 13, 2, 52, 30, &s);
    else if (ch == 't') ok = cut(44, 12, 9, 37, 37, &s);
    else if (ch == 'I') ok = cut(42, 13, 4, 15, 31, &s);
    EACH(k, INITIALS) if (INITIALS[k].ch == (int)ch) {
        s = (Shape){ .w = INITIALS[k].w, .h = INITIALS[k].h };
        for (int j = 0; j < s.h; j++) s.row[j] = INITIALS[k].row[j] << (64 - s.w);
        ok = true;
    }
    if (ok) draw(p, &s, x, SDL_max(y + 1 - s.h, 0));
    return ok ? s.w : 0;
}

typedef struct { int id; const char *key; int type, base, pitch, lines, beside, below, narrow, ix, iy; } Story;
static const Story STORIES[] = {        /* first base line, pitch, lines; text x beside (at most) and below the initial, lines beside it; the initial's corner */
    { 42, GAME_KEY("story_absence"), LARGE, 13, 20, 7, 39, 16, 2, 8, 34 },
    { 43, GAME_KEY("story_marry"),   LARGE, 10, 21, 7, 73, 15, 2, 13, 31 },
    { 44, GAME_KEY("story_ending"),  SMALL, 14, 17, 8, 55, 10, 3, 12, 45 },
};
/* The credits page of each edition: right end of the labels, left end of the names' column and of most names, base line of a last row that names
 * the recompilation. Its rows: base line, base line when there is that last row, key of the label (none: another name of the same row) */
static const struct { uint8_t label_end, names, name, last; struct { uint8_t base, moved; const char *key; } row[9]; } CREDITS[EDITIONS] = {
    { 126, 134, 142, 134, {
        { 8, 8, GAME_KEY("credit_program") }, { 28, 25, GAME_KEY("credit_graphics") }, { 42, 37 }, { 56, 49 }, { 76, 66, GAME_KEY("credit_sound") },
        { 96, 83, GAME_KEY("credit_music") }, { 116, 100, GAME_KEY("credit_producer") }, { 136, 117, GAME_KEY("credit_director") } } },
    { 122, 130, 138, 138, {
        { 8, 8, GAME_KEY("credit_program") }, { 26, 24, GAME_KEY("credit_graphics") }, { 40, 36 }, { 54, 48 }, { 72, 64, GAME_KEY("credit_sound") }, { 86, 77 },
        { 103, 92, GAME_KEY("credit_music") }, { 121, 107, GAME_KEY("credit_producer") }, { 139, 122, GAME_KEY("credit_director") } } },
};

static const char *end_of_word(const char *s) {                 /* a sign behind a space (French " :", German " ...") stays with its word */
    for (;; s++) {
        s += strcspn(s, " \n");
        if (*s != ' ' || !(s[1] && (strchr(":;!?", s[1]) || !strncmp(s + 1, "\xE2\x80\xA6", 3)))) return s;
    }
}
static void set_story(Page *p, const Story *st, const char *s) {
    enum { GAP = 6 };                                           /* behind an initial that is narrower than the original one */
    int width = initial(p, utf8_next(&s), st->ix, st->iy), beside = SDL_min(st->beside, st->ix + width + GAP);
    if (!width) p->bad = true;
    for (int n = 0; *s; n++) {
        int x = n < st->narrow ? beside : st->below;
        const char *end = s, *next = s;
        for (const char *w = s;; w++) {                         /* as many words as fit */
            w = end_of_word(w);
            if (end > s && x + line(NULL, st->type, 0, 0, s, w) > p->w) break;
            end = w; next = *w ? w + 1 : w;
            if (*w != ' ') break;
        }
        if (n == st->lines) { p->bad = true; break; }
        line(p, st->type, x, st->base + n * st->pitch, s, end);
        s = next;
    }
}
/* The names stay as they are in the original picture, and so do labels without a translation. */
static bool set_credits(Page *p) {
    enum { ABOVE = 8, BELOW = 4 };
    bool ours = ui_on();
    int e = edition(), label_end = CREDITS[e].label_end, last = CREDITS[e].last;
    Picture old;
    if (!source(45, &old) || old.w != p->w || old.h != p->h) return false;
    EACH(k, CREDITS[e].row) if (CREDITS[e].row[k].base) {
        const char *key = CREDITS[e].row[k].key, *s = key ? game_text(key) : NULL;
        int from = CREDITS[e].row[k].base, to = fitting(s ? s : "", ours ? CREDITS[e].row[k].moved : from, p->h);
        for (int j = -ABOVE; j <= BELOW && from + j < p->h; j++)
            for (int x = s ? CREDITS[e].names : 0; x < p->w; x++) if (old.px[(from + j) * p->w + x]) p->px[(to + j) * p->w + x] = 1;
        if (s) LINE(p, SMALL, label_end - LINE(NULL, SMALL, 0, 0, s), to, s);
    }
    if (!ours) return true;
    LINE(p, SMALL, label_end - LINE(NULL, SMALL, 0, 0, "Recomp"), last, "Recomp");
    LINE(p, SMALL, CREDITS[e].name, last, "MiAsimBilir");
    return true;
}
/* 52 and 53 are cut-outs of the title picture with white letters in a black outline. The game is showing the plain title picture at this
 * moment, so the background comes from the screen. */
static bool set_title(int id, const char *s, uint8_t *px, int w, int h) {
    enum { WHITE = 0xCF, BLACK = 0, SCREEN_X = 96 };
    int keep = id == 52 ? 32 : 0, base = id == 52 ? fitting(s, 43, h) : 11;    /* 52 has the publisher's logo above */
    const uint8_t *screen = M + 0xA0000 + (id == 52 ? 106 : 122) * 320 + SCREEN_X;
    uint8_t text[128 * 47] = { 0 };
    Page p = { text, w, h };
    if (w * h > (int)sizeof text) return false;
    for (int y = keep; y < h; y++) if (px[y * w] != screen[y * 320]) { log_msg("story: title picture %d is not on its background", id); return false; }
    for (; *s; base += 14) {
        const char *end = s + strcspn(s, "\n");
        line(&p, SMALL, (w - line(NULL, SMALL, 0, 0, s, end)) / 2, base, s, end);
        s = *end ? end + 1 : end;
    }
    if (p.bad) log_msg("story: title %d does not fit", id);
    for (int y = keep; y < h; y++) for (int x = 0; x < w; x++) {
        bool near_letter = false;
        for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++)
            if (x + i >= 0 && x + i < w && y + j >= 0 && y + j < h) near_letter |= text[(y + j) * w + x + i];
        px[y * w + x] = text[y * w + x] ? WHITE : near_letter ? BLACK : screen[y * 320 + x];
    }
    return true;
}

/* The boxes above belong to these pictures; another version of the game has others. */
static int edition(void) {
    static const uint32_t CRC[EDITIONS][4] = { { 0xEE53E3F7, 0xC95AE430, 0x1D3A94A3, 0xF766642E }, { 0xEE53E3F7, 0x3C74AFCA, 0x1D3A94A3, 0x5B9F51BD } };
    static bool asked;
    static int found = UNKNOWN;
    if (asked) return found;
    asked = true;
    uint32_t crc[4];
    for (int i = 0; i < 4; i++) {
        Picture p;
        crc[i] = source(42 + i, &p) ? crc32_update(0, p.px, (size_t)p.w * p.h * 4) : 0;
    }
    EACH(k, CRC) if (!memcmp(crc, CRC[k], sizeof crc)) found = k;
    if (found == UNKNOWN) log_msg("story: the pictures 42 to 45 have the checksums %08X %08X %08X %08X, the pages stay as they are", crc[0], crc[1], crc[2], crc[3]);
    return found;
}
bool story_picture(int id, uint8_t *px, int w, int h) {
    const Story *story = NULL;
    const char *s = NULL;
    bool credits = id == 45 && ui_on();
    EACH(k, STORIES) if (STORIES[k].id == id) { story = &STORIES[k]; s = game_text(story->key); }
    if (id == 45) EACH(k, CREDITS[FIRST].row) credits |= CREDITS[FIRST].row[k].key && game_text(CREDITS[FIRST].row[k].key);
    if (id == 52 || id == 53) s = game_text(id == 52 ? GAME_KEY("title_presents") : GAME_KEY("title_game"));
    if ((!s && !credits) || edition() == UNKNOWN) return false;
    if (s && !story) return set_title(id, s, px, w, h);
    Page p = { SDL_calloc(1, (size_t)w * h), w, h };
    if (!p.px || (!story && !set_credits(&p))) { SDL_free(p.px); return false; }
    if (story) set_story(&p, story, s);
    if (p.bad) log_msg("story: page %d is not complete, see the letters and the length of its text", id);
    for (int i = 0; i < w * h; i++) px[i] = p.px[i] ? 0xFF : 0;
    SDL_free(p.px);
    return true;
}
