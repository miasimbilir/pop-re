/* The pages of the user interface: rows, values, keys. A page only draws and decides; what a decision does to the game is in ui.c. */
#include "../host/host.h"
#include "lang.h"
#include "menu.h"

enum { MIDDLE = 160, MAX_ROWS = 9, MAX_DEPTH = 5, VOLUME_STEP = 10 };

typedef enum { GO_NEW, GO_CONTINUE, GO_OPTIONS, GO_CONTROLS, GO_SCORES, GO_EXIT, GO_BACK, GO_MODE, GO_READY,
               GO_RESUME, GO_SAVE, GO_RESTART, GO_LEAVE, GO_LEAVE_AND_EXIT, GO_TITLE, GO_LINK,
               SET_LANGUAGE, SET_FULLSCREEN, SET_FILTER, SET_LIGHT, SET_VOLUME, SET_HOURGLASS, SET_RUMBLE } Command;
typedef struct { Command command; const char *text, *info; bool off; } Row;

static struct { Page page; int cursor; } g_stack[MAX_DEPTH];
static int g_depth;                             /* 0 = closed */
static Action g_action;
static const char *g_note;                      /* result of the last command, until the cursor moves */
static SavedGame g_saved;
static bool g_in_play;
static RunMode g_new_mode;                      /* chosen on the page of the modes, the warning page follows */
static uint64_t g_opened;

static const char *const MODES[MODE_COUNT][3] = {       /* name, one line about it, title of the warning page */
    { "modern", "modern_info" }, { "classic", "classic_info" }, { "hourglass", "hourglass_info", "title_hourglass" }, { "one_life", "one_life_info", "title_one_life" },
};

Page menu_page(void) { return g_depth ? g_stack[g_depth - 1].page : PAGE_NONE; }
void menu_close(void) { g_depth = 0; g_action = ACT_NONE; g_note = NULL; }
Action menu_action(void) { Action a = g_action; g_action = ACT_NONE; return a; }
void menu_saved(bool ok) { g_saved = saved_game(); g_note = tr(ok ? "saved" : "save_failed"); }

static bool in_run(void) { return g_depth && (g_stack[0].page == PAGE_PAUSE || g_stack[0].page == PAGE_LEAVE || g_stack[0].page == PAGE_EXIT); }
static void push(Page p) {
    if (g_depth == MAX_DEPTH) return;
    g_note = NULL;
    g_stack[g_depth].page = p;
    g_stack[g_depth++].cursor = p == PAGE_MODES ? run_mode() : p == PAGE_MAIN && g_saved.valid ? 1 : 0;
}
void menu_open(Page first, bool in_play) {
    menu_close();
    g_opened = cpu_now();
    g_in_play = in_play;
    g_saved = saved_game();
    push(first);
}

static int shown_level(int level) { return SDL_min(level, 12); }        /* the game calls its levels 12 and 13 "12", and 14 nothing */
static const char *fill(const char *key, int a, int b) {
    char x[16], y[16];
    SDL_snprintf(x, sizeof x, "%d", a); SDL_snprintf(y, sizeof y, "%d", b);
    return tr_fill(key, x, y);
}
static const char *clock_text(int seconds) {
    static char out[4][16];
    static unsigned n;
    char *s = out[n++ % 4];
    SDL_snprintf(s, 16, "%d:%02d", seconds / 60, seconds % 60);
    return s;
}

