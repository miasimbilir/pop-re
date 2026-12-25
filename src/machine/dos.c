/* DOS 5.0 as seen by one program: INT 21h, memory blocks, files, program loading.
 *
 * PRINCE.EXE uses INT 21h AH=02 06 0C 0D 19 25 2F 30 35 3C 3D 3E 3F 40 41 42 43 44 47 48 4A 4C 4E 4F and INT 20h. It also
 * walks and splits the memory control blocks itself, so these are real blocks in emulated memory.
 *
 * Files: only the name part of a path counts. Reads look in the save folder first, then in the game folder. The game
 * folder is never written: a game file is copied to the save folder just before the first write to it.
 * Some files of releases 1.3 and 1.4 come from setup_files.c. */
#include "bios.h"
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_time.h>
#include <stdio.h>
#include <stdlib.h>

#define AX R.a.x
#define BX R.b.x
#define CX R.c.x
#define DX R.d.x
#define AH R.a.b.h
#define AL R.a.b.l
#define BL R.b.b.l
#define DL R.d.b.l

#define MEM_TOP    0xA000
#define PROG_MCB   (PSP_SEG - 1)
#define ENV_SEG    0x07D1                       /* its control block is the first one */
#define PROG_DIR   "PRINCE"                     /* the program sees itself in C:\PRINCE */

enum { E_FUNCTION = 1, E_FILE = 2, E_PATH = 3, E_HANDLES = 4, E_ACCESS = 5, E_HANDLE = 6, E_MCB = 7, E_MEMORY = 8, E_BLOCK = 9,
       E_NO_MORE = 18, E_EXISTS = 80 };

static char g_game_dir[1024], g_save_dir[1024];
static uint16_t g_dta_seg, g_dta_off, g_error;
static uint8_t g_break_check;

/* ---- results ---- */
static int ok(uint16_t ax) { AX = ax; ret_cf(false); return HLE_DONE; }
static int done(void) { ret_cf(false); return HLE_DONE; }                       /* AX unchanged */
static int fail(uint16_t error) { g_error = error; AX = error; ret_cf(true); return HLE_DONE; }

/* ---- console ---- */
static char g_line[256];
static int g_line_len;
static void console_flush(void) {
    if (g_line_len) log_msg("dos: %.*s", g_line_len, g_line);
    g_line_len = 0;
}
static void console_out(uint8_t c) {            /* to the log, and to the screen unless the program swallows INT 10h output */
    if (c == '\n') console_flush();
    else if (c >= 32 && c < 127) { if (g_line_len == sizeof g_line) console_flush(); g_line[g_line_len++] = (char)c; }
    if (rom_owns_vector(0x10)) bios_tty(c);
}
static int g_second_half = -1;                  /* scancode of an extended key whose 0 has been returned already */
static bool console_in(uint8_t *c) {
    uint16_t k;
    if (g_second_half >= 0) { *c = (uint8_t)g_second_half; g_second_half = -1; return true; }
    if (!bios_key(&k, true)) return false;
    *c = (uint8_t)k;
    if (!*c) g_second_half = k >> 8;
    return true;
}
static bool console_ready(void) { uint16_t k; return g_second_half >= 0 || bios_key(&k, false); }

/* ---- host files ---- */
/* Upper-case 8.3 name of the last path component; false if it is not a usable name. */
static bool dos_name(const char *path, char out[13], bool wildcards) {
    const char *name = path;
    for (const char *p = path; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') name = p + 1;
    int n = 0, base = 0, ext = -1;
    for (; *name; name++) {
        char c = *name;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == '.') { if (ext >= 0 || !n) return false; ext = 0; out[n++] = c; continue; }
        if ((uint8_t)c <= ' ' || strchr("\"/\\[]:|<>+=;,", c) || (!wildcards && (c == '*' || c == '?'))) return false;
        if ((uint8_t)c >= 0x7F) c = '_';                        /* keep host names plain ASCII */
        if (ext >= 0 ? ext++ < 3 : base++ < 8) out[n++] = c;    /* longer parts are cut off, as DOS does */
    }
    if (n && out[n - 1] == '.') n--;
    out[n] = 0;
    return n > 0;
}
static SDL_EnumerationResult SDLCALL match_name(void *data, const char *dir, const char *name) {
    char **m = data;                            /* m[0]: wanted name, m[1]: result */
    (void)dir;
    if (SDL_strcasecmp(name, m[0])) return SDL_ENUM_CONTINUE;
    snprintf(m[1], 256, "%s", name);
    return SDL_ENUM_SUCCESS;
}
/* Host path of an existing file, whatever its case. */
static bool host_find(const char *dir, const char *name, char *path, size_t size) {
    SDL_PathInfo info;
    char found[256] = "";
    snprintf(path, size, "%s/%s", dir, name);
    if (SDL_GetPathInfo(path, &info)) return info.type == SDL_PATHTYPE_FILE;
    char *m[2] = { (char *)name, found };
    SDL_EnumerateDirectory(dir, match_name, m);
    if (!found[0]) return false;
    snprintf(path, size, "%s/%s", dir, found);
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
}
static bool find_file(const char *name, char *path, size_t size, bool *in_save) {
    const char *driver = setup_driver(name);
    if (driver) {                               /* flat in our own copy, in a subfolder on the disk of the game */
        char dir[1100];
        snprintf(dir, sizeof dir, "%s/SNDDRVRS", g_game_dir);
        *in_save = false;
        if (host_find(g_game_dir, driver, path, size) || host_find(dir, driver, path, size)) return true;
    }
    *in_save = true;
    if (host_find(g_save_dir, name, path, size)) return true;
    *in_save = false;
    return host_find(g_game_dir, name, path, size);
}
static void file_stamp(const char *path, uint16_t *date, uint16_t *time) {      /* fixed when automated: host dates differ */
    SDL_PathInfo info;
    SDL_DateTime t;
    *date = (1990 - 1980) << 9 | 10 << 5 | 3; *time = 12 << 11;
    if (bios_fixed_clock() || !SDL_GetPathInfo(path, &info) || !SDL_TimeToDateTime(info.modify_time, &t, true) || t.year < 1980) return;
    *date = (uint16_t)((t.year - 1980) << 9 | t.month << 5 | t.day);
    *time = (uint16_t)(t.hour << 11 | t.minute << 5 | t.second / 2);
}

