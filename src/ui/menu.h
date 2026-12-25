/* Menus: menu.c knows the pages, what is on them and what the keys do; menu_draw.c has the look; ui.c ties them to the game. */
#ifndef UI_MENU_H
#define UI_MENU_H
#include "run.h"

/* ---- menu.c ---- */
typedef enum { PAGE_NONE, PAGE_MAIN, PAGE_MODES, PAGE_WARNING, PAGE_OPTIONS, PAGE_CONTROLS, PAGE_SCORES, PAGE_PAUSE, PAGE_LEAVE,
               PAGE_CARD, PAGE_LOST,             /* report cards: the Princess is saved, One Life is over */
               PAGE_EXIT } Page;                 /* PAGE_LEAVE that ends the program */
/* What the player decided; ui.c takes it at the next hook. */
typedef enum { ACT_NONE, ACT_RESUME, ACT_NEW_GAME, ACT_CONTINUE, ACT_SAVE, ACT_RESTART, ACT_TITLE, ACT_EXIT } Action;
void   menu_open(Page first, bool in_play);     /* closes what was open; in_play: the game can save and restart now */
void   menu_close(void);
Page   menu_page(void);                 /* PAGE_NONE = closed */
void   menu_key(UiKey k);
Action menu_action(void);               /* ACT_NONE = still choosing; every decision is returned once */
void   menu_saved(bool ok);             /* ACT_SAVE was carried out */
void   menu_draw(VgaFrame *f);

/* ---- buttons.c: pictures of keys and buttons, 9 pixels high; the text beside them starts one line lower. They return the width; f = NULL only measures. ---- */
int  draw_keys(VgaFrame *f, int x, int y, const char *names);       /* one cap for each name in "Ctrl + A"; < > ^ v = arrows, _ = space bar */
int  draw_pad(VgaFrame *f, int x, int y, const char *names);        /* on the player's pad, a letter each: S E W N by their place, L R shoulders, M menu,
                                                                     * - | d-pad with left and right or up and down lit */
typedef struct { const char *keys, *pad, *text; } Hint;
void draw_hints(VgaFrame *f, int y, int room, const Hint *h, int n);    /* what the keys do, or the buttons if a pad was used last; in the middle */

/* ---- flags.c ---- */
int  draw_flag(VgaFrame *f, int x, int y, const char *code);          /* of a language of lang/languages.txt, 15x9; returns the width, 0 = has none */

/* ---- name.c ---- */
int  name_read(int key, uint16_t frame);        /* the game has read this key for the name (0 = none); frame = BP of its input function */
void name_key(UiKey k);
bool name_help(VgaFrame *f);            /* what the buttons do; false: no pad in use */

/* ---- modes.c ---- */
typedef struct { bool valid; int level, minutes; } SavedGame;
SavedGame saved_game(void);             /* PRINCE.SAV, as Ctrl+L would load it */

/* ---- menu_draw.c: 320x200, colours of the title pictures ---- */
enum { C_WHITE = 0xFFF2F2F2, C_CREAM = 0xFFE2C271, C_GOLD = 0xFFE2A100, C_ORANGE = 0xFFC27110, C_BROWN = 0xFF7A5028 };
enum { LEFT = -1, CENTRE = 0, RIGHT = 1 };
int  draw_text(VgaFrame *f, int x, int y, int align, const char *s, uint32_t colour);    /* with shadow, '\n' = new line; returns the width */
void draw_dim(VgaFrame *f, int x0, int y0, int x1, int y1, int percent);              /* what is there keeps this much of its light */
void draw_landscape(VgaFrame *f, int top);      /* the title picture; the valley gets dark from line top on, for the main menu */
void draw_page(VgaFrame *f, const char *title, bool over_game);     /* the frame of the story pages, a darkened picture inside */
void draw_panel(VgaFrame *f, int columns, int rows, int *top);      /* a small carpet in the middle, inside 16 * n - 1 pixels */
typedef enum { BEFORE = 1, AFTER = 2, AROUND = 3 } Side;
void draw_swords(VgaFrame *f, int x, int y, int text_width, int room, Side side);        /* the cursor, pointing at a text centred on x; room = for both together */
void draw_hit_points(VgaFrame *f, int x, int y, int count, int of);
void draw_hourglass(VgaFrame *f, int x, int y);         /* the princess's, running, and the flame of a torch; twice their size, x, y = middle */
void draw_flame(VgaFrame *f, int x, int y);
unsigned anim_frame(void);              /* 12 per second on the virtual clock */
#endif
