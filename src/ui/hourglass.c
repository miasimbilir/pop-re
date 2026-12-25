/* The hourglass beside the picture shows the hour. It is the princess's own hourglass from PV.DAT: seven pictures from full to
 * empty and three of the falling sand. Between two of the seven, the pixels that differ change one small group after the
 * other: the upper sand sinks from the middle, the lower heap grows from the middle, a step every two minutes or so.
 *
 * Nothing here has a clock of its own. Level and stream follow the game's minute and frame counters, so the sand runs
 * exactly while the hour runs. */
#include "../host/host.h"
#include "run.h"
#include <stdlib.h>

enum { STAGES = 7, FIRST_STAGE = 953, STREAMS = 3, FIRST_STREAM = 960, LIST = 950, LATE = 5 * RUN_MINUTE };
enum { NECK_Y = 15, STREAM_X = 8, STREAM_Y = 16, SAND_X = 4, SAND_TOP = 7, SAND_BOTTOM = 24, MAX_PX = 32 * 32 };

typedef struct { uint16_t px; uint8_t stage; float when; } Change;      /* when: part of the hour that is over; colour of stage + 1 */
static Change g_changes[MAX_PX * (STAGES - 1)];
static int g_change_count;
static Picture g_stage[STAGES], g_stream[STREAMS];
static uint32_t g_sand, g_shade;                /* the two colours of the sand */
static uint32_t g_px[MAX_PX];
static SidePicture g_side = { 0, 0, g_px, 0 };
static bool g_on;

/* Order inside one step: from the surface down (or from the ground up), the middle before the edges. */
static int change_key(int px, int w) {
    int y = px / w, dx = SDL_abs(px % w - w / 2);
    return (y < NECK_Y ? y : MAX_PX - y) * 2 + dx / 2;      /* groups are three or more pixels wide: no notches */
}
static int change_order(const void *a, const void *b) {
    const Change *x = a, *y = b;
    int upper = (y->px / g_side.w < NECK_Y) - (x->px / g_side.w < NECK_Y);
    return x->stage != y->stage ? x->stage - y->stage : upper ? upper : change_key(x->px, g_side.w) - change_key(y->px, g_side.w);
}
static bool load(void) {
    static int state;                           /* 0 = not tried, 1 = ready, -1 = not available */
    if (state) return state > 0;
    state = -1;
    for (int i = 0; i < STAGES; i++) if (!picture_load("PV.DAT", FIRST_STAGE + i, LIST, &g_stage[i])) return false;
    for (int i = 0; i < STREAMS; i++) if (!picture_load("PV.DAT", FIRST_STREAM + i, LIST, &g_stream[i])) return false;
    int w = g_side.w = g_stage[0].w, h = g_side.h = g_stage[0].h, n = w * h;
    for (int i = 1; i < STAGES; i++) if (g_stage[i].w != w || g_stage[i].h != h) return false;
    if (n > MAX_PX || w <= 2 * SAND_X || h <= SAND_BOTTOM) return false;
    g_shade = g_stage[0].px[(SAND_TOP + 1) * w + SAND_X];
    g_sand = g_stage[0].px[(SAND_TOP + 1) * w + w / 2];
    for (int s = 0; s + 1 < STAGES; s++)
        for (int i = 0; i < n; i++)
            if (g_stage[s].px[i] != g_stage[s + 1].px[i]) g_changes[g_change_count++] = (Change){ (uint16_t)i, (uint8_t)s };
    qsort(g_changes, (size_t)g_change_count, sizeof *g_changes, change_order);
    /* The hour is divided among the steps by the number of their changes; upper and lower part of a step run side by side. */
    for (int first = 0, end; first < g_change_count; first = end) {
        for (end = first; end < g_change_count && g_changes[end].stage == g_changes[first].stage; end++) {}
        int mid = first;
        while (mid < end && g_changes[mid].px / w < NECK_Y) mid++;
        for (int i = first; i < end; i++) {
            int a = i < mid ? first : mid, b = i < mid ? mid : end, same = i;       /* groups with the same key change together */
            while (same + 1 < b && change_key(g_changes[same + 1].px, w) == change_key(g_changes[i].px, w)) same++;
            float part = (float)(same + 1 - a) / (float)(b - a);
            for (; i <= same; i++) g_changes[i].when = ((float)first + part * (float)(end - first)) / (float)g_change_count;
            i--;
        }
    }
    state = 1;
    return true;
}

static uint32_t mix(uint32_t a, uint32_t b, float t) {
    uint32_t v = 0xFF;
    for (int s = 16; s >= 0; s -= 8) v = v << 8 | (uint32_t)((float)(a >> s & 255) * (1 - t) + (float)(b >> s & 255) * t + 0.5f);
    return v;
}
static void draw(int left, uint32_t *px) {
    int w = g_side.w, n = w * g_side.h, over = RUN_HOUR - left;
    memcpy(px, g_stage[0].px, (size_t)n * 4);
    for (int i = 0; i < g_change_count; i++)
        if (g_changes[i].when * RUN_HOUR <= (float)over) px[g_changes[i].px] = g_stage[g_changes[i].stage + 1].px[g_changes[i].px];
    const Picture *s = &g_stream[over % STREAMS];
    if (left) for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x++) {      /* behind the glass and the heap */
        uint32_t *d = &px[(STREAM_Y + y) * w + STREAM_X + x];
        if (!*d) *d = s->px[y * s->w + x];
    }
    if (left >= LATE) return;                   /* the last five minutes: reddish sand */
    float t = 0.45f + 0.55f * (float)(LATE - left) / LATE;
    uint32_t sand = mix(g_sand, 0xFFF4946Au, t), shade = mix(g_shade, 0xFFB8604Au, t);
    for (int y = SAND_TOP; y <= SAND_BOTTOM; y++) for (int x = SAND_X; x < w - SAND_X; x++) {
        uint32_t *d = &px[y * w + x];
        if (*d == g_sand) *d = sand; else if (*d == g_shade) *d = shade;
    }
}

static bool wanted(void) {
    if (!ui_on() || !run_active() || stats_current()->finished) return false;
    const char *v = setting_get("hourglass", "auto");       /* 0, 1; anything else: as the mode says */
    return !strcmp(v, "0") ? false : !strcmp(v, "1") ? true : run_mode() != MODE_CLASSIC;
}
void hourglass_tick(void) {
    static uint32_t next[MAX_PX];
    static int drawn = -1;
    g_on = wanted() && load();
    if (!g_on) return;
    int left = SDL_clamp(run_remaining_frames(), 0, RUN_HOUR);
    if (left == drawn) return;
    drawn = left;
    draw(left, next);
    size_t size = (size_t)g_side.w * g_side.h * 4;
    if (!memcmp(next, g_px, size)) return;
    memcpy(g_px, next, size);
    g_side.serial++;
}
const SidePicture *ui_side(void) { return g_on ? &g_side : NULL; }