/* ---- open files: PSP handle table -> OpenFile (position, access) -> DiskFile (one host stream per file) ---- */
enum { F_DISK, F_CON, F_NUL };                  /* AUX and PRN behave like NUL */
enum { MAX_FILES = 40, NO_FILE = 0xFF, JFT = 0x18, JFT_SIZE = 20 };
typedef struct {
    int refs;
    char name[13];
    bool in_save, writable;
    uint16_t date, time;
    SDL_IOStream *io;
} DiskFile;
typedef struct {
    int refs;
    uint8_t kind, access;                       /* access: 0 read, 1 write, 2 both */
    uint32_t pos;
    DiskFile *disk;
} OpenFile;
static OpenFile g_files[MAX_FILES];
static DiskFile g_disk[MAX_FILES];

static OpenFile *file_of(uint16_t handle) {
    if (handle >= JFT_SIZE) return NULL;
    uint8_t n = rd8(PSP_SEG, JFT + handle);
    return n < MAX_FILES && g_files[n].refs ? &g_files[n] : NULL;
}
static int free_handle(void) {
    for (int h = 0; h < JFT_SIZE; h++) if (rd8(PSP_SEG, (uint16_t)(JFT + h)) == NO_FILE) return h;
    return -1;
}
static OpenFile *free_file(void) {
    for (int i = 0; i < MAX_FILES; i++) if (!g_files[i].refs) { memset(&g_files[i], 0, sizeof g_files[i]); return &g_files[i]; }
    return NULL;
}
static void disk_close(DiskFile *d) {
    if (d->io && !SDL_CloseIO(d->io)) log_msg("dos: closing %s failed: %s", d->name, SDL_GetError());
    d->io = NULL;
}
static void release(OpenFile *f) {
    if (--f->refs) return;
    if (f->disk && !--f->disk->refs) disk_close(f->disk);
    f->disk = NULL;
}
static uint8_t device_kind(const char *name) {
    static const char *const dev[] = { "NUL", "AUX", "PRN", "COM1", "COM2", "COM3", "COM4", "LPT1", "LPT2", "LPT3", "CLOCK$" };
    char base[13];
    snprintf(base, sizeof base, "%s", name);
    base[strcspn(base, ".")] = 0;
    if (!strcmp(base, "CON")) return F_CON;
    for (int i = 0; i < 11; i++) if (!strcmp(base, dev[i])) return F_NUL;
    return F_DISK;
}