/* ---- settings ---- */
static const char *const FILTERS[] = { "sharp", "smooth", "crt", NULL }, *const AUTO_ON_OFF[] = { "auto", "1", "0", NULL };
static int choice(const char *key, const char *const *values, const char *def) {
    const char *v = setting_get(key, def);
    int i = 0;
    while (values[i] && SDL_strcasecmp(v, values[i])) i++;
    return values[i] ? i : 0;
}
static void next_choice(const char *key, const char *const *values, const char *def, int step) {
    int n = 0;
    while (values[n]) n++;
    setting_set(key, values[(choice(key, values, def) + step + n) % n]);
}
static const char *value_text(Command c) {
    static const char *const names[] = { "picture_sharp", "picture_smooth", "picture_crt" };
    int i;
    switch (c) {
    case SET_LANGUAGE: return lang_choice_name(lang_choice());
    case SET_FULLSCREEN: return tr(setting_int("fullscreen", 1) ? "on" : "off");
    case SET_FILTER: return tr(names[choice("filter", FILTERS, "sharp")]);
    case SET_LIGHT: return tr(setting_int("torchlight", 1) ? "on" : "off");
    case SET_HOURGLASS: i = choice("hourglass", AUTO_ON_OFF, "auto"); return tr(i == 0 ? "sand_auto" : i == 1 ? "on" : "off");
    case SET_RUMBLE: return tr(setting_int("rumble", 1) ? "on" : "off");
    default: return "";
    }
}
static void change(Command c, int step) {
    char text[16];
    switch (c) {
    case SET_LANGUAGE: lang_choose((lang_choice() + step + lang_choices()) % lang_choices()); break;
    case SET_FULLSCREEN: setting_set("fullscreen", setting_int("fullscreen", 1) ? "0" : "1"); present_apply_settings(); break;
    case SET_FILTER: next_choice("filter", FILTERS, "sharp", step); present_apply_settings(); break;
    case SET_LIGHT: setting_set("torchlight", setting_int("torchlight", 1) ? "0" : "1"); present_apply_settings(); break;
    case SET_HOURGLASS: next_choice("hourglass", AUTO_ON_OFF, "auto", step); break;
    case SET_VOLUME:
        SDL_snprintf(text, sizeof text, "%d", SDL_clamp((setting_int("volume", 100) + VOLUME_STEP / 2) / VOLUME_STEP + step, 0, 100 / VOLUME_STEP) * VOLUME_STEP);
        setting_set("volume", text);
        present_apply_settings();
        break;
    case SET_RUMBLE:
        setting_set("rumble", setting_int("rumble", 1) ? "0" : "1");
        input_rumble(0.5f, 0.5f, 250);
        break;
    default: break;
    }
}

/* ---- rows ---- */
static int rows(Page p, Row r[MAX_ROWS]) {
    int n = 0;
#define ROW(...) r[n++] = (Row){ __VA_ARGS__ }
    bool sand = run_never_stops();
    switch (p) {
    case PAGE_MAIN:
        ROW(GO_NEW, tr("new_game"));
        if (g_saved.valid) ROW(GO_CONTINUE, tr("continue"));
        ROW(GO_OPTIONS, tr("options")); ROW(GO_SCORES, tr("scores")); ROW(GO_EXIT, tr("quit")); ROW(GO_LINK, APP_CREDIT);
        break;
    case PAGE_MODES:
        for (int m = 0; m < MODE_COUNT; m++) ROW(GO_MODE, tr(MODES[m][0]), tr(MODES[m][1]));
        break;
    case PAGE_WARNING: ROW(GO_READY, tr("ready")); ROW(GO_BACK, tr("not_ready")); break;
    case PAGE_PAUSE:
        ROW(GO_RESUME, tr(sand ? "go_on" : "resume"));
        if (run_may_save()) {
            int level = G16(AT(LEVEL));
            bool now = g_in_play && level >= 3 && level <= 13;
            ROW(GO_SAVE, tr("save"), tr(!now ? g_in_play && level < 3 ? "save_not_here" : "save_not_now" : g_saved.valid ? "save_info" : ""), !now);
        }
        if (!sand) ROW(GO_RESTART, tr("restart"), g_in_play ? tr("restart_info") : NULL, !g_in_play);
        ROW(GO_OPTIONS, tr("options"));
        if (!sand) ROW(GO_LEAVE, tr("main_menu"));
        ROW(GO_LEAVE_AND_EXIT, tr("quit"));
        break;
    case PAGE_LEAVE: case PAGE_EXIT:
        ROW(GO_BACK, tr(sand ? "go_on" : "stay"));
        if (sand) { ROW(GO_TITLE, tr("main_menu")); ROW(GO_EXIT, tr("exit")); }
        else ROW(p == PAGE_EXIT ? GO_EXIT : GO_TITLE, tr("leave"));
        break;
    case PAGE_OPTIONS:
        ROW(SET_LANGUAGE, tr("language")); ROW(SET_FULLSCREEN, tr("full_screen")); ROW(SET_FILTER, tr("picture"));
        ROW(SET_LIGHT, tr("torchlight"), tr("torchlight_info")); ROW(SET_VOLUME, tr("volume"));
        ROW(SET_HOURGLASS, tr("sand"), tr("sand_info")); ROW(SET_RUMBLE, tr("rumble"), tr("rumble_info"));
        ROW(GO_CONTROLS, tr("controls")); ROW(GO_BACK, tr("back"));
        break;
    default: ROW(GO_BACK, tr("back")); break;
    }
#undef ROW
    return n;
}

