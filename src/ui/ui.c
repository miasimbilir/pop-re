/* Ties the menus to the running game. The game reaches a hook; while a menu is open the hook holds it there (ui.h), and the
 * player's decision becomes a key of the game's own (AX at HK_KEY), so that the game does the work as it did in 1990.
 *
 * A menu opens at HK_KEY: on the title for any key, in a run for Esc and Ctrl+R. The demo does not pass HK_KEY; its "any key"
 * starts level 1, which is caught in HK_START_GAME and turned into the title with the main menu on it. */
#include "../host/host.h"
#include "menu.h"

enum { CTRL_A = 0x01, CTRL_G = 0x07, CTRL_L = 0x0C, ENTER = 0x0D, CTRL_Q = 0x11, CTRL_R = 0x12, ESC = 0x1B, SPACE = ' ', SKIP_LEVEL = 'L' };
enum { ASK_TO_QUIT = 0x1000 };                  /* Alt+Q, which means nothing to the game: what becomes of Ctrl+Q */
enum { DEATH_MUSIC = 7 };                       /* Kid.alive from the start of the death music on; the game takes restart keys from here on */
enum { LEVEL_TEXT_TIME = 0x18 };
enum { TICK = 19886 * ICOUNT_PER_PIT, ESC_LOST = 50 * ICOUNT_PER_MS, ESC_OLD = 3 * ICOUNT_HZ };

static bool g_same_hook;                        /* the hook runs again because it held the game or called one of its functions */
static bool g_want_main;                        /* the next title starts with the main menu open */
static int  g_title_keys;                       /* HK_KEY since the title began under the open main menu */
static Page g_want;                             /* this page opens as soon as no fade is running */
static bool g_start_by_menu, g_won, g_save_worked;
static uint64_t g_esc_at;                       /* Esc went to the game then, which has not read it yet; 0 = no */

int ui_hold(void) { g_same_hook = true; cpu_idle(); return HOOK_JUMP; }
bool ui_active(void) { return menu_page() != PAGE_NONE; }
void ui_input(UiKey k) { if (ui_active()) menu_key(k); else if (ui_typing()) name_key(k); }
void ui_esc_sent(void) { g_esc_at = cpu_now(); }

/* ---- the game does something ---- */
static int press(int key) {                     /* leave HK_KEY as if the player had pressed only this key; 0 = none */
    menu_close();
    wr16(0x40, 0x1A, rd16(0x40, 0x1C));         /* nothing typed before counts any more */
    G8_SET(AT(CONTROL_X), 0); G8_SET(AT(CONTROL_Y), 0); G8_SET(AT(CONTROL_SHIFT), 0);
    R.a.x = (uint16_t)key;
    return HOOK_CONTINUE;
}
static int go_to_title(void) {                  /* the way to the title never returns, so it can be entered from any hook */
    menu_close();
    wr16(0x40, 0x1A, rd16(0x40, 0x1C));
    g_want_main = true;
    G16_SET(AT(START_LEVEL), 0);
    R.cs = (uint16_t)(IMAGE_SEG + AT(START_GAME_SEG)); R.ip = AT(START_GAME);
    return HOOK_JUMP;
}
/* Call a far function of the game without arguments from a hook; it returns to the hook, which then finds its registers again. */
static struct { bool on; Cpu r; } g_call;
static int call_game(uint16_t seg, uint16_t off) {
    g_call.r = R; g_call.on = true;
    g_save_worked = false;
    push16(R.cs); push16(R.ip);
    R.cs = (uint16_t)(IMAGE_SEG + seg); R.ip = off;
    return HOOK_JUMP;
}
static bool call_returned(void) {
    if (!g_call.on || R.sp != g_call.r.sp || R.ip != g_call.r.ip || R.cs != g_call.r.cs) return false;
    g_call.on = false;
    R = g_call.r;
    menu_saved(g_save_worked);                  /* so far the only function called this way is the one that saves */
    return true;
}

/* ---- modes whose hour never stops ---- */
static int kid_alive(void) { return (int8_t)G8(AT(KID_ALIVE)); }     /* -1 = alive, then counts the frames since he died */
/* What the game does once per frame (09c2:24a8). False when the hour is over and the game has to know. */
static bool hour_frame(void) {
    if (!run_hour_runs()) return true;
    G16_SET(AT(REM_TICK), G16(AT(REM_TICK)) - 1);
    if (G16(AT(REM_TICK))) return true;
    G16_SET(AT(REM_TICK), RUN_MINUTE);
    G16_SET(AT(REM_MIN), G16(AT(REM_MIN)) - 1);
    return G16(AT(REM_MIN)) || G16(AT(LEVEL)) == 13;
}
/* The game counts a frame when it begins. The menu goes on from the end of the frame it interrupted, and when it closes, the game begins the
 * next frame at once: what the menu has counted too much by then is remembered, so that opening menus costs nothing. */