static bool write_whole(const char *path, const void *data, size_t n) {
    SDL_IOStream *out = SDL_IOFromFile(path, "wb");
    if (!out) return false;
    bool good = SDL_WriteIO(out, data, n) == n;
    return SDL_CloseIO(out) && good;
}
/* Before the first change: a game file gets its copy in the save folder, and the stream is opened for writing. */
static bool make_writable(DiskFile *d) {
    char from[1300], to[1300];
    if (d->writable && d->io) return true;
    snprintf(to, sizeof to, "%s/%s", g_save_dir, d->name);
    if (!d->in_save) {
        size_t size;
        void *data = host_find(g_game_dir, d->name, from, sizeof from) ? SDL_LoadFile(from, &size) : NULL;
        bool copied = data && write_whole(to, data, size);
        SDL_free(data);
        if (!copied) { log_msg("dos: cannot copy %s to the save folder: %s", d->name, SDL_GetError()); return false; }
        log_msg("dos: %s copied to the save folder", d->name);
        d->in_save = true;
    } else if (!host_find(g_save_dir, d->name, to, sizeof to)) return false;
    disk_close(d);
    d->io = SDL_IOFromFile(to, "r+b");
    d->writable = d->io != NULL;
    if (!d->io) {
        log_msg("dos: cannot write to %s: %s", to, SDL_GetError());
        d->io = SDL_IOFromFile(to, "rb");
    }
    return d->writable;
}
/* An existing or new file; new and truncated ones are in the save folder. Returns a DOS error code, 0 = fine. */
static uint16_t disk_open(const char *name, bool create, bool must_be_new, DiskFile **out) {
    DiskFile *d = NULL, *unused = NULL;
    char host[1300] = "";
    size_t config_size;
    const void *config = setup_config(name, &config_size);
    bool in_save = false, exists = config || find_file(name, host, sizeof host, &in_save);
    for (int i = 0; i < MAX_FILES; i++)
        if (!g_disk[i].refs) unused = &g_disk[i];
        else if (!strcmp(g_disk[i].name, name)) d = &g_disk[i];
    if (create) {
        if (config) return E_ACCESS;
        if (exists && must_be_new) return E_EXISTS;
        if (!exists || !in_save) snprintf(host, sizeof host, "%s/%s", g_save_dir, name);
        if (d) disk_close(d);
        if (!write_whole(host, "", 0)) { log_msg("dos: cannot create %s: %s", host, SDL_GetError()); return E_ACCESS; }
        in_save = true;
    } else if (!exists) return E_FILE;
    if (!d) {
        if (!(d = unused)) return E_HANDLES;
        memset(d, 0, sizeof *d);
        strcpy(d->name, name);
    }
    if (!d->io) {
        d->in_save = in_save;
        d->writable = false;
        d->io = config ? SDL_IOFromConstMem(config, config_size) : SDL_IOFromFile(host, "rb");
        if (!d->io) { log_msg("dos: cannot open %s: %s", host, SDL_GetError()); return E_ACCESS; }
        file_stamp(host, &d->date, &d->time);
    }
    d->refs++;
    *out = d;
    return 0;
}

static int open_file(const char *path, uint8_t access, bool create, bool must_be_new) {
    char name[13];
    if (!dos_name(path, name, false)) return fail(E_PATH);
    int h = free_handle();
    OpenFile *f = free_file();
    if (h < 0 || !f) return fail(E_HANDLES);
    f->kind = device_kind(name);
    f->access = access & 7;
    if (f->access > 2) return fail(12);
    if (f->kind == F_DISK) {
        uint16_t error = disk_open(name, create, must_be_new, &f->disk);
        if (error == E_FILE) log_msg("dos: open %s: not found", path);
        if (error) return fail(error);
    }
    f->refs = 1;
    wr8(PSP_SEG, (uint16_t)(JFT + h), (uint8_t)(f - g_files));
    return ok((uint16_t)h);
}
static int close_file(uint16_t h) {
    OpenFile *f = file_of(h);
    if (!f) return fail(E_HANDLE);
    wr8(PSP_SEG, (uint16_t)(JFT + h), NO_FILE);
    release(f);
    return done();
}
static int dup_file(uint16_t h, int to) {
    OpenFile *f = file_of(h);
    if (!f) return fail(E_HANDLE);
    if (to < 0) { to = free_handle(); if (to < 0) return fail(E_HANDLES); }
    else if (to >= JFT_SIZE) return fail(E_HANDLE);
    else if (to != h && file_of((uint16_t)to)) close_file((uint16_t)to);
    if (to != h) { f->refs++; wr8(PSP_SEG, (uint16_t)(JFT + to), (uint8_t)(f - g_files)); }
    return ok((uint16_t)to);
}

