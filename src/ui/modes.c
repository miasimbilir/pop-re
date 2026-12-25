/* The four ways to play. The rules are here; ui.c and menu.c ask for them. */
#include "../host/host.h"
#include "menu.h"

static const char *const NAMES[MODE_COUNT] = { "modern", "classic", "hourglass", "onelife" };
static int g_mode = -1;

RunMode run_mode(void) {                        /* before the first run: the mode chosen last time */
    if (!ui_on()) return MODE_MODERN;           /* the original game: nothing is forbidden */
    if (g_mode < 0) {
        const char *v = setting_get("mode", NAMES[MODE_MODERN]);
        g_mode = MODE_MODERN;
        for (int i = 0; i < MODE_COUNT; i++) if (!SDL_strcasecmp(v, NAMES[i])) g_mode = i;
    }
    return (RunMode)g_mode;
}
void run_mode_set(RunMode m) {
    if (m == run_mode()) return;
    g_mode = m;
    setting_set("mode", NAMES[m]);
}
bool run_may_save(void) { return run_mode() == MODE_MODERN; }
bool run_never_stops(void) { return run_mode() >= MODE_HOURGLASS; }
bool run_one_life(void) { return run_mode() == MODE_ONE_LIFE; }

/* 8 bytes: minutes left, frames left in the minute, level, hit points at its start. More than an hour is possible with the cheat keys. */
SavedGame saved_game(void) {
    char path[1300];
    size_t n = 0;
    uint8_t *d = host_find_file("PRINCE.SAV", path, sizeof path) ? SDL_LoadFile(path, &n) : NULL;
    SavedGame s = { false, 0, 0 };
    if (d && n >= 8) {
        int points = d[6] | d[7] << 8, frames = d[2] | d[3] << 8;
        s.minutes = d[0] | d[1] << 8; s.level = d[4] | d[5] << 8;
        s.valid = s.level >= 1 && s.level <= 14 && s.minutes >= 1 && s.minutes < 1000 && frames >= 1 && frames <= RUN_MINUTE && points >= 1 && points <= 20;
    }
    SDL_free(d);
    return s;
}
