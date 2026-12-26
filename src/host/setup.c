/* First start and RecompLauncher setup: copies the files of the player's own game to {data}/game.
 *   pop-re --prepare --game=<zip, folder or PRINCE.EXE>     "progress <0..1> <text>", then exit code 0; 3 = wrong copy ("wrong-input game <reason>"); 4 = cannot write
 *                                                           (again with another copy: that one takes the place of the first)
 *   pop-re --identify --game=<...>                          "identified game <text>" or the same errors
 * PRINCE.EXE is looked for in the zip or folder and two levels below. Only the releases in runtime/versions.c are taken.
 * The sound drivers of 1.4 come from the folder SNDDRVRS next to it; in our copy they are together with all the other files. */
#include "host.h"
#include "../runtime/versions.h"
#include "../ui/lang.h"
#include <stdio.h>
#include <stdlib.h>

enum { OK = 0, WRONG = 3, NO_WRITE = 4, MAX_FILES = 64, MAX_PROGRAMS = 16, MAX_SIZE = 4 << 20 };
typedef struct { char name[16]; uint8_t *data; size_t size; } File;
static File g_files[MAX_FILES];
static int g_count;
static const char *g_reason;                    /* key of the text about the last failure */
static char g_detail[400];

static void clear(void) { while (g_count) SDL_free(g_files[--g_count].data); }
static bool same_name(const char *a, const char *b) { return !SDL_strcasecmp(a, b); }
#define DRIVERS "SNDDRVRS"
static bool driver(const char *name) { return same_name(name, "DSB_PRO.DRV") || same_name(name, "MSB_PRO.DRV") || same_name(name, "PRESET33.DEF"); }
static bool wanted(const char *name) {          /* only what the releases need: no saved games, no other programs, no odd names */
    const char *need;
    for (int i = 0; (need = game_file(V14, i)); i++) if (same_name(name, need)) return true;
    return same_name(name, "PRINCE.EXE");
}
static void add(const char *name, uint8_t *data, size_t size) {         /* takes over data */
    if (!data || g_count == MAX_FILES) { SDL_free(data); return; }
    File *f = &g_files[g_count++];
    SDL_strlcpy(f->name, name, sizeof f->name);
    SDL_strupr(f->name);
    f->data = data; f->size = size;
}
static int version_of(const uint8_t *exe, size_t size) {        /* < 0: not one of the known releases */
    char sha[65];
    sha256_hex(exe, size, sha);
    return version_find(sha);
}