/* Buffers are contiguous in memory from DS:DX on. */
static uint32_t buffer(uint32_t *n) {
    uint32_t at = LIN(R.ds, DX);
    if (at + *n > 0x100000) *n = 0x100000 - at;
    return at;
}
static int read_file(void) {
    OpenFile *f = file_of(BX);
    uint32_t n = CX, at = buffer(&n);
    if (!f) return fail(E_HANDLE);
    if (f->kind != F_DISK) {
        if (f->kind == F_CON) log_msg("dos: line input from the console is not supported, end of file returned");
        return ok(0);
    }
    if (f->access == 1 || !f->disk->io) return fail(E_ACCESS);
    SDL_SeekIO(f->disk->io, f->pos, SDL_IO_SEEK_SET);
    n = (uint32_t)SDL_ReadIO(f->disk->io, &M[at], n);
    f->pos += n;
    return ok((uint16_t)n);
}
static bool truncate_file(DiskFile *d, uint32_t size) {         /* or extend it with zeros */
    char host[1300];
    uint8_t *data = calloc(1, (size_t)size + 1);
    if (!data || !host_find(g_save_dir, d->name, host, sizeof host)) { free(data); return false; }
    SDL_SeekIO(d->io, 0, SDL_IO_SEEK_SET);
    SDL_ReadIO(d->io, data, size);
    disk_close(d);
    bool good = write_whole(host, data, size);
    free(data);
    d->io = SDL_IOFromFile(host, "r+b");
    return good && d->io;
}
static int write_file(void) {
    OpenFile *f = file_of(BX);
    uint32_t n = CX, at = buffer(&n);
    if (!f) return fail(E_HANDLE);
    if (f->kind == F_CON) { for (uint32_t i = 0; i < n; i++) console_out(M[at + i]); return ok(CX); }
    if (f->kind == F_NUL) return ok(CX);
    if (!f->access || !make_writable(f->disk)) return fail(E_ACCESS);
    if (!CX) return truncate_file(f->disk, f->pos) ? ok(0) : fail(E_ACCESS);
    SDL_SeekIO(f->disk->io, f->pos, SDL_IO_SEEK_SET);
    uint32_t written = (uint32_t)SDL_WriteIO(f->disk->io, &M[at], n);
    if (!SDL_FlushIO(f->disk->io) || written < n) log_msg("dos: write to %s: %u of %u bytes: %s", f->disk->name, written, n, SDL_GetError());
    f->pos += written;
    return ok((uint16_t)written);
}
static int seek_file(void) {
    OpenFile *f = file_of(BX);
    if (!f) return fail(E_HANDLE);
    if (AL > 2) return fail(E_FUNCTION);
    if (f->kind != F_DISK) { DX = 0; return ok(0); }
    uint32_t base = AL == 0 ? 0 : AL == 1 ? f->pos : (uint32_t)SDL_GetIOSize(f->disk->io);
    f->pos = base + ((uint32_t)CX << 16 | DX);                  /* DOS does not check the range */
    DX = (uint16_t)(f->pos >> 16);
    return ok((uint16_t)f->pos);
}

static int ioctl(void) {
    OpenFile *f;
    switch (AL) {
    case 0x00: case 0x01:
        if (!(f = file_of(BX))) return fail(E_HANDLE);
        if (AL == 0) AX = DX = f->kind == F_CON ? 0x80D3 : f->kind == F_NUL ? 0x8084 : 0x0042;      /* disk file on C:, not written */
        return done();
    case 0x06: case 0x07:                       /* input, output status */
        if (!(f = file_of(BX))) return fail(E_HANDLE);
        if (AL == 6 && f->kind == F_CON) AL = console_ready() ? 0xFF : 0;
        else if (AL == 6 && f->kind == F_DISK) AL = f->pos < (uint64_t)SDL_GetIOSize(f->disk->io) ? 0xFF : 0;
        else AL = 0xFF;
        return done();
    case 0x08: return ok(1);                    /* fixed disk */
    case 0x09: DX = 0; return done();           /* local drive */
    case 0x0E: AL = 0; return done();           /* one letter per drive */
    }
    log_msg("unhandled int 21h AX=%04x", AX);
    return fail(E_FUNCTION);
}

static int delete_file(const char *path) {
    char name[13], host[1300];
    bool in_save;
    if (!dos_name(path, name, false)) return fail(E_PATH);
    if (!find_file(name, host, sizeof host, &in_save)) return fail(E_FILE);
    if (!in_save) { log_msg("dos: delete %s refused: it belongs to the game folder", name); return fail(E_ACCESS); }
    return SDL_RemovePath(host) ? done() : fail(E_ACCESS);
}
static int rename_file(const char *from, const char *to) {
    char old_name[13], new_name[13], old_path[1300], new_path[1300];
    bool in_save;
    if (!dos_name(from, old_name, false) || !dos_name(to, new_name, false)) return fail(E_PATH);
    if (find_file(new_name, new_path, sizeof new_path, &in_save)) return fail(E_ACCESS);
    if (!find_file(old_name, old_path, sizeof old_path, &in_save)) return fail(E_FILE);
    snprintf(new_path, sizeof new_path, "%s/%s", g_save_dir, new_name);
    if (!in_save) { log_msg("dos: rename %s refused: it belongs to the game folder", old_name); return fail(E_ACCESS); }
    return SDL_RenamePath(old_path, new_path) ? done() : fail(E_ACCESS);
}
static int file_attributes(const char *path) {
    char name[13], host[1300];
    bool in_save;
    if (AL > 1) return fail(E_FUNCTION);
    if (!dos_name(path, name, false)) return fail(E_PATH);
    if (!find_file(name, host, sizeof host, &in_save)) return fail(E_FILE);
    if (AL == 0) AX = CX = 0x20;                /* archive; setting attributes has no effect */
    return done();
}

