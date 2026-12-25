/* src/hooks/fixes.c: a corrected function of release 1.0 against the function of 1.1, which no longer has the fault.
 * Usage: fixes_test <PRINCE.EXE of 1.0> <PRINCE.EXE of 1.1> */
#include "support.h"
#include "../src/runtime/versions.h"

enum { STACK = 0x9000, TOP = 0x1000 };
bool ui_on(void) { return true; }

static void load(int version, const char *path) {
    static uint8_t f[0x40000];
    FILE *h = fopen(path, "rb");
    if (!h) { printf("cannot read %s\n", path); exit(2); }
    size_t n = fread(f, 1, sizeof f, h);
    fclose(h);
    const uint16_t *w = (const uint16_t *)f, *rel = (const uint16_t *)(f + w[12]);
    memset(M, 0, 0xA0000);
    memcpy(M + IMAGE_SEG * 16, f + w[4] * 16, n - w[4] * 16);
    for (int i = 0; i < w[3]; i++) {
        uint16_t seg = (uint16_t)(IMAGE_SEG + rel[i * 2 + 1]);
        wr16(seg, rel[i * 2], (uint16_t)(rd16(seg, rel[i * 2]) + IMAGE_SEG));
    }
    g_version = version;
    for (int i = 0; gen_programs[i]; i++) if (!strcmp(gen_programs[i]->id, g_versions[version].id)) g_program = gen_programs[i];
}
/* Calls seg:ip with two words on the stack until it returns; false = it did not. */
static bool call(uint16_t seg, uint16_t ip, uint16_t low, uint16_t high, uint16_t ds) {
    memset(&R, 0, sizeof R);
    R.ds = (uint16_t)(IMAGE_SEG + ds); R.ss = STACK; R.sp = TOP;
    push16(high); push16(low); push16(0x8000); push16(0x0010);
    R.cs = (uint16_t)(IMAGE_SEG + seg); R.ip = ip;
    g_countdown = 100000;
    for (int i = 0; i < 1000 && !(R.cs == 0x8000 && R.ip == 0x0010); i++) {
        const GenLeader *l = gen_find(R.cs, R.ip);
        if (!l) return false;
        gen_chunks[l->chunk]();
    }
    return R.cs == 0x8000 && R.sp == TOP;
}
int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: fixes_test <1.0> <1.1>\n"); return 2; }
    int bad = 0, changed = 0, tile[8][16];
    load(V11, argv[2]);
    for (int row = 0; row < 8; row++) for (int col = 0; col < 16; col++)
        tile[row][col] = call(0x0000, 0x6E28, (uint16_t)(row - 3), (uint16_t)(col - 3), 0x1B03) ? R.a.x : -1;
    bool quiet = call(0x0C83, 0x717F, 0, 0, 0x1B03);
    load(V10, argv[1]);
    for (int row = 0; row < 8; row++) for (int col = 0; col < 16; col++) {
        int x = call(0x06CB, 0x00EC, (uint16_t)(row - 3), (uint16_t)(col - 3), 0x1ACE) ? R.a.x : -1;
        if (x != tile[row][col] || x < 0) { bad++; printf("tile row %d column %d: 1.0 %d, 1.1 %d\n", row - 3, col - 3, x, tile[row][col]); }
        changed += row < 3 && col >= 13;
    }
    if (!call(0x0C79, 0x7220, 0, 0, 0x1ACE) || !quiet) { bad++; printf("sound without data: 1.0 or 1.1 did not return at once\n"); }
    printf("fixes_test: 128 tiles (%d corrected) and the missing sound compared, %d different\n", changed, bad);
    return bad != 0;
}
