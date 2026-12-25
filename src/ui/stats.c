/* Statistics of a run for the report card, best times, and the vibration of the gamepad. Everything is read from the game's
 * variables at its events; the game does not notice.
 *
 *   {data}/saves/run.ini       mode and statistics that belong to PRINCE.SAV (saved_* = its contents, to recognise it)
 *   {data}/saves/records.ini   best time per mode in seconds */
#include "../host/host.h"
#include "run.h"
#include <stdio.h>

#define RUN_FILE     "run.ini"
#define RECORDS_FILE "records.ini"
enum { LEVELS = 14 };
enum { MAX_DEATHS = 9999 };
enum { FRAME_PARRY = 0xA1 };                    /* picture of a fighter whose blade has just met the other one */

/* ---- small files ---- */
typedef struct { char key[24]; int value; } IniItem;
typedef struct { const char *name; bool loaded; int count; IniItem item[40]; } IniFile;
static IniFile g_files[] = { { RUN_FILE }, { RECORDS_FILE } };
static bool g_collect;                          /* several keys follow: write once at the end */

static FILE *ini_open(const IniFile *f, const char *mode) {
    char path[1200];
    SDL_snprintf(path, sizeof path, "%s/%s", g_save_dir, f->name);
    return fopen(path, mode);
}
static IniItem *ini_find(IniFile *f, const char *key) {
    for (int i = 0; i < f->count; i++) if (!strcmp(f->item[i].key, key)) return &f->item[i];
    return NULL;
}
static bool our_key(const char *key) {          /* anything else in the file must not take the room of these */
    static const char *const ours[] = { "saved_", "mode", "whole", "deaths", "level", "best_" };
    for (int i = 0; i < (int)SDL_arraysize(ours); i++) if (!strncmp(key, ours[i], strlen(ours[i]))) return true;
    return false;
}
static IniFile *ini_file(const char *name) {
    IniFile *f = SDL_strcmp(name, RUN_FILE) ? &g_files[1] : &g_files[0];
    if (f->loaded) return f;
    f->loaded = true;
    FILE *in = ini_open(f, "rb");
    if (!in) return f;
    char line[120];
    while (f->count < (int)SDL_arraysize(f->item) && fgets(line, sizeof line, in)) {
        IniItem i, *old;
        if (sscanf(line, " %23[a-z0-9_] = %d", i.key, &i.value) != 2 || !our_key(i.key)) continue;
        if ((old = ini_find(f, i.key))) *old = i; else f->item[f->count++] = i;
    }
    fclose(in);
    return f;
}
static void ini_write(const IniFile *f) {
    FILE *out = ini_open(f, "wb");
    if (!out) { log_msg("stats: cannot write %s", f->name); return; }
    for (int i = 0; i < f->count; i++) fprintf(out, "%s=%d\r\n", f->item[i].key, f->item[i].value);
    fclose(out);
}
static int ini_get(const char *file, const char *key, int def) {
    const IniItem *i = ini_find(ini_file(file), key);
    return i ? i->value : def;
}
static void ini_set(const char *file, const char *key, int value) {
    IniFile *f = ini_file(file);
    IniItem *i = ini_find(f, key);
    if (i && i->value == value) return;
    if (!i) {
        if (f->count == (int)SDL_arraysize(f->item)) return;
        i = &f->item[f->count++];
        SDL_strlcpy(i->key, key, sizeof i->key);
    }
    i->value = value;
    if (!g_collect) ini_write(f);
}

/* ---- the run ---- */
static const char *const BEST[MODE_COUNT] = { "best_modern", "best_classic", "best_hourglass", "best_onelife" };
static RunStats g_run;
static int g_level_frames[LEVELS + 1];
static bool g_active, g_starting;
static bool g_whole;                            /* played from level 1 on without cheats: counts for the best time */
static uint64_t g_last_frame;                   /* when the last gameplay frame began */
static struct { int level, left, hp, fall; bool dead, parry, hit; } g_was;  /* at the last gameplay frame */

