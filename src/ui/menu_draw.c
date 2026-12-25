/* The look of the menus: everything is made of the player's own title, room and sprite pictures and the game's font. */
#include "menu.h"

enum { W = 320, H = 200, BORDER = 15, PAGE_BOTTOM = 174, TITLE_Y = 20 };
unsigned anim_frame(void) { return (unsigned)(cpu_now() / (ICOUNT_HZ / 12)); }

/* ---- pictures ---- */
static const Picture *art(const char *dat, int id, int list) {     /* NULL if the file or the picture is missing */
    static Picture p[4];                        /* the pixels stay valid, see art.c */
    static unsigned n;
    Picture *q = &p[n++ % 4];
    return picture_load(dat, id, list, q) ? q : NULL;
}
static void put(VgaFrame *f, int x, int y, uint32_t c) { if (c && x >= 0 && x < W && y >= 0 && y < H) f->px[y * W + x] = c; }
static void blit(VgaFrame *f, const Picture *p, int x, int y, int scale, bool mirror) {
    if (!p) return;
    for (int j = 0; j < p->h * scale; j++)
        for (int i = 0; i < p->w * scale; i++) put(f, x + (mirror ? p->w * scale - 1 - i : i), y + j, p->px[j / scale * p->w + i / scale]);
}
static uint32_t dimmed(uint32_t c, int percent) {
    return 0xFF000000u | (c >> 16 & 255) * percent / 100 << 16 | (c >> 8 & 255) * percent / 100 << 8 | (c & 255) * percent / 100;
}
void draw_dim(VgaFrame *f, int x0, int y0, int x1, int y1, int percent) {
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) f->px[y * W + x] = dimmed(f->px[y * W + x], percent);
}
static void clear(VgaFrame *f) { for (int i = 0; i < W * H; i++) f->px[i] = 0xFF000000u; }

/* ---- text ---- */
int draw_text(VgaFrame *f, int x, int y, int align, const char *s, uint32_t colour) {
    int widest = 0;
    for (char line[200]; *s; y += 10) {
        size_t n = strcspn(s, "\n"), m = n < sizeof line ? n : sizeof line - 1;
        memcpy(line, s, m);
        line[m] = 0;
        int w = font_width(line), left = align == LEFT ? x : align == RIGHT ? x - w : x - w / 2;
        font_draw(f, left + 1, y + 1, line, 0xFF000000u);
        font_draw(f, left, y, line, colour);
        if (w > widest) widest = w;
        s += n + (s[n] == '\n');
    }
    return widest;
}