/* ---- keys ---- */
static void back(void) {
    if (g_depth > 1) { g_depth--; g_note = NULL; }
    else g_action = ACT_RESUME;
}
static void start(RunMode m) { run_mode_set(m); g_action = ACT_NEW_GAME; }
static void run(const Row *r, int index) {
    if (r->off) return;
    switch (r->command) {
    case GO_NEW: push(PAGE_MODES); break;
    case GO_CONTINUE: g_action = ACT_CONTINUE; break;
    case GO_OPTIONS: push(PAGE_OPTIONS); break;
    case GO_CONTROLS: push(PAGE_CONTROLS); break;
    case GO_SCORES: push(PAGE_SCORES); break;
    case GO_EXIT: g_action = ACT_EXIT; break;
    case GO_BACK: case GO_RESUME: back(); break;
    case GO_MODE:
        g_new_mode = (RunMode)index;
        if (MODES[index][2]) push(PAGE_WARNING); else start(g_new_mode);
        break;
    case GO_READY: start(g_new_mode); break;
    case GO_SAVE: g_action = ACT_SAVE; break;
    case GO_RESTART: g_action = ACT_RESTART; break;
    case GO_LEAVE: push(PAGE_LEAVE); break;
    case GO_LEAVE_AND_EXIT: push(PAGE_EXIT); break;
    case GO_TITLE: g_action = ACT_TITLE; break;
    case GO_LINK: open_link(APP_LINK); break;
    default: if (r->command != SET_VOLUME) change(r->command, 1); break;
    }
}
void menu_key(UiKey k) {
    Row r[MAX_ROWS];
    bool card = menu_page() == PAGE_CARD || menu_page() == PAGE_LOST;
    if (!g_depth || g_action) return;
    if (card && cpu_now() - g_opened < 700 * ICOUNT_PER_MS) return;         /* a press that was meant for the game */
    int n = rows(menu_page(), r), *cursor = &g_stack[g_depth - 1].cursor;
    if (k == UI_MENU) k = in_run() ? UI_MENU : menu_page() == PAGE_MAIN || card ? UI_OK : UI_BACK;
    switch (k) {
    case UI_UP:    *cursor = (*cursor + n - 1) % n; g_note = NULL; break;
    case UI_DOWN:  *cursor = (*cursor + 1) % n; g_note = NULL; break;
    case UI_LEFT:  change(r[*cursor].command, -1); break;
    case UI_RIGHT: change(r[*cursor].command, 1); break;
    case UI_OK:    run(&r[*cursor], *cursor); break;
    case UI_BACK:  back(); break;
    case UI_MENU:  g_action = ACT_RESUME; break;
    }
}

