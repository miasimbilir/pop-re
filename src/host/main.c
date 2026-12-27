/* Program start.
 *   pop-re [--game=<dir>] [--data=<dir>] [--version] [words for the DOS command line, e.g. megahit]
 *   pop-re --prepare|--identify --game=<zip, folder or PRINCE.EXE>     see setup.c
 * Data folder:  --data, POP_DATA, RECOMPLAUNCHER_DATA, runs/data in a source tree, else "recompdata" next to the program;
 *               for PoP RE.app ~/Library/Application Support/PoP RE (a file written into the app would break its signature).
 * Game folder:  --game, POP_GAME, {data}/game, original/v10/game.
 * POP_AUTO=1 (no window, sound or waiting), POP_ENGINE=interp, POP_ARGS=<DOS command line>, POP_EXE=<name>, POP_LOG=<file>;
 * POP_CLOCK=fixed (date and time as in automated runs); more variables for tests are in automation.c. */
#include "host.h"
#include "../runtime/versions.h"
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

char g_data_dir[1024];
char g_save_dir[1100];
static char g_game_dir[1024], g_dos_args[128];

#define SOURCE_TREE_GAME "original/v10/game"

static bool exists(const char *dir, const char *name) {
    char path[1200];
    SDL_snprintf(path, sizeof path, "%s/%s", dir, name);
    return SDL_GetPathInfo(path, NULL);
}
static void set_dir(char out[1024], const char *path) {
    SDL_strlcpy(out, path, 1024);
    for (size_t n = strlen(out); n > 1 && strchr("/\\", out[n - 1]) && out[n - 2] != ':'; n--) out[n - 1] = 0;
}
static const char *option(int argc, char **argv, const char *name) {    /* --name=value */
    size_t n = strlen(name);
    for (int i = 1; i < argc; i++) if (!strncmp(argv[i], name, n) && argv[i][n] == '=') return argv[i] + n + 1;
    return NULL;
}

/* A file or folder in dir; upper and lower case are the same, on Linux too. */
static SDL_PathType find_in(const char *dir, const char *name, char *path, size_t size) {
    SDL_PathInfo info;
    int n = 0;
    SDL_snprintf(path, size, "%s/%s", dir, name);
    if (SDL_GetPathInfo(path, &info)) return info.type;
    char **found = SDL_GlobDirectory(dir, name, SDL_GLOB_CASEINSENSITIVE, &n);
    if (n) SDL_snprintf(path, size, "%s/%s", dir, found[0]);
    SDL_free(found);
    return n && SDL_GetPathInfo(path, &info) ? info.type : SDL_PATHTYPE_NONE;
}
static bool file_in(const char *dir, const char *name, char *path, size_t size) { return find_in(dir, name, path, size) == SDL_PATHTYPE_FILE; }
bool host_drivers_dir(char *path, size_t size) { return find_in(g_game_dir, "SNDDRVRS", path, size) == SDL_PATHTYPE_DIRECTORY; }

static void find_data_dir(const char *arg) {
    const char *base = SDL_GetBasePath();
    char next_to_program[1024];
    SDL_snprintf(next_to_program, sizeof next_to_program, "%srecompdata", base ? base : "");
    const char *dir = arg ? arg : SDL_getenv("POP_DATA");
    if (!dir) dir = SDL_getenv("RECOMPLAUNCHER_DATA");
    if (!dir && exists(SOURCE_TREE_GAME, "PRINCE.EXE")) dir = "runs/data";
#ifdef __APPLE__
    char *support = !dir && base && strstr(base, ".app/Contents/") ? SDL_GetPrefPath(NULL, APP_TITLE) : NULL;
    if (support) dir = support;
#endif
    set_dir(g_data_dir, dir ? dir : next_to_program);
#ifdef __APPLE__
    SDL_free(support);
#endif
}
static bool find_game_dir(const char *arg, const char *exe) {
    char in_data[1100], path[1200];
    SDL_snprintf(in_data, sizeof in_data, "%s/game", g_data_dir);
    const char *asked = arg ? arg : SDL_getenv("POP_GAME"), *places[] = { in_data, SOURCE_TREE_GAME };
    if (asked) { set_dir(g_game_dir, asked); return file_in(g_game_dir, exe, path, sizeof path); }
    for (int i = 0; i < 2; i++) if (file_in(places[i], exe, path, sizeof path)) { set_dir(g_game_dir, places[i]); return true; }
    set_dir(g_game_dir, in_data);
    return false;
}