/* ---- backgrounds ---- */
void draw_landscape(VgaFrame *f, int top) {
    enum { LEFT_COLUMN = 80, RIGHT_COLUMN = 240, BASE = 163, BASE_W = 8, BOTTOM = 172 };      /* inside the arch */
    clear(f);
    blit(f, art("TITLE.DAT", 51, 50), 0, 0, 1, false);
    for (int y = top; y < BOTTOM; y++) {
        int in = y >= BASE ? BASE_W : 0, percent = y < top + 12 ? 100 - (y - top + 1) * 5 : 40;
        draw_dim(f, LEFT_COLUMN + in, y, RIGHT_COLUMN - in, y + 1, percent);
    }
}
void draw_page(VgaFrame *f, const char *title, bool over_game) {
    const Picture *frame = art("TITLE.DAT", 41, 40);
    if (!over_game) { clear(f); blit(f, art("TITLE.DAT", 51, 50), 0, 0, 1, false); }
    draw_dim(f, 0, 0, W, H, 22);
    if (frame && frame->w == W && frame->h == H)
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            if (x < BORDER || x >= W - BORDER || y < BORDER || y >= PAGE_BOTTOM) f->px[y * W + x] = frame->px[y * W + x] | 0xFF000000u;
    int w = draw_text(f, W / 2, TITLE_Y, CENTRE, title, C_GOLD) / 2 + 9, length = W / 2 - BORDER - 10 - w < 60 ? W / 2 - BORDER - 10 - w : 60;
    for (int s = -1; s <= 1; s += 2)            /* a line with a diamond on both sides of the title */
        for (int i = 0; i < length; i++) {
            int x = W / 2 + s * (w + i);
            put(f, x, TITLE_Y + 3, i < 3 ? C_GOLD : i & 1 && i > length - 20 ? 0 : C_ORANGE);
            if (i == 1) { put(f, x, TITLE_Y + 2, C_GOLD); put(f, x, TITLE_Y + 4, C_GOLD); }
        }
}
/* The border of the story pages repeats every 16 pixels: corner 15, then 15 + 16 * k, then corner 15. The upper edge serves as the lower one, too. */
void draw_panel(VgaFrame *f, int columns, int rows, int *top) {
    const Picture *p = art("TITLE.DAT", 41, 40);
    int w = columns * 16 - 1 + 2 * BORDER, h = rows * 16 - 1 + 2 * BORDER, x0 = (W - w) / 2, y0 = (192 - h) / 2;
    draw_dim(f, 0, 0, W, H, 45);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int u = x < BORDER ? x : x >= w - BORDER ? W - w + x : BORDER + (x - BORDER) % 16;
            int dy = y < h - 1 - y ? y : h - 1 - y, v = dy < BORDER ? dy : BORDER + (y - BORDER) % 16;
            bool inside = u >= BORDER && u < W - BORDER && v >= BORDER;
            put(f, x0 + x, y0 + y, inside || !p || p->w != W || p->h != H ? 0xFF080410u : p->px[v * W + u] | 0xFF000000u);
        }
    *top = y0 + BORDER;
}

/* ---- the cursor: the sword that lies on the floor of level 1; it glitters there, too ---- */
void draw_swords(VgaFrame *f, int x, int y, int text_width, int room, Side side) {
    enum { GAP = 5 };
    unsigned t = anim_frame() % 40;
    const Picture *p = art("PRINCE.DAT", t < 2 ? 161 : 160, 150);
    if (!p) { draw_text(f, x - text_width / 2 - 6, y, RIGHT, "\xE2\x96\xBA", C_WHITE); return; }
    int gap = (room - text_width) / 2 - p->w;
    if (gap < 0) {                              /* no room for them: arrows */
        if (side & BEFORE) draw_text(f, x - text_width / 2 - GAP, y, RIGHT, "\xE2\x96\xBA", C_WHITE);
        if (side & AFTER) draw_text(f, x - text_width / 2 + text_width + GAP, y, LEFT, "\xE2\x97\x84", C_WHITE);
        return;
    }
    if (gap > GAP) gap = GAP;
    if (side & BEFORE) blit(f, p, x - text_width / 2 - gap - p->w, y - 3, 1, true);
    if (side & AFTER) blit(f, p, x - text_width / 2 + text_width + gap, y - 3, 1, false);
}

void draw_hit_points(VgaFrame *f, int x, int y, int count, int of) {
    for (int i = 0; i < of; i++) blit(f, art("KID.DAT", i < count ? 617 : 618, 400), x + i * 8, y, 1, false);
}

void draw_hourglass(VgaFrame *f, int x, int y) {
    const Picture *glass = art("PV.DAT", 953, 950);
    if (!glass) return;
    x -= glass->w; y -= glass->h;
    blit(f, art("PV.DAT", 960 + anim_frame() % 3, 950), x + 2 * 8, y + 2 * 16, 2, false);
    blit(f, glass, x, y, 2, false);
}
void draw_flame(VgaFrame *f, int x, int y) {
    const Picture *p = art("PRINCE.DAT", 151 + anim_frame() % 9, 150);
    if (p) blit(f, p, x - p->w, y + 14 - 2 * p->h, 2, false);           /* the nine pictures stand on the same line */
}