static bool on_link(void) {
    Row r[MAX_ROWS];
    return rows(menu_page(), r) > g_stack[g_depth - 1].cursor && r[g_stack[g_depth - 1].cursor].command == GO_LINK;
}
/* ---- the line at the foot of a page: what the keys or buttons do there ---- */
enum { HINT_Y = 162, CREDIT_Y = 151, HINT_ROOM = 280, MAIN_ROOM = 156, FEET_ROOM = 136, PANEL_COLUMNS = 13, PANEL_ROOM = 192, HINT_COUNT = 2 };
static void draw_foot(VgaFrame *f, int y, int room, bool on_value) {        /* on_value: the options row under the cursor has values */
    Hint h[HINT_COUNT] = { { tr("key_enter"), "S", tr("hint_select") }, { tr("key_menu"), "E", tr("hint_back") } };
    int first = 0, n = HINT_COUNT;
    switch (menu_page()) {
    case PAGE_MAIN:
        if (on_link()) { draw_text(f, MIDDLE, y + 1, CENTRE, APP_LINK, C_CREAM); return; }
        n = 1;                                  /* Back would only show the title again */
        break;
    case PAGE_OPTIONS: if (on_value) h[0] = (Hint){ "< + >", "-", tr("hint_change") }; break;
    case PAGE_SCORES: first = 1; n = 1; break;
    case PAGE_CARD: case PAGE_LOST: h[0].text = tr("hint_next"); n = 1; break;
    default: break;
    }
    draw_hints(f, y, room, h + first, n);
}

