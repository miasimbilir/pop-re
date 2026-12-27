/* The recompilation's own user interface: menus, game modes, hourglass, report card, language.
 * Everything runs on the emulation thread and on the virtual clock, so scripted runs stay reproducible.
 *
 * How a menu stops the game: the game's code reaches a hook (src/hooks/events.c -> ui_event). While a menu is open the hook
 * returns ui_hold(): the clock jumps to the next event and the same hook runs again. The game's main code stands still,
 * its interrupts (timer, music) go on, host events are processed, pictures are shown. */
#ifndef UI_H
#define UI_H
#include "../runtime/machine.h"
#include "addresses.h"

/* ---- events from hooks (owner of the dispatch: ui.c); the addresses are those of version 1.0, see tools/hooks.py for the others ---- */
/* ---------------------------------------------- */
typedef enum {
    HK_START_GAME,      /* 0000:0358 every way into the title or a level; DS:42B8 = 0 title, else level */
    HK_TITLE,           /* 0000:17e6 the title sequence begins */
    HK_KEY,             /* 0000:04dd AX = key about to be processed (ASCII or scan code * 256, 0 = none) */
    HK_CONTROLS,        /* 0000:14ba control bytes DS:4612 / 461C / 4CC6 were just read */
    HK_PAUSE_BEGIN,     /* 0000:14ce Esc was accepted, before 'GAME PAUSED' is printed */
    HK_PAUSE_LOOP,      /* 0000:14d7 one round of the pause loop */
    HK_PAUSE_END,       /* 0000:14e8 also passed when there was no pause */
    HK_NEW_GAME,        /* 047f:0000 a game begins, level = word at SS:SP+4 */
    HK_LEVEL_LOADED,    /* 047f:00e7 */
    HK_LEVEL_VISIBLE,   /* 047f:016c */
    HK_FRAME,           /* 047f:04fe one gameplay frame begins */
    HK_SCENE_BEGIN,     /* 024f:0ccd */
    HK_SCENE_END,       /* 024f:0e16 */
    HK_ENDING,          /* 024f:09d7 the game was won */
    HK_ENDING_MUSIC,    /* 024f:0c69 one round of the last loop of the ending: the title picture until a key or the end of the music */
    HK_SAVED,           /* 0000:1db8 PRINCE.SAV was written; word at SS:BP-2 = 0: it failed */
    HK_LOAD,            /* 0000:1e38 PRINCE.SAV is about to be read */
    HK_TIME_TEXT,       /* 09c2:2522 time text about to be shown */
    HK_DEATH,           /* 06cb:0caf the prince is dead, the music is over, before 'Press Button to Continue' */
    HK_READ_KEY         /* 0c79:0e3e AX = key just read, wherever the game wants one; its far return address is at SS:BP+2 */
} HookEvent;
int  ui_event(HookEvent e);             /* returns HOOK_CONTINUE or HOOK_JUMP */
int  ui_hold(void);                     /* stay at this hook until the next event */
int  stats_event(HookEvent e);          /* stats.c; called first by ui_event for every event, never holds the game */

/* ---- input (called by src/host/input.c while ui_active()) ------------------------------------------ */
typedef enum { UI_UP, UI_DOWN, UI_LEFT, UI_RIGHT, UI_OK, UI_BACK, UI_MENU } UiKey;   /* arrows, Enter/Space/pad A, Esc/pad B, pad Start */
bool ui_active(void);                   /* a menu or page takes the input; the game gets no keys */
void ui_input(UiKey k);                 /* pressed (or repeated) */
void ui_esc_sent(void);                 /* Esc goes to the game now; should the game drop it, the menu opens all the same */
bool ui_typing(void);                   /* name.c: the game waits for the name in the high score list: keys come as text, the pad as UiKey */
void ui_type(const char *utf8);         /* text typed on the player's own keyboard layout */

