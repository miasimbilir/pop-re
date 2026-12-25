/* Pictures from the player's own DAT archives, decoded at run time (format: analysis/GAME_MAP.md, section 7).
 * Archives and pictures are read once and stay in memory: the pixels of a Picture belong to this file, do not free them. */
#include "../host/host.h"
#include "ui.h"

/* ---- archives ---- */
typedef struct Dat { struct Dat *next; char name[16]; const uint8_t *p; size_t n; } Dat;
typedef struct { const uint8_t *p; size_t n; } Bytes;

static uint32_t le(const uint8_t *p, int bytes) { uint32_t v = 0; while (bytes--) v = v << 8 | p[bytes]; return v; }

static const Dat *dat_open(const char *name) {              /* a missing file stays in the list with n = 0 */
    static Dat *list;
    for (const Dat *d = list; d; d = d->next) if (!SDL_strcasecmp(d->name, name)) return d;
    Dat *d = SDL_calloc(1, sizeof *d);
    char path[1300];
    if (!d) return NULL;
    SDL_strlcpy(d->name, name, sizeof d->name);
    d->p = host_find_file(name, path, sizeof path) ? SDL_LoadFile(path, &d->n) : NULL;
    if (!d->p) { d->n = 0; log_msg("art: cannot read %s", name); }
    d->next = list;
    return list = d;
}
/* Header: table offset (4), table size (2). Table: count (2), then id (2), offset (4), size (2) each. A checksum byte comes before the data. */
static Bytes resource(const Dat *d, int id) {
    if (!d || d->n < 8) return (Bytes){ 0 };
    size_t t = le(d->p, 4);
    if (t > d->n - 2) return (Bytes){ 0 };
    for (int left = (int)le(d->p + t, 2); left && t + 10 <= d->n; left--, t += 8) {
        const uint8_t *e = d->p + t + 2;
        size_t at = (size_t)le(e + 2, 4) + 1, n = le(e + 6, 2);
        if ((int)le(e, 2) == id) return at < d->n && n <= d->n - at ? (Bytes){ d->p + at, n } : (Bytes){ 0 };
    }
    return (Bytes){ 0 };
}

/* ---- pictures ---- */
enum { RING = 1024, RING_START = 0x3BE, MAX_SIDE = 640 };
/* Methods: 0 plain, 1 and 2 run length, 3 and 4 back references into a ring buffer. False if the input is too short. */
static bool unpack(int method, Bytes in, uint8_t *out, size_t want) {
    const uint8_t *p = in.p, *end = p + in.n;
    uint8_t ring[RING] = { 0 }, *stop = out + want;
    if (method == 0) { if (in.n < want) return false; memcpy(out, p, want); return true; }
    if (method <= 2)
        while (out < stop) {
            if (end - p < 2) return false;
            int n = (int8_t)*p++;
            if (n < 0) { for (; n && out < stop; n++) *out++ = *p; p++; }
            else for (; n >= 0 && out < stop; n--) { if (p == end) return false; *out++ = *p++; }
        }
    else
        for (unsigned flags = 0, bit = 8, at = RING_START; out < stop; bit++) {
            if (bit == 8) { if (p == end) return false; flags = *p++; bit = 0; }
            bool literal = flags >> bit & 1;
            if (end - p < (literal ? 1 : 2)) return false;
            unsigned from = 0, n = 1;
            if (!literal) { from = p[0] << 8 | p[1]; n = (from >> 10) + 3; p += 2; }
            for (; n && out < stop; n--, at++) *out++ = ring[at % RING] = literal ? *p++ : ring[from++ % RING];
        }
    return true;
}
/* 16 colours, 6 bits per part, at byte 4 of an image list. The opponents' lists are black: their colours are resource 10 of PRINCE.DAT. */
static bool palette(const Dat *d, int list_id, uint32_t pal[16]) {
    Bytes l = resource(d, list_id);
    if (l.n < 52) return false;
    const uint8_t *c = l.p + 4;
    int sum = 0;
    for (int i = 0; i < 48; i++) sum += c[i];
    if (!sum && (l = resource(dat_open("PRINCE.DAT"), 10)).n >= 48) c = l.p;
    pal[0] = 0;
    for (int i = 1; i < 16; i++) {
        pal[i] = 0xFF;
        for (int k = 0; k < 3; k++) { uint32_t v = c[i * 3 + k] & 63; pal[i] = pal[i] << 8 | v << 2 | v >> 4; }
    }
    return true;
}
static bool decode(const Dat *d, int id, int list_id, Picture *out) {
    Bytes in = resource(d, id);
    uint32_t pal[16] = { 0, 0xFFFFFFFFu };                  /* pictures with one bit per pixel are white */
    if (in.n < 7) return false;
    int h = (int)le(in.p, 2), w = (int)le(in.p + 2, 2), flags = (int)le(in.p + 4, 2);
    int bits = flags & 0x8000 ? (flags >> 12 & 7) + 1 : 1, method = flags >> 8 & 15, row = (bits * w + 7) / 8;
    if (!h || !w || h > MAX_SIDE || w > MAX_SIDE || method > 4 || (bits != 1 && bits != 4)) return false;
    if (bits == 4 && !palette(d, list_id, pal)) return false;
    uint8_t *raw = SDL_malloc((size_t)row * h);
    uint32_t *px = SDL_malloc((size_t)w * h * 4);
    bool ok = raw && px && unpack(method, (Bytes){ in.p + 6, in.n - 6 }, raw, (size_t)row * h);
    if (ok) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int col = x * bits / 8, shift = 8 - bits - x * bits % 8;            /* leftmost pixel in the high bits */
        px[y * w + x] = pal[raw[method == 2 || method == 4 ? col * h + y : y * row + col] >> shift & ((1 << bits) - 1)];
    }
    SDL_free(raw);
    if (ok) *out = (Picture){ w, h, px }; else SDL_free(px);
    return ok;
}

bool picture_load(const char *dat, int id, int list_id, Picture *out) {
    static struct Entry { struct Entry *next; const Dat *dat; int id, list; Picture pic; } *cache;
    const Dat *d = dat_open(dat);
    struct Entry *e = cache;
    while (e && (e->dat != d || e->id != id || e->list != list_id)) e = e->next;
    if (!e && (e = SDL_calloc(1, sizeof *e))) {
        *e = (struct Entry){ cache, d, id, list_id };
        cache = e;
        if (!decode(d, id, list_id, &e->pic)) log_msg("art: no picture %d in %s", id, dat);
    }
    *out = e ? e->pic : (Picture){ 0 };
    return out->px != NULL;
}