/* ---- pictures of the pages ---- */
static uint32_t row_colour(const Row *r, bool selected) { return r->off ? selected ? C_ORANGE : C_BROWN : selected ? C_WHITE : C_CREAM; }
static void draw_list(VgaFrame *f, int y, int pitch, const Row *r, int n) {
    int cursor = g_stack[g_depth - 1].cursor;
    for (int i = 0; i < n; i++, y += pitch) {
        int w = draw_text(f, MIDDLE, y, CENTRE, r[i].text, row_colour(&r[i], i == cursor));
        if (i == cursor) draw_swords(f, MIDDLE, y, w, 320, AROUND);
    }
}
static void draw_main(VgaFrame *f, const Row *r, int n) {
    int cursor = g_stack[g_depth - 1].cursor, pitch = g_saved.valid ? 10 : 12, y = g_saved.valid ? 88 : 98;
    draw_landscape(f, y - 8);
    draw_foot(f, HINT_Y, FEET_ROOM, false);     /* between the feet of the arch */
    for (int i = 0; i < n; i++, y += pitch) {
        bool link = r[i].command == GO_LINK;    /* the credit line, apart from the menu and darker */
        if (link) y = CREDIT_Y;
        int w = draw_text(f, MIDDLE, y, CENTRE, r[i].text, link && i != cursor ? C_BROWN : row_colour(&r[i], i == cursor));
        if (i == cursor) draw_swords(f, MIDDLE, y, w, MAIN_ROOM, AROUND);
        if (r[i].command != GO_CONTINUE) continue;
        y += 10;
        draw_text(f, MIDDLE, y, CENTRE, fill(g_saved.minutes > 1 ? "saved_game" : "saved_game_last", shown_level(g_saved.level), g_saved.minutes), i == cursor ? C_GOLD : C_ORANGE);
    }
}
static void draw_modes(VgaFrame *f, const Row *r, int n) {
    enum { LIST_Y = 41, PITCH = 31 };
    draw_page(f, tr("title_modes"), false);
    draw_list(f, LIST_Y, PITCH, r, n);
    for (int i = 0; i < n; i++) draw_text(f, MIDDLE, LIST_Y + 12 + i * PITCH, CENTRE, r[i].info, i == g_stack[g_depth - 1].cursor ? C_GOLD : C_ORANGE);
    draw_foot(f, HINT_Y, HINT_ROOM, false);
}
static void draw_warning(VgaFrame *f, const Row *r, int n) {
    bool one_life = g_new_mode == MODE_ONE_LIFE;
    draw_page(f, tr(MODES[g_new_mode][2]), false);
    draw_hourglass(f, MIDDLE, 66);
    if (one_life) { draw_flame(f, MIDDLE - 48, 66); draw_flame(f, MIDDLE + 48, 66); }
    draw_text(f, MIDDLE, one_life ? 99 : 104, CENTRE, tr(one_life ? "one_life_warning" : "hourglass_warning"), C_CREAM);
    draw_list(f, 134, 13, r, n);
    draw_foot(f, HINT_Y, HINT_ROOM, false);
}
static void draw_pause(VgaFrame *f, const Row *r, int n) {
    int top, cursor = g_stack[g_depth - 1].cursor;
    bool sand = run_never_stops();
    const char *info = g_note ? g_note : r[cursor].info;
    const SidePicture *s = sand ? ui_side() : NULL;
    int height = sand ? s ? 7 : 5 : n == 6 ? 8 : 7;
    draw_panel(f, PANEL_COLUMNS, height, &top);
    draw_foot(f, top + height * 16 - 14, PANEL_ROOM, false);
    int y = top + 5;
    if (s) {                                    /* the same picture as beside the game; windows without room there have only this one */
        for (int j = 0; j < s->h; j++) for (int i = 0; i < s->w; i++)
            if (s->px[j * s->w + i]) f->px[(y + j) * 320 + MIDDLE - s->w / 2 + i] = s->px[j * s->w + i];
        y += 33;
    }
    draw_text(f, MIDDLE, y, CENTRE, tr(sand && run_hour_runs() ? "title_running" : "title_pause"), C_GOLD);
    draw_list(f, y + 15, sand ? 13 : 12, r, n);
    if (info) draw_text(f, MIDDLE, y + 18 + n * 12, CENTRE, info, C_ORANGE);     /* at most 172 pixels wide */
}
static void draw_leave(VgaFrame *f, const Row *r, int n) {
    int top;
    const char *what = !run_may_save() || !g_saved.valid ? tr("lost") : fill(g_saved.minutes > 1 ? "saved_stays" : "saved_stays_last", shown_level(g_saved.level), g_saved.minutes);
    int height = n > 2 ? 7 : 6;
    draw_panel(f, PANEL_COLUMNS, height, &top);
    draw_foot(f, top + height * 16 - 14, PANEL_ROOM, false);
    draw_text(f, MIDDLE, top + 6, CENTRE, tr("title_leave"), C_GOLD);
    draw_text(f, MIDDLE, strchr(what, '\n') ? top + 21 : top + 26, CENTRE, what, C_CREAM);
    draw_list(f, top + (n > 2 ? 47 : 49), 14, r, n);
}
static void draw_options(VgaFrame *f, const Row *r, int n) {
    enum { LABEL_X = 72, VALUE_X = 192, INFO_Y = 147 };
    int cursor = g_stack[g_depth - 1].cursor;
    draw_page(f, tr("title_options"), in_run());
    for (int i = 0; i < n; i++) {
        bool on = i == cursor, plain = r[i].command == GO_CONTROLS || r[i].command == GO_BACK;
        int y = 41 + i * 11 + (plain ? 5 : 0);
        uint32_t c = row_colour(&r[i], on);
        if (plain) { int w = draw_text(f, MIDDLE, y, CENTRE, r[i].text, c); if (on) draw_swords(f, MIDDLE, y, w, 320, AROUND); continue; }
        int w = draw_text(f, LABEL_X, y, LEFT, r[i].text, c);
        if (on) draw_swords(f, LABEL_X + w / 2, y, w, 320, BEFORE);
        if (r[i].command == SET_VOLUME) { draw_hit_points(f, VALUE_X, y + 1, (setting_int("volume", 100) + VOLUME_STEP / 2) / VOLUME_STEP, 100 / VOLUME_STEP); w = 79; }
        else w = draw_text(f, VALUE_X, y, LEFT, value_text(r[i].command), on ? C_WHITE : C_GOLD);
        if (r[i].command == SET_LANGUAGE) { int flag = draw_flag(f, VALUE_X + w + 5, y - 1, lang_now()->code); w += flag ? flag + 5 : 0; }    /* also for "System" */
        if (!on) continue;
        draw_text(f, VALUE_X - 5, y, RIGHT, "\xE2\x97\x84", C_ORANGE);
        draw_text(f, VALUE_X + w + 5, y, LEFT, "\xE2\x96\xBA", C_ORANGE);
    }
    if (r[cursor].info) draw_text(f, MIDDLE, INFO_Y, CENTRE, r[cursor].info, C_ORANGE);
    else draw_text(f, MIDDLE, INFO_Y, CENTRE, APP_TITLE " " APP_VERSION " - " APP_CREDIT, C_BROWN);
    draw_foot(f, HINT_Y, HINT_ROOM, r[cursor].command != GO_CONTROLS && r[cursor].command != GO_BACK);
}

