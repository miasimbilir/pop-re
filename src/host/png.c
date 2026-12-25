/* CRC-32 and a small PNG writer: palette image when there are at most 256 colours, else RGB; deflate with the fixed
 * Huffman code and one-entry hash matching (game frames shrink to a few KB). */
#include "host.h"
#include <stdio.h>
#include <stdlib.h>

static uint32_t g_crc[8][256];
static void crc_tables(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
        g_crc[0][i] = c;
    }
    for (int i = 0; i < 256; i++) for (int t = 1; t < 8; t++) g_crc[t][i] = g_crc[t - 1][i] >> 8 ^ g_crc[0][g_crc[t - 1][i] & 255];
}
uint32_t crc32_update(uint32_t crc, const void *data, size_t n) {       /* eight bytes per step: the state hash reads 768 KB each time */
    const uint8_t *p = data;
    if (!g_crc[0][1]) crc_tables();
    crc = ~crc;
    for (; n >= 8; n -= 8, p += 8) {
        uint32_t a, b;
        memcpy(&a, p, 4); memcpy(&b, p + 4, 4);
        a ^= crc;
        crc = g_crc[7][a & 255] ^ g_crc[6][a >> 8 & 255] ^ g_crc[5][a >> 16 & 255] ^ g_crc[4][a >> 24]
            ^ g_crc[3][b & 255] ^ g_crc[2][b >> 8 & 255] ^ g_crc[1][b >> 16 & 255] ^ g_crc[0][b >> 24];
    }
    while (n--) crc = crc >> 8 ^ g_crc[0][(crc ^ *p++) & 255];
    return ~crc;
}

/* ---- deflate ---- */
typedef struct { uint8_t *p; size_t n; uint32_t bits; int count; } Bits;
static void put(Bits *b, uint32_t v, int n) {               /* low bit first */
    b->bits |= v << b->count;
    for (b->count += n; b->count >= 8; b->count -= 8, b->bits >>= 8) b->p[b->n++] = (uint8_t)b->bits;
}
static void put_code(Bits *b, uint32_t code, int n) {       /* Huffman codes go in high bit first */
    uint32_t r = 0;
    for (int i = 0; i < n; i++) r |= (code >> i & 1) << (n - 1 - i);
    put(b, r, n);
}
static void put_symbol(Bits *b, int s) {
    if (s < 144) put_code(b, 0x30 + s, 8);
    else if (s < 256) put_code(b, 0x190 + s - 144, 9);
    else if (s < 280) put_code(b, s - 256, 7);
    else put_code(b, 0xC0 + s - 280, 8);
}
static void put_match(Bits *b, int len, int dist) {
    static const uint16_t lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t lextra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    int s = 28;
    while (lbase[s] > len) s--;
    put_symbol(b, 257 + s);
    put(b, (uint32_t)(len - lbase[s]), lextra[s]);
    int e = 0, d = dist - 1;                                /* distance code: two leading bits + the number of further bits */
    while (d >> e > 3) e++;
    if (d < 4) { put_code(b, (uint32_t)d, 5); return; }
    put_code(b, (uint32_t)(2 * e + (d >> e)), 5);
    put(b, (uint32_t)(d & ((1 << e) - 1)), e);
}
static size_t deflate(const uint8_t *in, size_t n, uint8_t *out) {
    static uint32_t seen[1 << 15];                          /* position + 1 of the last occurrence of 4 bytes */
    Bits b = { out, 0, 0, 0 };
    uint32_t s1 = 1, s2 = 0;
    memset(seen, 0, sizeof seen);
    out[0] = 0x78; out[1] = 0x01; b.n = 2;
    put(&b, 3, 3);                                          /* one final block, fixed codes */
    for (size_t i = 0; i < n;) {
        size_t len = 0, from = 0;
        if (i + 4 <= n) {
            uint32_t v;
            memcpy(&v, in + i, 4);
            uint32_t *slot = &seen[v * 2654435761u >> 17];
            from = *slot;
            *slot = (uint32_t)i + 1;
            if (from && i - (from - 1) <= 32768) while (len < 258 && i + len < n && in[from - 1 + len] == in[i + len]) len++;
        }
        if (len >= 4) { put_match(&b, (int)len, (int)(i - (from - 1))); i += len; }
        else put_symbol(&b, in[i++]);
    }
    put_symbol(&b, 256);
    if (b.count) put(&b, 0, 8 - b.count);
    for (size_t i = 0; i < n; i++) { s1 = (s1 + in[i]) % 65521; s2 = (s2 + s1) % 65521; }
    for (int i = 0; i < 4; i++) out[b.n++] = (uint8_t)((s2 << 16 | s1) >> (24 - 8 * i));
    return b.n;
}

static void chunk(FILE *f, const char *type, const uint8_t *data, size_t n) {
    uint32_t crc = crc32_update(crc32_update(0, type, 4), data, n);
    uint8_t h[4] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n };
    uint8_t c[4] = { (uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc };
    fwrite(h, 1, 4, f); fwrite(type, 1, 4, f); fwrite(data, 1, n, f); fwrite(c, 1, 4, f);
}
static int palette_index(uint32_t c, uint32_t pal[256], int *count) {
    static int last;
    if (last < *count && pal[last] == c) return last;
    for (last = 0; last < *count; last++) if (pal[last] == c) return last;
    if (*count == 256) return -1;
    pal[(*count)++] = c;
    return last;
}
bool png_save(const char *path, const uint32_t *argb, int w, int h, int pitch_px) {
    uint32_t pal[256]; int colours = 0;
    size_t row = (size_t)w * 3 + 1, size = row * (size_t)h;
    uint8_t *raw = malloc(size), *out = malloc(size + size / 4 + 64);       /* worst case: 9 bits per byte */
    bool indexed = true;
    for (int y = 0; indexed && y < h; y++) {
        raw[(size_t)y * (size_t)(w + 1)] = 0;               /* filter: none */
        for (int x = 0; x < w; x++) {
            int i = palette_index(argb[(size_t)y * pitch_px + x] & 0xFFFFFF, pal, &colours);
            if (i < 0) { indexed = false; break; }
            raw[(size_t)y * (size_t)(w + 1) + 1 + x] = (uint8_t)i;
        }
    }
    if (indexed) size = (size_t)(w + 1) * (size_t)h;
    else for (int y = 0; y < h; y++) {
        uint8_t *d = raw + (size_t)y * row;
        *d++ = 0;
        for (int x = 0; x < w; x++, d += 3) {
            uint32_t c = argb[(size_t)y * pitch_px + x];
            d[0] = (uint8_t)(c >> 16); d[1] = (uint8_t)(c >> 8); d[2] = (uint8_t)c;
        }
    }
    size_t n = deflate(raw, size, out);
    FILE *f = fopen(path, "wb");
    if (f) {
        uint8_t head[13] = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                             (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h, 8, indexed ? 3 : 2, 0, 0, 0 };
        uint8_t plte[768];
        for (int i = 0; i < colours; i++) { plte[i * 3] = (uint8_t)(pal[i] >> 16); plte[i * 3 + 1] = (uint8_t)(pal[i] >> 8); plte[i * 3 + 2] = (uint8_t)pal[i]; }
        fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
        chunk(f, "IHDR", head, sizeof head);
        if (indexed) chunk(f, "PLTE", plte, (size_t)colours * 3);
        chunk(f, "IDAT", out, n);
        chunk(f, "IEND", head, 0);
        fclose(f);
    } else log_msg("png: cannot write %s", path);
    free(raw); free(out);
    return f != NULL;
}
