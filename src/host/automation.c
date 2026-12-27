/* Automated runs, controlled by environment variables (see also main.c):
 *   POP_INPUT=<file>          lines "<ms> down|up|press <keys>", keys as in input.c ("a", "ctrl+a"; press = 80 ms); "pad:<control>"
 *                             instead of keys drives a virtual gamepad ("down pad:attach" first); "down away" = the window loses the
 *                             focus, "up away" = it gets it back; "poke REM_MIN=0001" writes a variable of the game (ui/addresses.h, or @ and its offset; two digits
 *                             = byte); "type <text>" = text from the player's keyboard, for the name in the high score list; "#" starts a comment
 *   POP_CAPTURE=<dir>         PNG pictures frame_<ms>.png, at the times of POP_CAPTURE_AT=<ms,ms,...> or every POP_CAPTURE_EVERY=<ms>
 *   POP_CAPTURE_FINAL=<WxH>   also final_<ms>.png: the picture as a window of that size shows it (filter, aspect)
 *   POP_CAPTURE_MEM=1         also mem_<ms>.bin: the first megabyte of memory (to find variables)
 *   POP_DURATION=<ms>         exit after that much virtual time
 *   POP_AUDIO_DUMP=<wav>      the mixed sound
 *   POP_HASHLOG=<file>        one line of machine state every 50 ms, to compare two runs or two engines
 *   POP_TESTCARD=1|2          show a colour test picture (1) or a text screen (2) instead of running the game */
#include "host.h"
#include <stdio.h>
#include <stdlib.h>

enum { PRESS_MS = 80, HASH_MS = 50 };

/* ---- input script ---- */
typedef struct { uint64_t ms; int order; bool down, text; char what[40]; } Step;
static Step *g_steps;
static int g_step_count, g_step;
static bool g_uses_pad;

static void add_step(uint64_t ms, bool down, const char *what) {
    g_steps = realloc(g_steps, (size_t)(g_step_count + 1) * sizeof *g_steps);
    Step *s = &g_steps[g_step_count];
    s->ms = ms; s->order = g_step_count++; s->down = down; s->text = false;
    SDL_strlcpy(s->what, what, sizeof s->what);
}
static int step_order(const void *a, const void *b) {
    const Step *x = a, *y = b;
    return x->ms != y->ms ? (x->ms < y->ms ? -1 : 1) : x->order - y->order;
}
static void load_script(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) fatal("cannot read the input script %s", path);
    char line[200], verb[16], what[40];
    for (int n = 1; fgets(line, sizeof line, f); n++) {
        unsigned long long ms;
        int keys[KEY_COMBO];
        line[strcspn(line, "#")] = 0;
        int got = sscanf(line, "%llu %15s %39s", &ms, verb, what);
        if (got <= 0) continue;
        if (got == 3 && !strcmp(verb, "poke") && strchr(what, '=')) { add_step(ms, true, what); continue; }
        if (got == 3 && !strcmp(verb, "type")) { add_step(ms, true, what); g_steps[g_step_count - 1].text = true; continue; }
        bool press = !strcmp(verb, "press"), pad = !SDL_strncasecmp(what, "pad:", 4), known = pad || !strcmp(what, "away") || input_parse_keys(what, keys);
        if (got != 3 || (!press && strcmp(verb, "down") && strcmp(verb, "up")) || !known)
            fatal("%s:%d: cannot understand '%s'", path, n, SDL_strtok_r(line, "\r\n", &(char *){ NULL }));
        g_uses_pad |= pad;
        add_step(ms, press || !strcmp(verb, "down"), what);
        if (press) add_step(ms + PRESS_MS, false, what);
    }
    fclose(f);
    if (g_step_count) qsort(g_steps, (size_t)g_step_count, sizeof *g_steps, step_order);
    log_msg("automation: %d input steps from %s", g_step_count, path);
}
static uint64_t step_time(int i) { return g_steps[i].ms / 1000 * ICOUNT_HZ + g_steps[i].ms % 1000 * ICOUNT_HZ / 1000; }
static void on_script(uint64_t when) {
    for (; g_step < g_step_count && step_time(g_step) <= when; g_step++) {
        const Step *s = &g_steps[g_step];
        int keys[KEY_COMBO];
        const char *value = strchr(s->what, '=');
        if (s->text) { input_event(&(SDL_Event){ .text = { .type = SDL_EVENT_TEXT_INPUT, .text = s->what } }); continue; }
        if (value) {
            char name[32];
            SDL_strlcpy(name, s->what, SDL_min(sizeof name, (size_t)(value - s->what) + 1));
            uint16_t at = name[0] == '@' ? (uint16_t)strtoul(name + 1, NULL, 16) : address_of(name), v = (uint16_t)strtoul(value + 1, NULL, 16);
            if (at == 0xFFFF) { log_msg("automation: no address for '%s'", name); continue; }
            if (strlen(value + 1) > 2) G16_SET(at, v); else G8_SET(at, v);
            continue;
        }
        if (!SDL_strncasecmp(s->what, "pad:", 4)) {
            if (!input_test_pad(s->what + 4, s->down)) log_msg("automation: '%s' failed", s->what);
            continue;
        }
        if (!strcmp(s->what, "away")) {
            input_event(&(SDL_Event){ .type = s->down ? SDL_EVENT_WINDOW_FOCUS_LOST : SDL_EVENT_WINDOW_FOCUS_GAINED });
            continue;
        }
        int n = input_parse_keys(s->what, keys);
        for (int i = 0; i < n; i++) input_key(keys[s->down ? i : n - 1 - i], SRC_SCRIPT, s->down);
    }
    if (g_step < g_step_count) event_at(EV_SCRIPT, step_time(g_step));
}