static void draw_controls(VgaFrame *f) {
    static const struct { const char *what, *key, *pad; } line[] = {        /* the pad's keys: src/host/input.c, pad_default() */
        { "do_run", "< + >", "-" }, { "do_jump", "^", "S" }, { "do_crouch", "v", "E" }, { "do_careful", "key_shift", "WLR" }, { "do_take", "key_shift", "W" },
        { "do_strike", "key_shift", "W" }, { "do_parry", "^", "S" }, { "do_sheathe", "v", "E" }, { "do_time", "_", "N" },
        { "do_restart", "key_restart", NULL }, { "do_save", "key_save", NULL }, { "do_menu", "key_menu", "M" },       /* NULL: a row of the menu */
    };
    enum { LINES = SDL_arraysize(line), LEFT_EDGE = 20, RIGHT_EDGE = 302, WIDEST_GAP = 26, HEAD_Y = 31, PITCH = 11 };
    int columns = input_pad() ? 3 : 2, w[3] = { 0, font_width(tr("keyboard")), font_width(tr("gamepad")) }, all = 0;
    for (int i = 0; i < LINES; i++) {
        int now[3] = { font_width(tr(line[i].what)), draw_keys(NULL, 0, 0, tr(line[i].key)), line[i].pad ? draw_pad(NULL, 0, 0, line[i].pad) : font_width(tr("pad_in_menu")) };
        for (int c = 0; c < columns; c++) w[c] = SDL_max(w[c], now[c]);
    }
    for (int c = 0; c < columns; c++) all += w[c];
    int gap = SDL_min((RIGHT_EDGE - LEFT_EDGE - all) / (columns - 1), WIDEST_GAP), y = HEAD_Y, x[3];     /* every language has the room it needs */
    x[0] = MIDDLE - (all + gap * (columns - 1)) / 2; x[1] = x[0] + w[0] + gap; x[2] = x[1] + w[1] + gap;
    draw_page(f, tr("title_controls"), in_run());
    draw_text(f, x[1], y, LEFT, tr("keyboard"), C_ORANGE);
    if (columns == 3) draw_text(f, x[2], y, LEFT, tr("gamepad"), C_ORANGE);
    for (int i = 0; i < LINES; i++) {
        y += PITCH;
        draw_text(f, x[0], y, LEFT, tr(line[i].what), C_CREAM);
        draw_keys(f, x[1], y - 1, tr(line[i].key));
        if (columns < 3) continue;
        if (line[i].pad) draw_pad(f, x[2], y - 1, line[i].pad); else draw_text(f, x[2], y, LEFT, tr("pad_in_menu"), C_ORANGE);
    }
}

/* The game's own list: 29 bytes per entry, name 25, minutes and frames that were left. The game believes any file; a damaged one ends here
 * before its first impossible entry. */