/* ---- inflate (RFC 1951) ---- */
typedef struct { const uint8_t *in, *end; uint32_t bits; int count; bool bad; } Bits;
typedef struct { uint16_t count[16], symbol[288]; } Codes;
static unsigned take(Bits *b, int n) {
    while (b->count < n) {
        if (b->in == b->end) { b->bad = true; return 0; }
        b->bits |= (uint32_t)*b->in++ << b->count;
        b->count += 8;
    }
    unsigned v = b->bits & ((1u << n) - 1);
    b->bits >>= n; b->count -= n;
    return v;
}
static void codes_from(Codes *c, const uint8_t *length, int n) {
    uint16_t place[16] = { 0 };
    memset(c, 0, sizeof *c);
    for (int i = 0; i < n; i++) c->count[length[i]]++;
    c->count[0] = 0;
    for (int i = 1; i < 15; i++) place[i + 1] = place[i] + c->count[i];
    for (int i = 0; i < n; i++) if (length[i]) c->symbol[place[length[i]]++] = (uint16_t)i;
}
static int symbol(Bits *b, const Codes *c) {
    int code = 0, first = 0, at = 0;
    for (int n = 1; n < 16 && !b->bad; n++) {
        code |= (int)take(b, 1);
        if (code - first < c->count[n]) return c->symbol[at + code - first];
        at += c->count[n];
        first = (first + c->count[n]) << 1;
        code <<= 1;
    }
    b->bad = true;
    return 256;
}
static bool dynamic_codes(Bits *b, Codes *lit, Codes *dist) {
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint8_t len[320] = { 0 };
    int nl = (int)take(b, 5) + 257, nd = (int)take(b, 5) + 1, nc = (int)take(b, 4) + 4, i = 0;
    for (int k = 0; k < nc; k++) len[order[k]] = (uint8_t)take(b, 3);
    codes_from(lit, len, 19);
    memset(len, 0, sizeof len);
    while (i < nl + nd && !b->bad) {
        int s = symbol(b, lit), times = 1;
        uint8_t v = (uint8_t)s;
        if (s > 15) {
            v = s == 16 && i ? len[i - 1] : 0;
            times = s == 16 ? 3 + (int)take(b, 2) : s == 17 ? 3 + (int)take(b, 3) : 11 + (int)take(b, 7);
        }
        if (s > 18 || i + times > nl + nd) return false;
        while (times--) len[i++] = v;
    }
    if (nl > 286 || b->bad) return false;
    codes_from(lit, len, nl);
    codes_from(dist, len + nl, nd);
    return true;
}
static bool inflate_raw(const uint8_t *in, size_t in_size, uint8_t *out, size_t size) {
    static const uint16_t len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t len_more[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    Bits b = { in, in + in_size };
    size_t n = 0;
    for (bool last = false; !last && !b.bad;) {
        last = take(&b, 1);
        unsigned kind = take(&b, 2);
        if (kind == 0) {
            b.bits = 0; b.count = 0;            /* at most 7 bits are waiting: the rest of the byte */
            if (b.end - b.in < 4) return false;
            size_t k = b.in[0] | b.in[1] << 8;
            b.in += 4;
            if ((size_t)(b.end - b.in) < k || size - n < k) return false;
            memcpy(out + n, b.in, k);
            b.in += k; n += k;
            continue;
        }
        Codes lit, dist;
        if (kind == 1) {
            uint8_t len[288];
            for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            codes_from(&lit, len, 288);
            memset(len, 5, 30);
            codes_from(&dist, len, 30);
        } else if (kind == 3 || !dynamic_codes(&b, &lit, &dist)) return false;
        for (int s; !b.bad && (s = symbol(&b, &lit)) != 256;) {
            if (s < 256) { if (n == size) return false; out[n++] = (uint8_t)s; continue; }
            if ((s -= 257) > 28) return false;
            size_t len = len_base[s] + take(&b, len_more[s]);
            int d = symbol(&b, &dist), more = d < 4 ? 0 : d / 2 - 1;
            if (d > 29) return false;
            size_t back = (d < 4 ? (size_t)d : (size_t)(2 + (d & 1)) << more) + 1 + take(&b, more);
            if (back > n || size - n < len) return false;
            for (; len--; n++) out[n] = out[n - back];
        }
    }
    return !b.bad && n == size;
}

/* ---- zip ---- */
static unsigned le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }
typedef struct { const uint8_t *entry; const char *path; int length; const char *name; int name_length; } Entry;
static bool next_entry(const uint8_t *z, size_t size, size_t *at, Entry *e) {
    if (*at + 46 > size || le32(z + *at) != 0x02014B50) return false;
    const uint8_t *p = z + *at;
    size_t whole = 46 + (size_t)le16(p + 28) + le16(p + 30) + le16(p + 32);
    if (*at + whole > size) return false;
    e->entry = p; e->path = (const char *)p + 46; e->length = (int)le16(p + 28); e->name = e->path;
    for (int i = 0; i < e->length; i++) if (e->path[i] == '/' || e->path[i] == '\\') e->name = e->path + i + 1;
    e->name_length = (int)(e->path + e->length - e->name);
    *at += whole;
    return true;
}
static uint8_t *unpack(const uint8_t *z, size_t size, const Entry *e) {
    unsigned method = le16(e->entry + 10), flags = le16(e->entry + 8);
    size_t packed = le32(e->entry + 20), full = le32(e->entry + 24), at = le32(e->entry + 42);
    if (flags & 1 || (method != 0 && method != 8) || full > MAX_SIZE || at > size || size - at < 30 || le32(z + at) != 0x04034B50) return NULL;
    at += 30 + (size_t)le16(z + at + 26) + le16(z + at + 28);
    if (at > size || size - at < packed || (method == 0 && packed != full)) return NULL;
    uint8_t *out = SDL_malloc(full + 1);
    if (!out) return NULL;
    bool ok = method ? inflate_raw(z + at, packed, out, full) : (memcpy(out, z + at, full), true);
    if (ok && crc32_update(0, out, full) == le32(e->entry + 16)) return out;
    SDL_free(out);
    return NULL;
}
static bool read_zip(const uint8_t *z, size_t size) {
    size_t end = size < 22 ? 0 : size - 22, stop = end > 65535 ? end - 65535 : 0, start;
    while (end > stop && le32(z + end) != 0x06054B50) end--;
    if (size < 22 || le32(z + end) != 0x06054B50) return false;
    start = le32(z + end + 16);
    Entry e, exe = { 0 };
    bool ours = false;
    int programs = 0;
    for (size_t at = start; !ours && programs < MAX_PROGRAMS && next_entry(z, size, &at, &e);) {
        if (e.name_length != 10 || SDL_strncasecmp(e.name, "PRINCE.EXE", 10)) continue;
        programs++;
        uint8_t *data = unpack(z, size, &e);
        if (!data) continue;
        ours = version_of(data, le32(e.entry + 24)) >= 0;
        SDL_free(data);
        if (ours || !exe.entry) exe = e;        /* the first one, or the one that fits */
    }
    if (!exe.entry) return false;
    int folder = (int)(exe.name - exe.path), files = 0;
    for (size_t at = start; files < MAX_FILES && next_entry(z, size, &at, &e);) {
        char name[16];
        int below = (int)(e.name - e.path) - folder;            /* length of the subfolder with its slash */
        if (below < 0 || memcmp(e.path, exe.path, (size_t)folder) || e.name_length > 12) continue;
        if (below && (below != sizeof DRIVERS || SDL_strncasecmp(e.path + folder, DRIVERS, sizeof DRIVERS - 1))) continue;
        SDL_strlcpy(name, e.name, (size_t)e.name_length + 1);
        if (!(below ? driver(name) : wanted(name)) || (same_name(name, "PRINCE.EXE") && e.entry != exe.entry)) continue;
        add(name, unpack(z, size, &e), le32(e.entry + 24));
        files++;
    }
    return true;
}