/* ---- captures ---- */
static const char *g_capture_dir;
static uint64_t *g_capture_at, g_capture_every;
static int g_capture_count, g_capture_next, g_final_w, g_final_h;

static void capture(uint64_t ms) {
    static VgaFrame f;
    char path[1200];
    host_picture(&f);
    SDL_snprintf(path, sizeof path, "%s/frame_%06llu.png", g_capture_dir, (unsigned long long)ms);
    png_save(path, f.px, f.w, f.h, f.w);
    if (SDL_getenv("POP_CAPTURE_MEM")) {
        SDL_snprintf(path, sizeof path, "%s/mem_%06llu.bin", g_capture_dir, (unsigned long long)ms);
        FILE *m = fopen(path, "wb");
        if (m) { fwrite(M, 1, 0x100000, m); fclose(m); }
    }
    if (!g_final_w) return;
    SDL_Surface *s = window_compose(&f, ui_side(), g_final_w, g_final_h);
    if (!s) { log_msg("automation: no final picture: %s", SDL_GetError()); return; }
    SDL_snprintf(path, sizeof path, "%s/final_%06llu.png", g_capture_dir, (unsigned long long)ms);
    png_save(path, s->pixels, s->w, s->h, s->pitch / 4);
    SDL_DestroySurface(s);
}
static int time_order(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}
static void capture_open(void) {
    const char *at = SDL_getenv("POP_CAPTURE_AT"), *every = SDL_getenv("POP_CAPTURE_EVERY"), *final = SDL_getenv("POP_CAPTURE_FINAL");
    g_capture_dir = SDL_getenv("POP_CAPTURE");
    if (!g_capture_dir) return;
    if (!SDL_CreateDirectory(g_capture_dir)) fatal("cannot create %s: %s", g_capture_dir, SDL_GetError());
    if (every) g_capture_every = strtoull(every, NULL, 10);
    for (char *end; at && *at; at = *end == ',' ? end + 1 : end) {
        uint64_t ms = strtoull(at, &end, 10);
        if (end == at) fatal("POP_CAPTURE_AT: not a list of times: %s", at);
        g_capture_at = realloc(g_capture_at, (size_t)(g_capture_count + 1) * sizeof *g_capture_at);
        g_capture_at[g_capture_count++] = ms;
    }
    if (g_capture_count) qsort(g_capture_at, (size_t)g_capture_count, sizeof *g_capture_at, time_order);
    if (final && SDL_sscanf(final, "%dx%d", &g_final_w, &g_final_h) != 2) fatal("POP_CAPTURE_FINAL: expected <width>x<height>");
}

/* ---- sound file: 16-bit stereo ---- */
static FILE *g_wav;
static uint32_t g_wav_bytes;
static void wav_header(void) {
    uint32_t rate = AUDIO_RATE, head[11] = { 0x46464952, 36 + g_wav_bytes, 0x45564157, 0x20746D66, 16, 2 << 16 | 1, rate, rate * 4, 16 << 16 | 4, 0x61746164, g_wav_bytes };
    fseek(g_wav, 0, SEEK_SET);
    fwrite(head, 4, 11, g_wav);
    fseek(g_wav, 0, SEEK_END);
}
void automation_audio(const float *stereo, int frames) {
    if (!g_wav) return;
    for (int i = 0; i < frames * 2; i++) {
        int16_t s = (int16_t)SDL_lroundf(SDL_clamp(stereo[i], -1.0f, 1.0f) * 32767);
        fwrite(&s, 2, 1, g_wav);
    }
    g_wav_bytes += (uint32_t)frames * 4;
}

