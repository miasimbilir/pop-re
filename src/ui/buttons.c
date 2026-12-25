/* Pictures of keys and gamepad buttons in the colours of the game's own frames, 9 pixels high: one line of text, whose capitals start one
 * pixel below their top. All of it is drawn here, except for the names on the key caps, which are in the game's font. */
#include "../host/host.h"
#include "menu.h"

enum { W = 320, H = 200, SIZE = 9, GAP = 2, SIGN_X = 2, SPACE_W = 17, MENU_W = 11, WHITE = 0xF2F2F2, CREAM = 0xE2C271, INK = 0x100818, GREY = 0xC4BECC, PLASTIC = 0x2A2436 };

static const struct { char name; const char *rows; } SIGNS[] = {
    { 'A', ".###. #...# ##### #...# #...#" }, { 'B', "####. #...# ####. #...# ####." }, { 'X', "#...# .#.#. ..#.. .#.#. #...#" }, { 'Y', "#...# .#.#. ..#.. ..#.. ..#.." },
    { 'o', ".###. #...# #...# #...# .###." }, { 's', "##### #...# #...# #...# #####" }, { 't', "..#.. .#.#. .#.#. #...# #####" }, { '+', "..#.. ..#.. ##### ..#.. ..#.." },
    { '^', "....... ...#... ..###.. .#####. #######" }, { 'v', "....... ....... ####### .#####. ..###.. ...#..." },
    { '<', "....#.. ...##.. ..###.. .####.. ..###.. ...##.. ....#.." }, { '>', "..#.... ..##... ..###.. ..####. ..###.. ..##... ..#...." },
    { '_', "....... ....... ....... #.......# #########" },                /* the space bar */
    { 'l', "#.. #.. #.. #.. ###" }, { 'r', "##. #.# ##. #.# #.#" }, { 'b', "##. #.# ##. #.# ##." }, { '1', ".#. ##. .#. .#. ###" },  /* small ones for the shoulders */
};
/* the four round buttons by their place: south, east, west, north */
typedef struct { char sign; uint32_t fill, ink; } Face;
static const Face FACES[][4] = {
    [PAD_XBOX]        = { { 'A', 0x2C8A28, WHITE }, { 'B', 0xB81400, WHITE }, { 'X', 0x2848B8, WHITE }, { 'Y', 0xE2A100, INK } },
    [PAD_PLAYSTATION] = { { 'X', PLASTIC, 0x8CB4F0 }, { 'o', PLASTIC, 0xF06050 }, { 's', PLASTIC, 0xF0A0D0 }, { 't', PLASTIC, 0x60D8A0 } },
    [PAD_NINTENDO]    = { { 'B', GREY, INK }, { 'A', GREY, INK }, { 'Y', GREY, INK }, { 'X', GREY, INK } },
};
static const char PLACES[] = "SEWN";
static const uint8_t CORNER[SIZE] = { 2, 1, 0, 0, 0, 0, 0, 1, 2 };          /* pixels missing at both ends of a row */

static void put(VgaFrame *f, int x, int y, uint32_t c) { if (x >= 0 && x < W && y >= 0 && y < H) f->px[y * W + x] = 0xFF000000u | c; }
static uint32_t mix(uint32_t a, uint32_t b, int percent) {      /* this much of b */
    uint32_t v = 0;
    for (int s = 16; s >= 0; s -= 8) v = v << 8 | ((a >> s & 255) * (100 - percent) + (b >> s & 255) * percent) / 100;
    return v;
}
static void sign(VgaFrame *f, int x, int y, char name, uint32_t ink) {
    size_t n = 0;
    while (SIGNS[n].name != name) n++;
    int i = x;
    for (const char *p = SIGNS[n].rows; *p; p++) {
        if (*p == '#') put(f, i, y, ink);
        i++;
        if (*p == ' ') { i = x; y++; }
    }
}

/* ---- keys ---- */
static bool is_sign(const char *name, size_t n) { return n == 1 && strchr("<>^v_", *name); }
static int cap(VgaFrame *f, int x, int y, const char *name, size_t n) {
    char text[40];
    SDL_strlcpy(text, name, SDL_min(n + 1, sizeof text));
    int w = !is_sign(text, n) ? font_width(text) + 6 : *text == '_' ? SPACE_W : SIZE + 2;
    if (!f) return w;
    int above = 0, below = strpbrk(text, "gjpq") != NULL, h;        /* a row more for accents and for tails; the lines of the controls page are 11 apart */
    for (const char *p = text; *p; p++) above |= (*p & 0x80) != 0;
    y -= above; h = above + SIZE + below;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        bool side = i == 0 || i == w - 1, edge = j == 0 || j == h - 1;
        if (!side || !edge) put(f, x + i, y + j, j == 0 ? mix(CREAM, WHITE, 40) : side || edge ? mix(CREAM, 0, 50) : CREAM);
    }
    if (is_sign(text, n)) sign(f, x + (*text == '_' ? 2 * SIGN_X : SIGN_X), y + 1, *text, INK);
    else font_draw_key(f, x + 3, y + above + 1, text, 0xFF000000u | INK);
    return w;
}
int draw_keys(VgaFrame *f, int x, int y, const char *names) {
    static const char plus[] = " + ";
    for (int left = x;; x += GAP) {
        const char *end = strstr(names, plus);
        x += cap(f, x, y, names, end ? (size_t)(end - names) : strlen(names));
        if (!end) return x - left;
        names = end + sizeof plus - 1;
    }
}

