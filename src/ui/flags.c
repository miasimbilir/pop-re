/* Small flags beside the names of the languages, 15x9 pixels in the muted colours of the game. All of it is drawn here. */
#include "../host/host.h"
#include "menu.h"

enum { W = 320, H = 200, FLAG_W = 15, FLAG_H = 9 };

static const struct { char name; uint32_t rgb; } INKS[] = {
    { 'w', 0xF2F2F2 }, { 'r', 0xC21410 }, { 'y', 0xF0B810 }, { 'g', 0x1C8438 }, { 'b', 0x203C9C }, { 'k', 0x302A34 }, { 'm', 0x8C3410 },
};
/* one string per row; a short row is repeated to the right, "=" repeats the row above */
static const struct { const char *code, *rows; } FLAGS[] = {
    { "en", "wwbbbwrrrwbbbww bwwwbwrrrwbwwwb bbbwwwrrrwwwbbb wwwwwwrrrwwwwww rrrrrrrrrrrrrrr wwwwwwrrrwwwwww bbbwwwrrrwwwbbb bwwwbwrrrwbwwwb wwbbbwrrrwbbbww" },
    { "tr", "r rrrrwwwrrrrrrrr rrrwwwrrrrrrrrr rrwwrrrrwrrrrrr rrwwrrrwwwrrrrr rrwwrrrrwrrrrrr rrrwwwrrrrrrrrr rrrrwwwrrrrrrrr r" },
    { "es", "r = y yyymmyyyyyyyyyy yyyrryyyyyyyyyy yyymmyyyyyyyyyy y r =" },
    { "fr", "bbbbbwwwwwrrrrr = = = = = = = =" },
    { "it", "gggggwwwwwrrrrr = = = = = = = =" },
    { "de", "k = = r = = y = =" },
    { "pt", "g gggggggyggggggg gggggyyyyyggggg gggyyybbbyyyggg gyyyybwwwbyyyyg gggyyybbbyyyggg gggggyyyyyggggg gggggggyggggggg g" },     /* Brazil */
};

static uint32_t ink(char c) {
    size_t i = 0;
    while (i < SDL_arraysize(INKS) - 1 && INKS[i].name != c) i++;
    return 0xFF000000u | INKS[i].rgb;
}
int draw_flag(VgaFrame *f, int x, int y, const char *code) {
    const char *row = NULL;
    for (size_t i = 0; i < SDL_arraysize(FLAGS); i++) if (!strcmp(FLAGS[i].code, code)) row = FLAGS[i].rows;
    if (!row) return 0;
    const char *next = row;
    for (int j = 0; j < FLAG_H; j++) {
        if (*next != '=') row = next;
        next += strcspn(next, " ");
        next += *next == ' ';
        int n = (int)strcspn(row, " ");
        for (int i = 0; i < FLAG_W; i++) {
            if (x + i + 1 >= W || y + j + 1 >= H) continue;
            f->px[(y + j) * W + x + i] = ink(row[i % n]);
            if (i == FLAG_W - 1 || j == FLAG_H - 1) f->px[(y + j + 1) * W + x + i + 1] = 0xFF000000u;       /* the shadow of the texts */
        }
    }
    return FLAG_W;
}