/* ---- state log ---- */
static FILE *g_hashlog;
static void hash_line(uint64_t ms) {            /* memory below 640 KB; video memory and DAC */
    uint32_t mem = crc32_update(0, M, 0xA0000), video = crc32_update(crc32_update(0, M + 0xA0000, 0x20000), vga_dac(), 768);
    fprintf(g_hashlog, "%llu %llu %04x:%04x ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x sp=%04x ds=%04x es=%04x ss=%04x fl=%04x mem=%08x video=%08x\n",
            (unsigned long long)ms, (unsigned long long)cpu_now(), R.cs, R.ip, R.a.x, R.b.x, R.c.x, R.d.x, R.si, R.di, R.bp, R.sp, R.ds, R.es, R.ss,
            flags_get(), mem, video);
}

/* ---- interface ---- */
static uint64_t g_duration;
void automation_open(void) {
    const char *v;
    if ((v = SDL_getenv("POP_DURATION"))) g_duration = strtoull(v, NULL, 10);
    if ((v = SDL_getenv("POP_INPUT"))) load_script(v);
    if ((v = SDL_getenv("POP_HASHLOG")) && !(g_hashlog = fopen(v, "w"))) fatal("cannot write %s", v);
    if ((v = SDL_getenv("POP_AUDIO_DUMP"))) {
        if (!(g_wav = fopen(v, "wb"))) fatal("cannot write %s", v);
        wav_header();
    }
    capture_open();
}
bool automation_uses_pad(void) { return g_uses_pad; }
void automation_start(void) {
    event_bind(EV_SCRIPT, on_script);
    if (g_step_count) event_at(EV_SCRIPT, step_time(0));
}
void automation_tick(uint64_t ms) {
    if (g_hashlog && ms % HASH_MS == 0) hash_line(ms);
    if (g_capture_dir) {
        bool now = g_capture_every && ms % g_capture_every == 0;
        for (; g_capture_next < g_capture_count && g_capture_at[g_capture_next] <= ms; g_capture_next++) now = true;
        if (now) capture(ms);
    }
    if (g_duration && ms >= g_duration) g_quit = true;
}
void automation_close(void) {
    if (g_wav) { wav_header(); fclose(g_wav); g_wav = NULL; }
    if (g_hashlog) { fclose(g_hashlog); g_hashlog = NULL; }
}

/* ---- test pictures ---- */
bool automation_testcard(void) {
    const char *v = SDL_getenv("POP_TESTCARD");
    if (!v) return false;
    if (atoi(v) == 2) {
        static const char *text = "Requires 512 KBytes of free memory! The quick brown fox jumps over the lazy dog. 0123456789 @[]{}()<>/\\|";
        vga_set_mode(3);
        for (int i = 0; i < 80 * 25; i++) { M[0xB8000 + i * 2] = ' '; M[0xB8001 + i * 2] = 7; }
        for (int i = 0; text[i]; i++) M[0xB8000 + i * 2] = (uint8_t)text[i];
        for (int i = 0; i < 256; i++) { M[0xB8000 + (80 * (4 + i / 32) + i % 32 * 2) * 2] = (uint8_t)i; M[0xB8001 + (80 * (4 + i / 32) + i % 32 * 2) * 2] = (uint8_t)i; }
        static const uint8_t box[3][5] = { { 0xC9, 0xCD, 0xCB, 0xCD, 0xBB }, { 0xBA, 'A', 0xBA, 'z', 0xBA }, { 0xC8, 0xCD, 0xCA, 0xCD, 0xBC } };
        for (int y = 0; y < 3; y++) for (int x = 0; x < 5; x++) M[0xB8000 + ((14 + y) * 80 + x) * 2] = box[y][x];
    } else {                                    /* the 256 default colours, one-pixel patterns, a circle, a frame at the border */
        vga_set_mode(0x13);
        uint8_t *p = M + 0xA0000;
        for (int y = 0; y < 200; y++)
            for (int x = 0; x < 320; x++, p++) {
                int cx = x - 240, cy = y - 100, d = cx * cx * 25 + cy * cy * 36;        /* round on a 4:3 screen */
                *p = 0;
                if (x < 160 && y >= 20 && y < 180) *p = (uint8_t)(y - 20) / 10 * 16 + (uint8_t)(x / 10);
                if (d < 70 * 70 * 36 && d > 67 * 67 * 36) *p = 15;
                if (x >= 200 && x < 280 && y >= 80 && y < 100) *p = (x + y) & 1 ? 15 : 0;
                if (x >= 200 && x < 280 && y >= 100 && y < 120) *p = x & 1 ? 14 : 1;
                if (!x || !y || x == 319 || y == 199) *p = 12;
            }
    }
    while (!g_quit) {                           /* a white column moves one pixel per frame along the bottom */
        if (vga_mode() == 0x13)
            for (int i = 0, x = (int)(host_ms() * 70 / 1000 % 318) + 1; i < 318 * 10; i++) M[0xA0000 + (188 + i / 318) * 320 + 1 + i % 318] = i % 318 + 1 == x ? 15 : 0;
        cpu_idle();
        cpu_poll();
    }
    return true;
}