static struct { uint64_t counted, game_frame_end, ahead; } g_hour;
static uint64_t frame_time(void) { return (G8(AT(KID_SWORD)) == 2 ? 6 : 5) * (uint64_t)TICK; }      /* the game is slower with a drawn sword */
static void hour_menu_opened(void) {
    uint64_t end = run_in_play() ? run_last_frame() + frame_time() : 0;
    g_hour.game_frame_end = SDL_max(end, cpu_now());
    g_hour.counted = g_hour.game_frame_end + g_hour.ahead;
}
static void hour_menu_closed(void) {
    uint64_t next = SDL_max(g_hour.game_frame_end, cpu_now());
    g_hour.ahead = g_hour.counted > next ? g_hour.counted - next : 0;
}
static bool hour_goes_on(void) {
    if (!run_never_stops() || !run_active()) return true;
    for (; cpu_now() >= g_hour.counted; g_hour.counted += frame_time()) if (!hour_frame()) return false;
    return true;
}

/* ---- events ---- */
static bool on_title(void) { return !G16(AT(START_LEVEL)); }
static bool time_is_over(void) { return (int16_t)G16(AT(LEVEL)) < 0 && !G16(AT(REM_MIN)); }        /* the scene after the hour; the run is lost */
static void open(Page p) {
    hour_menu_opened();
    g_want = PAGE_NONE;
    g_esc_at = 0;
    menu_open(p, run_in_play() && !G16(AT(CUTSCENE)));
}
static int continue_saved(void) {               /* only this mode can have written the file */
    run_mode_set(MODE_MODERN);
    g_start_by_menu = true;
    return press(CTRL_L);
}
/* A menu is open at HK_KEY: carry out the decision or hold the game. */
static int serve(void) {
    switch (menu_action()) {
    case ACT_RESUME: hour_menu_closed(); return press(0);
    case ACT_NEW_GAME: g_start_by_menu = true; return press(ENTER);
    case ACT_CONTINUE:
        if (!saved_game().valid) break;
        return continue_saved();
    case ACT_SAVE: return call_game(AT(SAVE_GAME_SEG), AT(SAVE_GAME));
    case ACT_RESTART: return press(CTRL_A);
    case ACT_TITLE: return go_to_title();
    case ACT_EXIT: g_quit = true; break;
    case ACT_NONE: break;
    }
    if (on_title() && g_title_keys == 1) {      /* the picture is not faded in and the music has not begun: let the title go on under the menu */
        R.a.x = 0;
        G8_SET(AT(CONTROL_SHIFT), 0);
        return HOOK_CONTINUE;
    }
    if (!hour_goes_on()) return press(0);       /* the game ends it itself */
    return ui_hold();
}
/* One Life: the report card where the prince died, then the title with the main menu. */
static int lost(void) {
    if (!ui_active()) open(PAGE_LOST);
    return menu_action() == ACT_NONE ? ui_hold() : go_to_title();
}
/* The game empties its keyboard buffer when a level begins. */
static bool esc_lost(void) {
    uint64_t age = cpu_now() - g_esc_at;
    return g_esc_at && age > ESC_LOST && age < ESC_OLD && rd16(0x40, 0x1A) == rd16(0x40, 0x1C);
}
static int key_event(bool again) {
    int key = R.a.x;
    if (on_title()) {
        if (!again) g_title_keys++;
        if (!ui_active()) {
            if (!key && !G8(AT(CONTROL_SHIFT))) return HOOK_CONTINUE;
            if (key == CTRL_L && saved_game().valid) return continue_saved();
            open(PAGE_MAIN);
            g_title_keys = 2;
        }
    } else if (!ui_active()) {
        if (esc_lost()) { key = ESC; g_esc_at = 0; }
        if (g_won || time_is_over()) {          /* no pause any more; in the ending Esc skips the scene like any other key */
            g_want = PAGE_NONE;
            if (key == ESC) R.a.x = ENTER;
            return HOOK_CONTINUE;
        }
        if ((key == CTRL_G && !run_may_save()) || (key == SKIP_LEVEL && run_never_stops()) || (key == CTRL_A && run_one_life())) { R.a.x = 0; return HOOK_CONTINUE; }
        if (run_one_life() && run_in_play() && kid_alive() >= 0) {              /* these keys would start the level again; they may cut the music short */
            G8_SET(AT(CONTROL_SHIFT), 0);
            if (key != ENTER && key != SPACE && key != ESC && key != CTRL_R) return HOOK_CONTINUE;
            R.a.x = 0;
            return kid_alive() >= DEATH_MUSIC ? lost() : HOOK_CONTINUE;
        }
        if (key == ESC || key == CTRL_R || key == ASK_TO_QUIT) { g_want = key == ESC ? PAGE_PAUSE : key == CTRL_R ? PAGE_LEAVE : PAGE_EXIT; R.a.x = 0; }
        if (g_want == PAGE_NONE || G16(AT(FADING))) return HOOK_CONTINUE;           /* the buffers of a fade would be lost */
        open(g_want);
    }
    return menu_page() == PAGE_LOST ? lost() : serve();
}
/* The report card after the ending and the name entry. False: the player is still reading. */
static bool card_read(void) {
    if (!g_won) return true;
    if (!ui_active()) open(PAGE_CARD);
    if (menu_action() == ACT_NONE) return false;
    menu_close();
    g_won = false;
    return true;
}
/* Every key of the game passes here. */
static void read_key_event(void) {
    if (R.a.x == ESC) g_esc_at = 0;
    if (rd16(R.ss, (uint16_t)(R.bp + 4)) == IMAGE_SEG + AT(NAME_INPUT_SEG) && rd16(R.ss, (uint16_t)(R.bp + 2)) == AT(NAME_INPUT)) R.a.x = (uint16_t)name_read(R.a.x, rd16(R.ss, R.bp));
    else if (R.a.x == CTRL_Q && run_active() && !time_is_over()) R.a.x = ASK_TO_QUIT;       /* the 1990 way out is two keys away from Ctrl+A */
}
static int start_event(void) {
    int level = G16(AT(START_LEVEL));
    g_hour.ahead = 0;
    if (!level && !card_read()) return ui_hold();
    g_won = false;
    if (level && !g_start_by_menu && !G16(AT(FIRST_START))) { G16_SET(AT(START_LEVEL), 0); g_want_main = true; }     /* any key in the demo */
    g_start_by_menu = false;
    return HOOK_CONTINUE;
}