/* Path of a file as the game sees it: first the writable folder, then the game folder. */
bool host_find_file(const char *name, char *path, size_t size) {
    return file_in(g_save_dir, name, path, size) || file_in(g_game_dir, name, path, size);
}

/* The files the game asks for with VGA and a Sound Blaster; it says "insert disk" for ever without them. The last three are the
 * sound drivers of release 1.4, in its folder SNDDRVRS (machine/setup_files.c). */
static const char *const game_files[] = { "DIGISND1.DAT", "DIGISND2.DAT", "DIGISND3.DAT", "FAT.DAT", "GUARD.DAT", "GUARD1.DAT", "GUARD2.DAT",
    "IBM_SND1.DAT", "IBM_SND2.DAT", "KID.DAT", "LEVELS.DAT", "MIDISND1.DAT", "MIDISND2.DAT", "PRINCE.DAT", "PV.DAT", "SHADOW.DAT", "SKEL.DAT",
    "TITLE.DAT", "VDUNGEON.DAT", "VIZIER.DAT", "VPALACE.DAT", "DSB_PRO.DRV", "MSB_PRO.DRV", "PRESET33.DEF" };
const char *game_file(int version, int i) {
    return i < (int)SDL_arraysize(game_files) - (version == V14 ? 0 : 3) ? game_files[i] : NULL;
}
/* Not cut short? An archive begins with the place (32 bits) and size (16 bits) of its index at the end; a driver has two marks and
 * the size of its code, which starts at 100h; the instruments are a number and 16 bytes for each. */
bool game_data_whole(const char *name, const uint8_t *h, size_t head, int64_t size) {
    if (strstr(name, ".DRV")) return head >= 0x9C && !memcmp(h + 0x90, "\x76\x98\x34\x12", 4) && 0x100 + (h[0x9A] | h[0x9B] << 8) <= size;
    if (strstr(name, ".DEF")) return head && h[0] && 1 + h[0] * 16 <= size;
    return head >= 6 && (int64_t)(h[0] | h[1] << 8 | h[2] << 16 | (uint32_t)h[3] << 24) + (h[4] | h[5] << 8) <= size;
}
static bool game_file_whole(const char *name) {
    char path[1200], drivers[1100];
    uint8_t h[0x9C];
    if (!host_find_file(name, path, sizeof path) && !(host_drivers_dir(drivers, sizeof drivers) && file_in(drivers, name, path, sizeof path))) return false;
    SDL_IOStream *f = SDL_IOFromFile(path, "rb");
    size_t head = f ? SDL_ReadIO(f, h, sizeof h) : 0;
    bool whole = game_data_whole(name, h, head, f ? SDL_GetIOSize(f) : 0);
    if (f) SDL_CloseIO(f);
    return whole;
}
static bool game_files_whole(void) {
    char missing[400] = "";
    for (int i = 0; game_file(g_version, i); i++) {
        const char *name = game_file(g_version, i);
        if (game_file_whole(name)) continue;
        if (missing[0]) SDL_strlcat(missing, ", ", sizeof missing);
        SDL_strlcat(missing, name, sizeof missing);
    }
    if (missing[0]) message_box(SDL_MESSAGEBOX_ERROR, tr_fill("box_files", missing, g_game_dir));
    return !missing[0];
}

/* Translated code belongs to one exact executable; any other one runs on the interpreter. False: files of the game are missing. */
static bool choose_engine(const char *exe) {
    char path[1200], sha[65], known[80];
    file_in(g_game_dir, exe, path, sizeof path);
    size_t n = 0;
    void *data = SDL_LoadFile(path, &n);
    if (!data) fatal("cannot read %s: %s", path, SDL_GetError());
    sha256_hex(data, n, sha);
    SDL_free(data);
    const char *env = SDL_getenv("POP_ENGINE");
    bool asked = env && !SDL_strcasecmp(env, "interp"), translated = false;
    int version = version_find(sha);
    g_version_known = version >= 0;
    g_version = g_version_known ? version : V10;
    for (int i = 0; gen_programs[i]; i++) if (!strcmp(gen_programs[i]->sha256, sha)) { g_program = gen_programs[i]; translated = true; }
    g_engine = translated && !asked ? ENGINE_GEN : ENGINE_INTERP;
    log_msg("%s: %zu bytes, SHA-256 %s, version %s, engine: %s", path, n, sha, g_version_known ? g_versions[version].name : "unknown",
            asked ? "interpreter (POP_ENGINE)" : translated ? "translated code" : "interpreter (no translated code)");
    if (g_version_known) return game_files_whole();
    SDL_strlcpy(known, setting_get("accepted_exe", ""), sizeof known);
    if (!strcmp(known, sha)) return true;       /* say it once per executable */
    message_box(SDL_MESSAGEBOX_INFORMATION, tr("box_version"));
    if (!g_automated) setting_set("accepted_exe", sha);
    return true;
}