enum { SCORE_ENTRY = 29, SCORE_NAME = 25, SCORES = 6 };
static int score_count(void) {
    int n = G16(AT(SCORE_COUNT)), i = 0;
    for (; n <= SCORES && i < n; i++) {
        int at = AT(SCORE_LIST) + i * SCORE_ENTRY + SCORE_NAME, minutes = G16(at), frames = G16(at + 2);
        if (minutes >= 1000 || (frames < 1 && minutes != 1) || frames > RUN_MINUTE) break;     /* 1, 0: won after the hour */
    }
    return i;
}
static void draw_scores(VgaFrame *f) {
    enum { SCORE_X = 52, HEAD_Y = 33, PITCH = 10, BEST_Y = 108 };
    int count = score_count(), y = HEAD_Y + PITCH + 1;
    draw_page(f, tr("title_scores"), in_run());
    if (count) draw_text(f, 320 - SCORE_X, HEAD_Y, RIGHT, tr("time_left"), C_ORANGE);
    else draw_text(f, MIDDLE, 66, CENTRE, tr("no_scores"), C_CREAM);
    for (int i = 0; i < count; i++, y += PITCH) {
        char name[SCORE_NAME + 1] = "";
        int at = AT(SCORE_LIST) + i * SCORE_ENTRY, minutes = G16(at + SCORE_NAME);
        for (int k = 0; k < SCORE_NAME - 1 && G8(at + k); k++) name[k] = (char)G8(at + k);
        draw_text(f, SCORE_X, y, LEFT, name, C_CREAM);
        draw_text(f, 320 - SCORE_X, y, RIGHT, clock_text(minutes ? (minutes - 1) * 60 + G16(at + SCORE_NAME + 2) / 12 : 0), C_WHITE);
    }
    draw_text(f, SCORE_X, BEST_Y, LEFT, tr("title_best"), C_GOLD);
    draw_text(f, 320 - SCORE_X, BEST_Y, RIGHT, tr("time_used"), C_ORANGE);
    for (int m = 0; m < MODE_COUNT; m++) {
        int s = stats_best_seconds((RunMode)m);
        draw_text(f, SCORE_X, BEST_Y + 1 + (m + 1) * PITCH, LEFT, tr(MODES[m][0]), C_CREAM);
        draw_text(f, 320 - SCORE_X, BEST_Y + 1 + (m + 1) * PITCH, RIGHT, s ? clock_text(s) : "-", C_WHITE);
    }
    draw_foot(f, HINT_Y, HINT_ROOM, false);
}
static void card_line(VgaFrame *f, int y, const char *key, const char *value, uint32_t colour) {
    draw_text(f, 72, y, LEFT, tr(key), C_CREAM);
    draw_text(f, 248, y, RIGHT, value, colour);
}
static void draw_card(VgaFrame *f, bool won) {
    const RunStats *s = stats_current();
    int best = stats_best_seconds(s->mode);
    bool record = run_counts() && s->total_seconds == best;             /* it was written when the ending began */
    char deaths[16];
    SDL_snprintf(deaths, sizeof deaths, "%d", s->deaths);
    draw_page(f, tr(won ? "title_card" : "title_lost"), !won);
    card_line(f, won ? 42 : 48, "card_mode", tr(MODES[s->mode][0]), C_WHITE);
    if (won) {
        card_line(f, 54, "card_time", clock_text(s->total_seconds), C_WHITE);
        card_line(f, 66, "card_deaths", deaths, C_WHITE);
        card_line(f, 78, "card_best", record ? tr("card_record") : best ? clock_text(best) : "-", record ? C_GOLD : C_WHITE);
    } else {
        card_line(f, 60, "card_reached", fill("level", shown_level(G16(AT(LEVEL))), 0), C_WHITE);
        card_line(f, 72, "card_time", clock_text(s->total_seconds), C_WHITE);
    }
    for (int i = 0; i < 12; i++) {              /* 13 and 14 belong to the last level of the story, which the game calls 12 */
        int x = i < 6 ? 40 : 176, y = 95 + i % 6 * 11, t = s->level_seconds[i + 1];
        if (i == 11) t += s->level_seconds[13] + s->level_seconds[14];
        draw_text(f, x, y, LEFT, fill("level", i + 1, 0), C_ORANGE);
        draw_text(f, x + 104, y, RIGHT, t ? clock_text(t) : "-", C_CREAM);
    }
    draw_foot(f, HINT_Y, HINT_ROOM, false);
}

void menu_draw(VgaFrame *f) {
    Row r[MAX_ROWS];
    Page p = menu_page();
    int n = rows(p, r);
    switch (p) {
    case PAGE_NONE: break;
    case PAGE_MAIN: draw_main(f, r, n); break;
    case PAGE_MODES: draw_modes(f, r, n); break;
    case PAGE_WARNING: draw_warning(f, r, n); break;
    case PAGE_OPTIONS: draw_options(f, r, n); break;
    case PAGE_CONTROLS: draw_controls(f); break;
    case PAGE_SCORES: draw_scores(f); break;
    case PAGE_PAUSE: draw_pause(f, r, n); break;
    case PAGE_LEAVE: case PAGE_EXIT: draw_leave(f, r, n); break;
    case PAGE_CARD: draw_card(f, true); break;
    case PAGE_LOST: draw_card(f, false); break;
    }
}