/* ---- folder ---- */
typedef struct { char found[1024]; int depth; bool ours; } Search;
static SDL_EnumerationResult SDLCALL look(void *user, const char *dir, const char *name) {
    Search *s = user;
    char path[1024];
    SDL_PathInfo info;
    SDL_snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!SDL_GetPathInfo(path, &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY && s->depth < 2) {
        s->depth++;
        SDL_EnumerateDirectory(path, look, s);
        s->depth--;
    } else if (info.type == SDL_PATHTYPE_FILE && same_name(name, "PRINCE.EXE")) {
        size_t n = 0;
        void *data = info.size < MAX_SIZE ? SDL_LoadFile(path, &n) : NULL;
        bool ours = data && version_of(data, n) >= 0;
        SDL_free(data);
        if (ours || !s->found[0]) SDL_strlcpy(s->found, dir, sizeof s->found);
        s->ours = ours;
    }
    return s->ours ? SDL_ENUM_SUCCESS : SDL_ENUM_CONTINUE;
}
static SDL_EnumerationResult SDLCALL load_one(void *user, const char *dir, const char *name) {
    char path[1024];
    SDL_PathInfo info;
    size_t n = 0;                               /* user: not NULL in the folder of the drivers */
    SDL_snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!user && same_name(name, DRIVERS)) SDL_EnumerateDirectory(path, load_one, path);
    else if ((user ? driver(name) : wanted(name)) && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE && info.size < MAX_SIZE) {
        uint8_t *data = SDL_LoadFile(path, &n);
        add(name, data, n);
    }
    return SDL_ENUM_CONTINUE;
}
static bool read_folder(const char *dir) {
    Search s = { "" };
    SDL_EnumerateDirectory(dir, look, &s);
    if (!s.found[0]) return false;
    SDL_EnumerateDirectory(s.found, load_one, NULL);
    return true;
}

