/* The name for the high score list, asked for after the ending. The game takes it from a keyboard of 1990 with American keys. Here the
 * letters come from the player's own layout, without their accents because the game's list has only plain ones, and a pad chooses them
 * one by one: up and down change the last letter, A or right begins the next one, B or left takes one back, Start is Enter. */
#include "../host/host.h"
#include "lang.h"
#include "menu.h"

enum { QUEUE = 64, NAME_DELAY = 700 * ICOUNT_PER_MS, ASKED = 100 * ICOUNT_PER_MS, BACKSPACE = 8, ENTER = 13, ESC = 27, DELETED = 0x5300 };
static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.- ";
static char g_queue[QUEUE];                     /* typed, not read by the game yet */
static unsigned g_in, g_out;
static uint64_t g_began, g_asked;               /* the game waits for the name since, and last asked for a key */
static int g_length;                            /* of the name so far */
static char g_last;                             /* its last letter, 0 = none */

bool ui_typing(void) { return g_asked && cpu_now() - g_asked < ASKED; }

int name_read(int key, uint16_t frame) {
    enum { LENGTH = -2, TEXT = 0x12 };          /* the length so far and the near pointer to the name in the game's stack frame */
    if (!ui_typing()) { g_began = cpu_now(); g_in = g_out = 0; }
    g_asked = cpu_now();
    g_length = rd16(R.ss, (uint16_t)(frame + LENGTH));
    g_last = g_length ? (char)G8(rd16(R.ss, (uint16_t)(frame + TEXT)) + g_length - 1) : 0;
    if (key != ENTER && key != BACKSPACE && key != ESC && key != DELETED && (key < ' ' || key >= 0x7F)) key = 0;       /* Ctrl+Q would end the program */
    return key || g_in == g_out ? key : (uint8_t)g_queue[g_out++ % QUEUE];
}
static void put(char c) { if (g_in - g_out < QUEUE) g_queue[g_in++ % QUEUE] = c; }

void name_key(UiKey k) {
    enum { COUNT = sizeof LETTERS - 1 };
    if (g_in != g_out || cpu_now() - g_began < NAME_DELAY) return;              /* a press that was meant for the ending */
    const char *at = g_last ? SDL_strchr(LETTERS, SDL_toupper(g_last)) : NULL;
    switch (k) {
    case UI_UP: case UI_DOWN:
        if (g_length) put(BACKSPACE);
        put(LETTERS[at ? (at - LETTERS + (k == UI_UP ? 1 : COUNT - 1)) % COUNT : 0]);
        break;
    case UI_RIGHT: case UI_OK: put(LETTERS[0]); break;
    case UI_LEFT: case UI_BACK: if (g_length) put(BACKSPACE); break;
    case UI_MENU:                               /* the game does not take an empty name */
        if (!g_length) for (const char *s = tr("name_none"); *s; s++) put(*s);
        put(ENTER);
        break;
    }
}

/* U+00C0..U+017F without accents */
static const char PLAIN[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
                            "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
void ui_type(const char *s) {
    for (uint32_t c; (c = utf8_next(&s));) {
        if (c >= 0xC0 && c < 0xC0 + sizeof PLAIN - 1) c = (uint8_t)PLAIN[c - 0xC0];
        if (c >= ' ' && c < 0x7F) put((char)c);
    }
}

bool name_help(VgaFrame *f) {
    enum { Y = 183, STRIP_X = 15, STRIP_Y = 176, ROOM = 284 };      /* the list takes all the room inside the frame, so this goes on its lower side */
    if (!input_by_pad()) return false;
    const Hint help[] = { { NULL, "|", tr("name_letter") }, { NULL, "S", tr("name_next") }, { NULL, "E", tr("name_back") }, { NULL, "M", tr("name_done") } };
    draw_dim(f, STRIP_X, STRIP_Y, 320 - STRIP_X, 200, 22);
    draw_hints(f, Y, ROOM, help, SDL_arraysize(help));
    return true;
}