/* ---- directory search ---- */
typedef struct { char (*name)[13]; int count, size; } NameList;
static SDL_EnumerationResult SDLCALL collect_name(void *data, const char *dir, const char *name) {
    NameList *l = data;
    char dos[13], path[1300];
    SDL_PathInfo info;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!dos_name(name, dos, false) || SDL_strcasecmp(dos, name)) return SDL_ENUM_CONTINUE;         /* not an 8.3 name */
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) return SDL_ENUM_CONTINUE;
    if (l->count == l->size) {
        l->size = l->size ? l->size * 2 : 64;
        l->name = realloc(l->name, (size_t)l->size * sizeof *l->name);
        if (!l->name) fatal("out of memory");
    }
    strcpy(l->name[l->count++], dos);
    return SDL_ENUM_CONTINUE;
}
static void expand(const char *name, char out[11]) {            /* "AB*.D?T" -> "AB??????D?T" */
    int i = 0;
    memset(out, ' ', 11);
    for (; *name && *name != '.'; name++) if (*name == '*') { while (i < 8) out[i++] = '?'; } else if (i < 8) out[i++] = *name;
    if (*name == '.') for (name++, i = 8; *name; name++) if (*name == '*') { while (i < 11) out[i++] = '?'; } else if (i < 11) out[i++] = *name;
}
static bool matches(const char *pattern, const char *name) {    /* both expanded */
    for (int i = 0; i < 11; i++) if (pattern[i] != '?' && pattern[i] != name[i]) return false;
    return true;
}
static int compare_names(const void *a, const void *b) { return strcmp(a, b); }

/* DTA: +00 drive, +01 pattern (11), +0C attributes, +0D index of the next entry; +15 result. */
static int find_next(void) {
    char pattern[11], name[11], host[1300];
    NameList list = { 0 };
    uint32_t dta = LIN(g_dta_seg, g_dta_off);
    int index = M[dta + 0x0D] | M[dta + 0x0E] << 8, found = -1;
    memcpy(pattern, &M[dta + 1], 11);
    if (M[dta + 0x0C] != 0x08) {                /* a search for the volume label only finds nothing: the disk has none */
        SDL_EnumerateDirectory(g_save_dir, collect_name, &list);
        SDL_EnumerateDirectory(g_game_dir, collect_name, &list);
        if (list.count) qsort(list.name, (size_t)list.count, sizeof *list.name, compare_names);
        for (int i = 0, k = 0; i < list.count && found < 0; i++) {
            if (i && !strcmp(list.name[i], list.name[i - 1])) continue;
            expand(list.name[i], name);
            if (matches(pattern, name) && k++ == index) found = i;
        }
    }
    bool in_save;
    SDL_PathInfo info;
    if (found < 0 || !find_file(list.name[found], host, sizeof host, &in_save) || !SDL_GetPathInfo(host, &info)) { free(list.name); return fail(E_NO_MORE); }
    uint16_t date, time;
    file_stamp(host, &date, &time);
    index++;
    M[dta + 0x0D] = (uint8_t)index; M[dta + 0x0E] = (uint8_t)(index >> 8);
    M[dta + 0x15] = 0x20;
    uint16_t field[4] = { time, date, (uint16_t)info.size, (uint16_t)(info.size >> 16) };
    memcpy(&M[dta + 0x16], field, 8);
    memset(&M[dta + 0x1E], 0, 13);
    strcpy((char *)&M[dta + 0x1E], list.name[found]);
    free(list.name);
    return ok(0);
}
static int find_first(const char *path) {
    char name[13], pattern[11];
    uint32_t dta = LIN(g_dta_seg, g_dta_off);
    if (!dos_name(path, name, true)) return fail(E_PATH);
    expand(name, pattern);
    M[dta] = 3;
    memcpy(&M[dta + 1], pattern, 11);
    M[dta + 0x0C] = (uint8_t)CX;
    M[dta + 0x0D] = M[dta + 0x0E] = 0;
    return find_next();
}

/* ---- memory control blocks: type 'M' / 'Z', owner (0 = free), size in paragraphs ---- */
static uint16_t mcb_owner(uint16_t s) { return rd16(s, 1); }
static uint16_t mcb_size(uint16_t s) { return rd16(s, 3); }
static void mcb_set(uint16_t s, uint8_t type, uint16_t owner, uint16_t size) { wr8(s, 0, type); wr16(s, 1, owner); wr16(s, 3, size); }
static bool mcb_valid(uint16_t s) { return rd8(s, 0) == 'M' || rd8(s, 0) == 'Z'; }
static void merge_free(uint16_t s) {            /* join a free or resized block with the free ones behind it */
    while (rd8(s, 0) == 'M') {
        uint16_t next = (uint16_t)(s + 1 + mcb_size(s));
        if (!mcb_valid(next) || mcb_owner(next)) return;
        mcb_set(s, rd8(next, 0), mcb_owner(s), (uint16_t)(mcb_size(s) + 1 + mcb_size(next)));
    }
}
static void split(uint16_t s, uint16_t size) {
    uint16_t rest = (uint16_t)(mcb_size(s) - size);
    if (!rest) return;
    mcb_set((uint16_t)(s + 1 + size), rd8(s, 0), 0, (uint16_t)(rest - 1));
    mcb_set(s, 'M', mcb_owner(s), size);
    merge_free((uint16_t)(s + 1 + size));
}
static int mcb_broken(uint16_t s) { log_msg("dos: memory control block at %04x destroyed", s); return fail(E_MCB); }