/* ---- buttons ---- */
static void face(VgaFrame *f, int x, int y, Face b) {       /* round: light above, a dark edge below */
    for (int j = 0; j < SIZE; j++) for (int i = CORNER[j]; i < SIZE - CORNER[j]; i++) {
        bool rim = j == 0 || j == SIZE - 1 || (CORNER[j] && (i == 1 || i == SIZE - 2));
        put(f, x + i, y + j, !rim ? b.fill : j < SIZE / 2 ? mix(b.fill, WHITE, 40) : mix(b.fill, 0, 45));
    }
    sign(f, x + SIGN_X, y + SIGN_X, b.sign, b.ink);
}
static uint32_t cream(int row) { return row == 0 ? mix(CREAM, WHITE, 40) : row == SIZE - 1 ? mix(CREAM, 0, 50) : CREAM; }
static int shoulder(VgaFrame *f, int x, int y, const char *letters) {       /* the outer upper corner is round */
    int n = (int)strlen(letters), w = n * 4 + 3;
    bool left = *letters == 'l';
    if (!f) return w;
    for (int j = 0; j < SIZE; j++) for (int i = 0; i < w; i++) {
        int outer = left ? i : w - 1 - i;
        if ((j < 2 && outer < 2 - j) || (j == SIZE - 1 && (i == 0 || i == w - 1))) continue;
        put(f, x + i, y + j, cream(j));
    }
    for (int k = 0; k < n; k++) sign(f, x + SIGN_X + 4 * k, y + SIGN_X, letters[k], INK);
    return w;
}
static void d_pad(VgaFrame *f, int x, int y, bool upright) {
    enum { FROM = 3, TO = 5 };                  /* the arms */
    for (int j = 0; j < SIZE; j++) for (int i = 0; i < SIZE; i++) {
        bool flat = j >= FROM && j <= TO, high = i >= FROM && i <= TO;
        if (!flat && !high) continue;
        uint32_t c = flat != high && high == upright ? 0xFFC020 : mix(CREAM, 0x3C325A, 55);
        put(f, x + i, y + j, (!high && j == TO) || j == SIZE - 1 ? mix(c, 0, 40) : c);
    }
}
static void menu_button(VgaFrame *f, int x, int y) {        /* Menu, Options, Start: three lines */
    for (int j = 0; j < SIZE; j++) for (int i = CORNER[j]; i < MENU_W - CORNER[j]; i++)
        put(f, x + i, y + j, j % 2 == 0 && j && j < SIZE - 1 && i >= 3 && i < MENU_W - 3 ? INK : cream(j));
}
int draw_pad(VgaFrame *f, int x, int y, const char *names) {
    static const char *const shoulders[][2] = { [PAD_XBOX] = { "lb", "rb" }, [PAD_PLAYSTATION] = { "l1", "r1" }, [PAD_NINTENDO] = { "l", "r" } };
    PadStyle style = input_pad();
    int left = x;
    if (style == PAD_NONE) return 0;
    for (const char *place; *names; names++, x += GAP) {
        if ((place = strchr(PLACES, *names))) {
            if (f) face(f, x, y, FACES[style][place - PLACES]);
            x += SIZE;
        } else if (*names == 'L' || *names == 'R') x += shoulder(f, x, y, shoulders[style][*names == 'R']);
        else if (*names != 'M') { if (f) d_pad(f, x, y, *names == '|'); x += SIZE; }
        else if (style == PAD_NINTENDO) { if (f) face(f, x, y, (Face){ '+', GREY, INK }); x += SIZE; }
        else { if (f) menu_button(f, x, y); x += MENU_W; }
    }
    return x - GAP - left;
}

void draw_hints(VgaFrame *f, int y, int room, const Hint *h, int n) {
    enum { MIDDLE = W / 2, TEXT = 4, GAP_MIN = 7, GAP_MAX = 16 };
    bool pad = input_by_pad();
    int all = 0, count = 0;
    for (; count < n; count++) {                /* the last ones are left out if they do not fit */
        int w = (pad ? draw_pad(NULL, 0, 0, h[count].pad) : draw_keys(NULL, 0, 0, h[count].keys)) + TEXT + font_width(h[count].text);
        if (count && all + w + GAP_MIN * count > room) break;
        all += w;
    }
    n = count;
    int gap = n > 1 ? SDL_min((room - all) / (n - 1), GAP_MAX) : 0, x = MIDDLE - (all + gap * (n - 1)) / 2;
    for (int i = 0; i < n; i++) {
        x += (pad ? draw_pad(f, x, y, h[i].pad) : draw_keys(f, x, y, h[i].keys)) + TEXT;
        x += draw_text(f, x, y + 1, LEFT, h[i].text, C_CREAM) + gap;
    }
}