/* ---- picture ---------------------------------------------------------------------------------------- */
bool ui_compose(VgaFrame *f);           /* draw over the game's 320x200 picture; true if the UI's part changed since the last call */
/* Picture beside the game's picture, in game pixels (same pixel aspect). NULL = nothing. serial changes with the content. */
typedef struct { int w, h; const uint32_t *px; uint32_t serial; } SidePicture;   /* 0xAARRGGBB, alpha 0 = transparent */
const SidePicture *ui_side(void);       /* hourglass.c */

/* ---- game modes (modes.c) ---------------------------------------------------------------------------- */
/* A ladder: every step takes one more thing away (saving, the clock that stops in menus, the second try). */
typedef enum { MODE_MODERN, MODE_CLASSIC, MODE_HOURGLASS, MODE_ONE_LIFE, MODE_COUNT } RunMode;
RunMode run_mode(void);
void    run_mode_set(RunMode m);        /* before a new run; remembered in {data}/saves/run.ini for the saved game */
bool    run_may_save(void);             /* Modern only */
bool    run_never_stops(void);          /* Hourglass, One Life: the hour goes on in menus, no time texts, no level skip */
bool    run_one_life(void);             /* the first death ends the run */

/* ---- language and text (lang.c, font.c) --------------------------------------------------------------- */
int  lang_current(void);                /* index in lang_table; setting 'language' = auto or a code of lang/languages.txt */
void lang_changed(void);                /* the setting was changed at run time */
const char *tr(const char *key);        /* UTF-8 text for a key of lang/ui_<lang>.txt; the key itself if unknown */
const char *tr_fill(const char *key, const char *a, const char *b);     /* the same with values for {1} and {2}; valid until the next call */
/* The game's own font (read from the player's EXE in memory) plus the Turkish letters; height 7, line pitch 10. */
int  font_width(const char *utf8);
void font_draw(VgaFrame *f, int x, int y, const char *utf8, uint32_t argb);              /* y = top of the capitals */
void font_draw_key(VgaFrame *f, int x, int y, const char *utf8, uint32_t argb);          /* a name on a key cap: short tails, g j p q one row below the base line, y none */
/* Pictures from the player's DAT files, decoded at run time (needed for hourglass 953-962 in PV.DAT, logo 54 in TITLE.DAT ...) */
typedef struct { int w, h; uint32_t *px; } Picture;                                       /* ARGB, colour 0 transparent */
bool picture_load(const char *dat, int id, int list_id, Picture *out);                    /* art.c; list_id = image list with the palette */

/* ---- hourglass.c, stats.c ------------------------------------------------------------------------------ */
void hourglass_tick(void);              /* once per EV_VBLANK by the host layer, before ui_side() */
typedef struct { RunMode mode; int total_seconds, deaths; int level_seconds[15]; bool finished; } RunStats;
const RunStats *stats_current(void);
int  stats_best_seconds(RunMode m);     /* 0 = none; {data}/saves/records.ini */

/* ---- host layer, implemented in src/host --------------------------------------------------------------- */
void light_frame_begins(void);          /* at HK_FRAME: the game's variables and the picture belong together */
void input_rumble(float low, float high, int ms);   /* setting 'rumble' 0/1 */
typedef enum { PAD_NONE, PAD_XBOX, PAD_PLAYSTATION, PAD_NINTENDO } PadStyle;            /* unknown makes count as Xbox */
PadStyle input_pad(void);               /* the gamepad used last, else the first one connected */
bool input_by_pad(void);                /* the player touched a gamepad last; before he touches anything: one is connected */

/* ---- game variables: G16(AT(LEVEL)) ------------------------------------------------------------------------- */
#define GAME_DS ((uint16_t)(IMAGE_SEG + AT(DATA_SEG)))
#define G16(off) rd16(GAME_DS, (off))
#define G8(off)  rd8(GAME_DS, (off))
#define G16_SET(off, v) wr16(GAME_DS, (off), (uint16_t)(v))
#define G8_SET(off, v)  wr8(GAME_DS, (off), (uint8_t)(v))
#endif