static int allocate(uint16_t want) {
    uint16_t best = 0;
    for (uint16_t s = ENV_SEG - 1;;) {
        if (!mcb_valid(s)) return mcb_broken(s);
        if (!mcb_owner(s)) {
            merge_free(s);
            if (mcb_size(s) >= want) {
                wr16(s, 1, PSP_SEG);
                split(s, want);
                return ok((uint16_t)(s + 1));
            }
            if (mcb_size(s) > best) best = mcb_size(s);
        }
        if (rd8(s, 0) == 'Z') break;
        s = (uint16_t)(s + 1 + mcb_size(s));
    }
    BX = best;
    return fail(E_MEMORY);
}
static int free_block(uint16_t seg) {
    uint16_t s = (uint16_t)(seg - 1);
    if (!mcb_valid(s)) return fail(E_BLOCK);
    wr16(s, 1, 0);
    merge_free(s);
    return done();
}
static int resize_block(uint16_t seg, uint16_t want) {
    uint16_t s = (uint16_t)(seg - 1);
    if (!mcb_valid(s)) return fail(E_BLOCK);
    uint16_t old = mcb_size(s);
    merge_free(s);
    if (mcb_size(s) < want) {
        BX = mcb_size(s);
        split(s, old);
        return fail(E_MEMORY);
    }
    split(s, want);
    return ok(seg);
}

/* ---- program end ---- */
static int terminate(uint8_t code) {
    console_flush();
    for (int i = 0; i < MAX_FILES; i++) if (g_files[i].refs) { g_files[i].refs = 1; release(&g_files[i]); }
    log_msg("dos: program ended with exit code %u at %.3f s", code, (double)cpu_now() / (double)ICOUNT_HZ);
    g_quit = true;
    return HLE_WAIT;                            /* no further instruction of the program runs */
}
static int int20_exit(void) { return terminate(0); }
static int int00_divide(void) {
    log_msg("dos: divide overflow at %04x:%04x", rd16(R.ss, (uint16_t)(R.sp + 2)), rd16(R.ss, R.sp));
    cpu_dump();
    return terminate(0xFF);
}

/* ---- INT 21h ---- */
static const char *text_at(uint16_t seg, uint16_t off, char out[128]) {
    int n = 0;
    while (n < 127 && (out[n] = (char)rd8(seg, (uint16_t)(off + n)))) n++;
    out[n] = 0;
    return out;
}
static int unhandled(void) {
    static uint32_t seen[8];
    if (!(seen[AH >> 5] >> (AH & 31) & 1)) {
        seen[AH >> 5] |= 1u << (AH & 31);
        log_msg("unhandled int 21h AH=%02x (AX=%04x BX=%04x CX=%04x DX=%04x DS=%04x) from %04x:%04x", AH, AX, BX, CX, DX, R.ds,
                rd16(R.ss, (uint16_t)(R.sp + 2)), rd16(R.ss, R.sp));
    }
    return fail(E_FUNCTION);
}