static bool can_write(const char *dir) {        /* attributes and rights of a folder say little on Windows */
    char path[1200];
    SDL_snprintf(path, sizeof path, "%s/write-test.tmp", dir);
    if (!SDL_CreateDirectory(dir)) return false;
    SDL_IOStream *f = SDL_IOFromFile(path, "wb");
    return f && SDL_CloseIO(f) && SDL_RemovePath(path);
}

static void on_crash(int sig) {
    log_msg("CRASH: signal %d", sig);
    cpu_dump();
    automation_close();
    _Exit(5);
}

/* The plain X11 message box ends a text at its first accented letter when the language of the system is chosen but not installed. */
static void check_locale(void) {
#ifndef _WIN32
    if (!setlocale(LC_CTYPE, "")) setenv("LC_ALL", "C.UTF-8", 1);
    setlocale(LC_CTYPE, "C");
#endif
}

int main(int argc, char **argv) {
    const char *v, *exe = (v = SDL_getenv("POP_EXE")) ? v : "PRINCE.EXE";
    char path[1200];
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--version")) { printf(APP_TITLE " recompiled, version " APP_VERSION "\n"); return 0; }
        if (!strncmp(argv[i], "--", 2)) continue;
        if (g_dos_args[0]) SDL_strlcat(g_dos_args, " ", sizeof g_dos_args);
        SDL_strlcat(g_dos_args, argv[i], sizeof g_dos_args);
    }
    check_locale();
    if ((v = SDL_getenv("POP_ARGS"))) SDL_strlcpy(g_dos_args, v, sizeof g_dos_args);
    g_automated = (v = SDL_getenv("POP_AUTO")) && atoi(v);

    find_data_dir(option(argc, argv, "--data"));
    SDL_snprintf(g_save_dir, sizeof g_save_dir, "%s/saves", g_data_dir);
    bool writable = can_write(g_save_dir);
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--prepare") || !strcmp(argv[i], "--identify")) return setup_command(argv[i][2] == 'i', option(argc, argv, "--game"));
    SDL_snprintf(path, sizeof path, "%s/pop-re-log.txt", g_data_dir);
    log_open((v = SDL_getenv("POP_LOG")) ? v : path);
    signal(SIGSEGV, on_crash); signal(SIGILL, on_crash); signal(SIGFPE, on_crash); signal(SIGABRT, on_crash);
#ifdef SIGBUS
    signal(SIGBUS, on_crash);                   /* most memory errors on macOS */
#endif
    log_msg(APP_TITLE " " APP_VERSION ", data folder %s%s", g_data_dir, writable ? "" : " (NOT WRITABLE)");
    if (!writable) message_box(SDL_MESSAGEBOX_WARNING, tr_fill("box_read_only", g_data_dir, ""));

    bool testcard = SDL_getenv("POP_TESTCARD") != NULL;
    if (!testcard) {
        const char *game = option(argc, argv, "--game");
        if (!find_game_dir(game, exe) && (game || !setup_ask() || !find_game_dir(NULL, exe))) {
            if (!game && !g_automated && !SDL_getenv("POP_HIDDEN")) return 0;            /* the player closed the question */
            message_box(SDL_MESSAGEBOX_INFORMATION, tr_fill("box_no_game", exe, g_game_dir));
            return 1;
        }
        if (!choose_engine(exe)) return 1;
    }

    pic_init(); rom_init(); bios_init(); dos_init(g_game_dir, g_save_dir); pit_init(); kbd_init(); joy_init(); vga_init(); audio_init();
    host_init();
    if (testcard) { host_start(); automation_testcard(); }
    else {
        dos_load_program(exe, g_dos_args);
        if (!g_version_known) version_guess();
        log_msg("start: %04x:%04x, command line '%s'", R.cs, R.ip, g_dos_args);
        host_start();
        cpu_run();
    }
    host_shutdown();
    return 0;
}