bool ui_on(void) {                              /* asked at every hook, thousands of times a second in the waiting loops */
    static int on = -1;
    if (on < 0) on = setting_int("ui", !g_automated) != 0;
    return on;
}
bool run_active(void) { return g_active; }
bool run_counts(void) { return g_whole; }
uint64_t run_last_frame(void) { return g_last_frame; }
bool run_in_play(void) { return g_active && !g_run.finished && cpu_now() - g_last_frame < 300 * ICOUNT_PER_MS; }
int run_remaining_frames(void) {
    int minutes = (int16_t)G16(AT(REM_MIN));
    return minutes > 0 ? (minutes - 1) * RUN_MINUTE + G16(AT(REM_TICK)) : 0;
}

bool run_hour_runs(void) {
    int level = G16(AT(LEVEL));
    return (int8_t)G8(AT(KID_ALIVE)) < 0 && G16(AT(REM_MIN)) && level <= 13 && !(level == 13 && G16(AT(LEVEL_DOOR)));
}

/* run.ini <-> statistics; the three words are the clock and the level in PRINCE.SAV */
static void run_store(void) {
    char key[16];
    g_collect = true;
    ini_set(RUN_FILE, "saved_minutes", G16(AT(REM_MIN)));
    ini_set(RUN_FILE, "saved_frames", G16(AT(REM_TICK)));
    ini_set(RUN_FILE, "saved_level", G16(AT(LEVEL)));
    ini_set(RUN_FILE, "mode", run_mode());
    ini_set(RUN_FILE, "whole", g_whole);
    ini_set(RUN_FILE, "deaths", g_run.deaths);
    for (int i = 1; i <= LEVELS; i++) { SDL_snprintf(key, sizeof key, "level%d", i); ini_set(RUN_FILE, key, g_level_frames[i]); }
    g_collect = false;
    ini_write(ini_file(RUN_FILE));
}
static bool run_matches(int minutes, int frames, int level) {
    return ini_get(RUN_FILE, "saved_minutes", -1) == minutes && ini_get(RUN_FILE, "saved_frames", -1) == frames && ini_get(RUN_FILE, "saved_level", -1) == level;
}
static void run_restore(int level) {
    char key[16];
    g_whole = false;
    if (!run_matches(G16(AT(REM_MIN)), G16(AT(REM_TICK)), level)) { log_msg("stats: run.ini does not belong to this saved game"); return; }
    g_whole = ini_get(RUN_FILE, "whole", 0) != 0;
    g_run.deaths = SDL_clamp(ini_get(RUN_FILE, "deaths", 0), 0, MAX_DEATHS);
    for (int i = 1; i <= LEVELS; i++) { SDL_snprintf(key, sizeof key, "level%d", i); g_level_frames[i] = SDL_clamp(ini_get(RUN_FILE, key, 0), 0, RUN_HOUR); }
}

static void begin(int level) {
    g_active = false;
    if (!(g_starting = level > 0)) return;      /* level 0 is the demo */
    memset(&g_run, 0, sizeof g_run);
    memset(g_level_frames, 0, sizeof g_level_frames);
    g_whole = level == 1;
    if (G16(AT(KEEP_TIME))) run_restore(level);
}
static void forget_frame(void) { g_was.hp = g_was.fall = 0; g_was.dead = g_was.parry = g_was.hit = false; }
static void finish(void) {
    if (!g_active || g_run.finished) return;
    stats_current();                            /* the last look at the clock */
    g_run.finished = true;
    if (G16(AT(CHEATS))) g_whole = false;
    log_msg("stats: finished in %d:%02d, %d deaths%s", g_run.total_seconds / 60, g_run.total_seconds % 60, g_run.deaths, g_whole ? "" : ", no record");
    int old = stats_best_seconds(g_run.mode);
    if (g_whole && ui_on() && (!old || g_run.total_seconds < old)) ini_set(RECORDS_FILE, BEST[g_run.mode], g_run.total_seconds);
}