static int int21_dos(void) {
    char a[128], b[128];
    uint8_t c;
    OpenFile *f;
    PcClock t;
    switch (AH) {
    /* console */
    case 0x01: case 0x07: case 0x08:            /* wait for a character; 01 echoes it */
        if (!console_in(&c)) return HLE_WAIT;
        if (AH == 1) console_out(c);
        AL = c;
        return HLE_DONE;
    case 0x02: console_out(DL); AL = DL; return HLE_DONE;
    case 0x06:                                  /* direct output, or input without waiting */
        if (DL != 0xFF) { console_out(DL); AL = DL; return HLE_DONE; }
        c = 0;
        ret_zf(!console_in(&c));
        AL = c;
        return HLE_DONE;
    case 0x09:
        for (uint16_t p = DX; rd8(R.ds, p) != '$'; p++) { console_out(rd8(R.ds, p)); if (p == (uint16_t)(DX - 1)) break; }
        AL = '$';
        return HLE_DONE;
    case 0x0B: AL = console_ready() ? 0xFF : 0; return HLE_DONE;
    case 0x0C:                                  /* empty the keyboard buffer, then function AL */
        bios_flush_keys();
        g_second_half = -1;
        if (AL != 1 && AL != 6 && AL != 7 && AL != 8) { AL = 0; return HLE_DONE; }
        AH = AL;                                /* a waiting function repeats the trap as function AL, without the flush */
        return int21_dos();
    /* drives and directories */
    case 0x0D: return HLE_DONE;                 /* disk reset: nothing is buffered */
    case 0x0E: AL = 5; return HLE_DONE;         /* select drive: always C: */
    case 0x19: AL = 2; return HLE_DONE;
    case 0x36: AX = 8; BX = 0x4000; CX = 512; DX = 0x7FFF; return HLE_DONE;                         /* 64 MB free */
    case 0x3B: return done();
    case 0x47:
        if (DL != 0 && DL != 3) return fail(15);
        for (int i = 0; i < (int)sizeof PROG_DIR; i++) wr8(R.ds, (uint16_t)(R.si + i), PROG_DIR[i]);
        return ok(0x0100);
    case 0x1A: g_dta_seg = R.ds; g_dta_off = DX; return HLE_DONE;
    case 0x2F: R.es = g_dta_seg; BX = g_dta_off; return HLE_DONE;
    case 0x4E: return find_first(text_at(R.ds, DX, a));
    case 0x4F: return find_next();
    /* files */
    case 0x3C: return open_file(text_at(R.ds, DX, a), 2, true, false);
    case 0x5B: return open_file(text_at(R.ds, DX, a), 2, true, true);
    case 0x3D: return open_file(text_at(R.ds, DX, a), AL, false, false);
    case 0x3E: return close_file(BX);
    case 0x3F: return read_file();
    case 0x40: return write_file();
    case 0x41: return delete_file(text_at(R.ds, DX, a));
    case 0x42: return seek_file();
    case 0x43: return file_attributes(text_at(R.ds, DX, a));
    case 0x44: return ioctl();
    case 0x45: return dup_file(BX, -1);
    case 0x46: return dup_file(BX, CX);
    case 0x56: return rename_file(text_at(R.ds, DX, a), text_at(R.es, R.di, b));
    case 0x57:
        if (!(f = file_of(BX))) return fail(E_HANDLE);
        if (f->kind != F_DISK) { if (AL == 0) CX = DX = 0; }
        else if (AL == 0) { CX = f->disk->time; DX = f->disk->date; }
        else { f->disk->time = CX; f->disk->date = DX; }        /* kept until the file is closed */
        return done();
    case 0x68: return file_of(BX) ? done() : fail(E_HANDLE);                                        /* commit: always flushed */
    /* memory */
    case 0x48: return allocate(BX);
    case 0x49: return free_block(R.es);
    case 0x4A: return resize_block(R.es, BX);
    /* system */
    case 0x25: wr16(0, (uint16_t)(AL * 4), DX); wr16(0, (uint16_t)(AL * 4 + 2), R.ds); return HLE_DONE;
    case 0x35: BX = rd16(0, (uint16_t)(AL * 4)); R.es = rd16(0, (uint16_t)(AL * 4 + 2)); return HLE_DONE;
    case 0x2A: bios_clock(&t); CX = (uint16_t)t.year; DX = (uint16_t)(t.month << 8 | t.day); AL = (uint8_t)t.weekday; return HLE_DONE;
    case 0x2C: bios_clock(&t); CX = (uint16_t)(t.hour << 8 | t.minute); DX = (uint16_t)(t.second << 8 | t.hundredth); return HLE_DONE;
    case 0x30: AX = 0x0005; BX = CX = 0; return HLE_DONE;                                           /* version 5.0 */
    case 0x33:                                  /* Ctrl-C checking: stored, but Ctrl-C never interrupts a program here */
        if (AL == 0) DL = g_break_check;
        else if (AL == 1) g_break_check = DL & 1;
        else if (AL == 5) DL = 3;               /* boot drive */
        else return unhandled();
        return HLE_DONE;
    case 0x59: AX = g_error; BX = g_error ? 0x0D05 : 0; R.c.b.h = 1; return HLE_DONE;               /* unknown class, abort */
    case 0x50: return HLE_DONE;
    case 0x51: case 0x62: BX = PSP_SEG; return HLE_DONE;
    case 0x00: return terminate(0);
    case 0x4C: return terminate(AL);
    }
    return unhandled();
}

/* ---- program start ---- */
static void put(uint16_t seg, uint16_t off, const void *data, size_t n) { memcpy(&M[LIN(seg, off)], data, n); }