/* ---- all together ---- */
static int fail(int code, const char *reason) { g_reason = reason; clear(); return code; }
static int g_found;                             /* the release that read_copy() has read */
static int read_copy(const char *from) {
    char path[1024];
    SDL_PathInfo info;
    bool found = false;
    clear();
    g_detail[0] = 0;
    SDL_strlcpy(path, from ? from : "", sizeof path);
    if (!path[0] || !SDL_GetPathInfo(path, &info)) return fail(WRONG, "setup_no_game");
    size_t n = strlen(path);
    if (info.type == SDL_PATHTYPE_FILE && n > 4 && same_name(path + n - 4, ".EXE")) {
        while (n && !strchr("/\\", path[n - 1])) n--;
        SDL_strlcpy(path + n, ".", sizeof path - n);
        info.type = SDL_PATHTYPE_DIRECTORY;
    }
    if (info.type == SDL_PATHTYPE_DIRECTORY) found = read_folder(path);
    else if (info.size < 256 << 20) {
        uint8_t *z = SDL_LoadFile(path, &n);
        found = z && read_zip(z, n);
        SDL_free(z);
    }
    if (!found) return fail(WRONG, "setup_no_game");
    int exe = -1;
    for (int i = 0; i < g_count; i++) if (same_name(g_files[i].name, "PRINCE.EXE")) exe = i;
    if (exe < 0) return fail(WRONG, "setup_no_game");
    if ((g_found = version_of(g_files[exe].data, g_files[exe].size)) < 0) return fail(WRONG, "setup_version");
    const char *need;
    for (int k = 0; (need = game_file(g_found, k)); k++) {
        bool there = false;
        for (int i = 0; i < g_count; i++) there |= same_name(g_files[i].name, need) && game_data_whole(need, g_files[i].data, g_files[i].size, (int64_t)g_files[i].size);
        if (there) continue;
        if (g_detail[0]) SDL_strlcat(g_detail, ", ", sizeof g_detail);
        SDL_strlcat(g_detail, need, sizeof g_detail);
    }
    return g_detail[0] ? fail(WRONG, "setup_files") : OK;
}
static bool write_file(const char *dir, const File *f) {
    char path[1200];
    SDL_snprintf(path, sizeof path, "%s/%s", dir, f->name);
    SDL_IOStream *s = SDL_IOFromFile(path, "wb");
    if (!s) return false;
    bool ok = SDL_WriteIO(s, f->data, f->size) == f->size;
    return SDL_CloseIO(s) && ok;
}
static int install(void) {                      /* PRINCE.EXE last: it says that the copy is complete */
    char dir[1100];
    SDL_snprintf(dir, sizeof dir, "%s/game", g_data_dir);
    SDL_strlcpy(g_detail, dir, sizeof g_detail);
    if (!SDL_CreateDirectory(dir)) return fail(NO_WRITE, "setup_write");
    char exe[1200];
    SDL_snprintf(exe, sizeof exe, "%s/PRINCE.EXE", dir);
    SDL_RemovePath(exe);                        /* of an earlier copy, perhaps another release */
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < g_count; i++)
        if (same_name(g_files[i].name, "PRINCE.EXE") == (pass == 1) && !write_file(dir, &g_files[i])) return fail(NO_WRITE, "setup_write");
    log_msg("setup: %d files copied to %s", g_count, dir);
    clear();
    return OK;
}
static bool ready(void) {
    char path[1100];
    SDL_snprintf(path, sizeof path, "%s/game/PRINCE.EXE", g_data_dir);
    return SDL_GetPathInfo(path, NULL);
}