static void rumble(int hp, int fall, bool dead, bool parry, bool hit) {
    bool landed = g_was.fall >= 12 && fall <= 0;                    /* one floor: 15 to 18, two: 24 to 27, death: 33 */
    if (dead && !g_was.dead) input_rumble(1.0f, 0.7f, 450);
    else if (hp < g_was.hp) input_rumble(0.8f, 0.4f, 250);
    else if (landed) input_rumble(0.3f, 0, 90);
    else if (hit && !g_was.hit) input_rumble(0.35f, 0.5f, 120);     /* the opponent was hit */
    else if (parry && !g_was.parry) input_rumble(0, 0.35f, 70);
}
static void frame(void) {
    int level = G16(AT(LEVEL)), left = run_remaining_frames(), hp = G16(AT(HP)), fall = (int8_t)G8(AT(KID_FALL));
    bool dead = (int8_t)G8(AT(KID_ALIVE)) >= 0, parry = G8(AT(KID_FRAME)) == FRAME_PARRY || G8(AT(GUARD_FRAME)) == FRAME_PARRY, hit = (int16_t)G16(AT(GUARD_HP_DELTA)) < 0;
    if (!g_active || g_run.finished) return;
    g_last_frame = cpu_now();
    if (g_was.left > left && g_was.level >= 1 && g_was.level <= LEVELS) g_level_frames[g_was.level] += g_was.left - left;
    if (dead && !g_was.dead) g_run.deaths++;
    if (G16(AT(CHEATS))) g_whole = false;
    rumble(hp, fall, dead, parry, hit);
    g_was.level = level; g_was.left = left; g_was.hp = hp; g_was.fall = fall; g_was.dead = dead; g_was.parry = parry; g_was.hit = hit;
}

int stats_event(HookEvent e) {
    switch (e) {
    case HK_START_GAME: case HK_TITLE: g_active = g_starting = false; break;
    case HK_NEW_GAME: begin(rd16(R.ss, (uint16_t)(R.sp + 4))); break;
    case HK_LEVEL_LOADED: forget_frame();       /* fall through */
    case HK_SCENE_BEGIN:                        /* some levels begin with a cutscene; the clock is set by now */
        if (g_starting) {
            g_starting = false; g_active = true;
            g_was.left = run_remaining_frames(); g_was.level = 0;
        }
        if (e == HK_LEVEL_LOADED && g_active)
            log_msg("stats: level %d after %d s of the hour, deaths %d%s", G16(AT(NEXT_LEVEL)), stats_current()->total_seconds, g_run.deaths, g_whole ? "" : ", no record");
        break;
    case HK_FRAME: frame(); break;
    case HK_SAVED: if (g_active && ui_on() && run_may_save() && rd16(R.ss, (uint16_t)(R.bp - 2))) run_store(); break;
    case HK_ENDING: finish(); break;
    default: break;
    }
    return HOOK_CONTINUE;
}
const RunStats *stats_current(void) {
    if (g_active && !g_run.finished) {
        g_run.mode = run_mode();
        g_run.total_seconds = run_seconds(RUN_HOUR - run_remaining_frames());
        for (int i = 1, sum = 0; i <= LEVELS; i++) {                /* rounded so that they add up to the total */
            int before = run_seconds(sum);
            sum += g_level_frames[i];
            g_run.level_seconds[i] = run_seconds(sum) - before;
        }
    }
    return &g_run;
}
int stats_best_seconds(RunMode m) {
    int s = (unsigned)m < MODE_COUNT ? ini_get(RECORDS_FILE, BEST[m], 0) : 0;
    return s > 0 && s <= 3600 ? s : 0;          /* a damaged file */
}