static void build_psp(const char *cmdline) {
    static const char fcb[16] = { 0, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
    memset(&M[LIN(PSP_SEG, 0)], 0, 256);
    wr16(PSP_SEG, 0x00, 0x20CD);                /* int 20h */
    wr16(PSP_SEG, 0x02, MEM_TOP);
    for (int i = 0; i < 6; i++) wr16(PSP_SEG, (uint16_t)(0x0A + i * 2), rd16(0, (uint16_t)(0x22 * 4 + i * 2)));     /* INT 22h-24h */
    wr16(PSP_SEG, 0x16, PSP_SEG);               /* parent */
    for (uint16_t i = 0; i < JFT_SIZE; i++) wr8(PSP_SEG, (uint16_t)(JFT + i), NO_FILE);
    wr16(PSP_SEG, 0x2C, ENV_SEG);
    wr16(PSP_SEG, 0x32, JFT_SIZE); wr16(PSP_SEG, 0x34, JFT); wr16(PSP_SEG, 0x36, PSP_SEG);
    wr16(PSP_SEG, 0x38, 0xFFFF); wr16(PSP_SEG, 0x3A, 0xFFFF);
    wr16(PSP_SEG, 0x40, 0x0005);
    put(PSP_SEG, 0x50, "\xCD\x21\xCB", 3);
    put(PSP_SEG, 0x5C, fcb, 16); put(PSP_SEG, 0x6C, fcb, 16);

    char tail[128] = "";                        /* starts with the blank after the program name, ends with CR */
    if (*cmdline) snprintf(tail, sizeof tail - 1, "%s%s", *cmdline == ' ' ? "" : " ", cmdline);
    uint8_t n = (uint8_t)strlen(tail);
    wr8(PSP_SEG, 0x80, n);
    put(PSP_SEG, 0x81, tail, n);
    wr8(PSP_SEG, (uint16_t)(0x81 + n), '\r');
}

static void standard_handles(void) {
    static const uint8_t kind[3] = { F_NUL, F_CON, F_NUL }, table[5] = { 1, 1, 1, 0, 2 };           /* aux, con, prn */
    for (int i = 0; i < MAX_FILES; i++) disk_close(&g_disk[i]);
    memset(g_files, 0, sizeof g_files);
    memset(g_disk, 0, sizeof g_disk);
    for (int i = 0; i < 3; i++) { g_files[i].kind = kind[i]; g_files[i].access = 2; }
    for (uint16_t h = 0; h < 5; h++) { wr8(PSP_SEG, (uint16_t)(JFT + h), table[h]); g_files[table[h]].refs++; }
}

void dos_load_program(const char *exe, const char *cmdline) {
    char name[13], path[1300], env[512];
    size_t size;
    bool in_save;
    if (!dos_name(exe, name, false) || !find_file(name, path, sizeof path, &in_save)) fatal("%s not found in %s", exe, g_game_dir);
    uint8_t *file = SDL_LoadFile(path, &size);
    uint16_t h[14];
    if (!file || size < sizeof h) fatal("cannot read %s: %s", path, SDL_GetError());
    memcpy(h, file, sizeof h);
    /* h: signature, bytes in last page, pages, relocations, header paragraphs, min, max, SS, SP, checksum, IP, CS, relocation table */
    uint32_t head = h[4] * 16u, end = h[2] * 512u - (h[1] ? 512u - h[1] : 0u);
    if ((h[0] != 0x5A4D && h[0] != 0x4D5A) || end > size || head > end || h[12] + h[3] * 4u > size) fatal("%s is not a DOS EXE file", path);
    uint32_t image = end - head, paragraphs = 16 + (image + 15) / 16;
    if (PSP_SEG + paragraphs + h[5] > MEM_TOP) fatal("%s is too large", path);

    /* environment block and program block fill the memory up to 640 KB */
    memset(&M[0x600], 0, 0xA0000 - 0x600);
    mcb_set(ENV_SEG - 1, 'M', PSP_SEG, PROG_MCB - ENV_SEG);
    mcb_set(PROG_MCB, 'Z', PSP_SEG, MEM_TOP - PSP_SEG);
    char stem[9] = "";
    for (int i = 0; i < 8 && name[i] && name[i] != '.'; i++) stem[i] = name[i];
    put(PROG_MCB, 8, stem, 8);
    int n = snprintf(env, sizeof env, "COMSPEC=C:\\COMMAND.COM%cPATH=C:\\DOS%cPROMPT=$P$G%c%c\x01%cC:\\" PROG_DIR "\\%s", 0, 0, 0, 0, 0, name) + 1;
    put(ENV_SEG, 0, env, (size_t)n);

    build_psp(cmdline);
    standard_handles();
    g_dta_seg = PSP_SEG; g_dta_off = 0x80;
    g_error = 0; g_second_half = -1; g_line_len = 0; g_break_check = 0;

    put(IMAGE_SEG, 0, file + head, image);
    for (unsigned i = 0; i < h[3]; i++) {
        uint16_t r[2];
        memcpy(r, file + h[12] + i * 4, 4);     /* offset, segment */
        uint16_t seg = (uint16_t)(IMAGE_SEG + r[1]);
        wr16(seg, r[0], (uint16_t)(rd16(seg, r[0]) + IMAGE_SEG));
    }
    SDL_free(file);

    AX = BX = 0;
    CX = 0x00FF;
    DX = R.ds = R.es = PSP_SEG;
    R.ss = (uint16_t)(IMAGE_SEG + h[7]); R.sp = R.di = h[8];
    R.cs = (uint16_t)(IMAGE_SEG + h[11]); R.ip = R.si = h[10];
    R.bp = 0;
    flags_set(0x0202);
    log_msg("dos: %s loaded, %u bytes, entry %04x:%04x, stack %04x:%04x, arguments \"%s\"", path, image, R.cs, R.ip, R.ss, R.sp, cmdline);
}

void dos_init(const char *game_dir, const char *save_dir) {
    snprintf(g_game_dir, sizeof g_game_dir, "%s", game_dir);
    snprintf(g_save_dir, sizeof g_save_dir, "%s", save_dir);
    if (!SDL_CreateDirectory(g_save_dir)) log_msg("dos: cannot create %s: %s", g_save_dir, SDL_GetError());
    hle_register(0x00, int00_divide);
    hle_register(0x20, int20_exit);
    hle_register(0x21, int21_dos);
    hle_register(0x27, int20_exit);
}