int ui_event(HookEvent e) {
    bool again = g_same_hook || call_returned();
    g_same_hook = false;
    if (!again) stats_event(e);
    if (e == HK_FRAME) light_frame_begins();
    if (!ui_on()) return HOOK_CONTINUE;
    switch (e) {
    case HK_START_GAME: return start_event();
    case HK_TITLE:
        g_title_keys = 0;
        if (!g_want_main) break;
        g_want_main = false;
        G16_SET(AT(WAIT_TIMER), 0);                 /* the first wait of the title then asks for a key exactly once */
        open(PAGE_MAIN);
        break;
    case HK_KEY: return key_event(again);
    case HK_FRAME:                              /* Shift alone in the demo */
        if (!G16(AT(LEVEL)) && rd8(0x40, 0x17) & 3) return go_to_title();
        break;
    case HK_ENDING: g_won = true; break;
    case HK_ENDING_MUSIC:                       /* the music goes on under the card, which takes the key instead */
        if (!card_read()) return ui_hold();
        R.ip = AT(ENDING_FADE);
        return HOOK_JUMP;
    case HK_TIME_TEXT:
        if (!run_never_stops() || !G16(AT(SHOW_TIME))) break;
        G16_SET(AT(SHOW_TIME), 0);
        /* In the last minute the game drops the text on the bottom line for its own; let it erase the old one. */
        if (!G16(AT(TEXT_LEFT)) && G16(AT(TEXT_TOTAL)) == LEVEL_TEXT_TIME) G16_SET(AT(TEXT_LEFT), 1);
        break;
    case HK_DEATH: if (run_one_life()) return lost(); break;
    case HK_SAVED: g_save_worked = rd16(R.ss, (uint16_t)(R.bp - 2)) != 0; break;
    case HK_READ_KEY: read_key_event(); break;
    default: break;
    }
    return HOOK_CONTINUE;
}

bool ui_compose(VgaFrame *f) {
    static bool drawn;
    static uint32_t before;
    if (f->w != 320 || f->h != 200) return false;
    if (ui_active()) menu_draw(f);
    else if (!ui_typing() || !name_help(f)) { bool change = drawn; drawn = false; return change; }
    uint32_t sum = crc32_update(0, f->px, 320 * 200 * 4);
    bool change = !drawn || sum != before;
    drawn = true; before = sum;
    return change;
}