int setup_command(bool identify, const char *from) {
    if (!identify && ready() && (!from || !SDL_GetPathInfo(from, NULL))) { puts("progress 1 Already set up"); return OK; }
    if (!identify) puts("progress 0.1 Reading your copy");
    int r = read_copy(from);
    if (r == OK && !identify) { puts("progress 0.6 Copying the files"); r = install(); }
    if (r == OK && identify) printf("identified game Prince of Persia %s (DOS)\n", g_versions[g_found].name);
    else if (r == OK) puts("progress 1 Ready");
    else {
        char text[900];
        lang_force("en");                       /* the launcher has its own language */
        SDL_strlcpy(text, tr_fill(g_reason, g_detail, ""), sizeof text);
        for (char *c = text; *c; c++) if (*c == '\n') *c = ' ';
        printf(r == WRONG ? "wrong-input game %s\n" : "%s\n", text);
    }
    clear();
    fflush(stdout);
    return r;
}

/* ---- first start ---- */
static char g_chosen[1024];
static SDL_AtomicInt g_answer;                  /* 0 = still open, 1 = chosen, 2 = nothing, 3 = no such window on this system */
static void SDLCALL chosen(void *user, const char *const *files, int filter) {
    (void)user; (void)filter;
    bool some = files && files[0];
    if (some) SDL_strlcpy(g_chosen, files[0], sizeof g_chosen);
    if (!files) log_msg("setup: file dialog: %s", SDL_GetError());
    SDL_SetAtomicInt(&g_answer, some ? 1 : files ? 2 : 3);
}
bool setup_ask(void) {                          /* true: the game is in {data}/game */
    static const SDL_DialogFileFilter filters[] = { { "Prince of Persia (*.zip, PRINCE.EXE)", "zip;exe" } };
    if (g_automated || SDL_getenv("POP_HIDDEN") || !SDL_InitSubSystem(SDL_INIT_VIDEO)) return false;
    for (;;) {
        char text[1200], file[64], folder[64], cancel[64];
        SDL_strlcpy(text, tr("setup_ask"), sizeof text);
        SDL_strlcpy(file, tr("setup_file"), sizeof file); SDL_strlcpy(folder, tr("setup_folder"), sizeof folder); SDL_strlcpy(cancel, tr("setup_cancel"), sizeof cancel);
        const SDL_MessageBoxButtonData buttons[] = { { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, file }, { 0, 2, folder }, { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, cancel } };
        const SDL_MessageBoxData box = { SDL_MESSAGEBOX_INFORMATION | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT, NULL, APP_TITLE, text, SDL_arraysize(buttons), buttons, NULL };
        int button = 0;
        if (!SDL_ShowMessageBox(&box, &button) || button < 1) return false;
        SDL_SetAtomicInt(&g_answer, 0);
        if (button == 2) SDL_ShowOpenFolderDialog(chosen, NULL, NULL, NULL, false);
        else SDL_ShowOpenFileDialog(chosen, NULL, NULL, filters, 1, NULL, false);
        while (!SDL_GetAtomicInt(&g_answer)) { SDL_Event e; SDL_WaitEventTimeout(&e, 50); }
        if (SDL_GetAtomicInt(&g_answer) == 2) continue;
        if (SDL_GetAtomicInt(&g_answer) == 3) { message_box(SDL_MESSAGEBOX_ERROR, tr("setup_dialog")); return false; }
        if (read_copy(g_chosen) == OK && install() == OK) return true;
        message_box(SDL_MESSAGEBOX_ERROR, tr_fill(g_reason, g_detail, ""));
    }
}
