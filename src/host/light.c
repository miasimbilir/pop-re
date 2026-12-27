/* Torchlight (setting 'torchlight', off by default): the game's finished picture is lit again by the torches that are in it.
 *
 * The game says by its palette rows what a pixel is (2 sword, 3 flame or potion, 5 surroundings, 6 wall, 7 prince, 8 guard, D and E the
 * princess's room), and by the tiles of the room where torches, floors and walls are. From every torch rays go out in the plane
 * of the picture; walls take light away from them step by step, floors nearly at once. Added to that: one soft reflection, the shadows of
 * the prince and the guard, a stone wall behind the dungeon rooms, which are black in the game, and here and there water in its joints.
 *
 * Nothing goes back into the game: it reads the screen, the palette and the level, and it runs on the virtual clock.
 *
 * The rays are followed only when a room or its walls change (a few milliseconds per torch); the rest is done for every picture. */
#include "host.h"
#include <math.h>                               /* sqrtf becomes one instruction, SDL_sqrtf a call */

enum { W = 320, H = 200, ROOM_H = 192, N = W * ROOM_H, TILE_W = 32, TILE_H = 63, MAX_LIGHTS = 10,
       DETAIL = 3,                              /* the sharp look gets this many light values per game pixel, each way */
       TICK_MS = 50, DRY = 60 };                /* no water closer than this beside a torch */
enum { T_EMPTY = 0, T_POTION = 10, T_DOOR_LEFT = 16, T_DOOR_RIGHT = 17, T_TORCH = 19, T_WALL = 20, T_ARCH = 23, T_ARCH_END = 26, T_TORCH_RUBBLE = 30 };
enum { ROW_SWORD = 2, ROW_FLAME = 3, ROW_ROOM = 5, ROW_WALL = 6, ROW_PRINCE = 7, ROW_GUARD = 8, ROW_TITLE_1 = 0xB, ROW_TITLE_2 = 0xC, ROW_SCENE_1 = 0xD, ROW_SCENE_2 = 0xE,
       FLAME_1 = 0x31, FLAME_2 = 0x32, WALL_MARK = 0x53, STONE = 0x65 };
typedef enum { NO_LIGHT, IN_ROOM, IN_SCENE } Place;

typedef struct { float x, y, strength, rgb[3]; bool torch; } Light;
typedef struct { int x, y, length, id; } Leak;
static struct { int level, number; bool palace; uint8_t tile[30], kind[30], left[30], right[30]; bool fresh; } g_room;      /* fresh: not lit yet */
static bool g_on, g_forced;                     /* setting; draw again although the game's picture is the same */
static Place g_place;                           /* what the picture that was lit last shows */
static Light g_light[MAX_LIGHTS];
static int g_lights, g_leaks;
static Leak g_leak[2];
static uint64_t g_last_ms;

static uint8_t g_idx[W * H], g_before[N];       /* colour numbers now, and in the picture before */
static uint32_t g_low[W * H];                   /* the lit picture, one colour per game pixel */
static uint32_t g_fine[W * DETAIL * H * DETAIL];
static uint8_t g_black[N], g_wall[N], g_sky[N], g_floor[N];     /* g_black: 1 empty, 2 a black dot in a drawing; g_wall: 1 our stone, 2 water on it */
static float g_stone[N], g_stone_bright = 1;    /* brightness of the stone wall, of the stone that the level uses */
static float g_albedo[3][N], g_own[3][N], g_ambient[N], g_haze[N];      /* colour that is lit, light of its own */
static float g_walls[N], g_stop[N], g_stop_used[N];     /* light lost per step: in walls as last seen, in all, when the rays were followed */
static float g_seen[MAX_LIGHTS][N], g_dx[MAX_LIGHTS][N], g_dy[MAX_LIGHTS][N];   /* light that arrives; direction to the light */
static float g_slope_x[N], g_slope_y[N];        /* relief of the drawing */
static float g_sum[3][N], g_relief[N], g_total[N], g_bounce[3][N], g_contact[N], g_cast[N];

static float clamp(float v, float low, float high) { return v < low ? low : v > high ? high : v; }
static float noise(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFF) / 65535;
}
static int row(int i) { return g_idx[i] >> 4; }
static bool is_flame(int i) { return g_idx[i] == FLAME_1 || g_idx[i] == FLAME_2; }
static bool in_front(int i) { int r = row(i); return r == ROW_SWORD || r == ROW_FLAME || r == ROW_PRINCE || r == ROW_GUARD; }       /* it moves, and hides what is behind it */
static bool is_torch(int tile) { return tile == T_TORCH || tile == T_TORCH_RUBBLE; }
static bool has_floor(int tile) { return is_torch(tile) || (tile != T_EMPTY && tile != 9 && tile != 12 && tile != T_WALL && tile < T_ARCH_END); }
static bool palace(int level) { return (level >= 4 && level <= 6) || level == 10 || level == 11 || level == 14; }

/* ---- the room ---- */
static const int JOINT[4] = { 15, 3, 11, 7 };   /* the bricks are 16 x 8, as large as the marks in the game's own pictures, each row shifted */
static bool read_room(void) {                   /* what the game says; false: it is in no room */
    int number = G16(AT(ROOM)), at = AT(LEVEL_DATA), links = at + 0x7A0 + (number - 1) * 4;
    if (number < 1 || number > 24) return false;
    int left = G8(links), right = G8(links + 1), level = G16(AT(LEVEL));
    if (g_room.number != number || g_room.level != level) { SDL_zeroa(g_walls); g_room.fresh = true; }
    g_room.number = number; g_room.level = level; g_room.palace = palace(level);
    bool has_left = left >= 1 && left <= 24, has_right = right >= 1 && right <= 24;
    for (int i = 0; i < 30; i++) {
        g_room.tile[i] = G8(at + (number - 1) * 30 + i) & 31;
        g_room.kind[i] = G8(at + 720 + (number - 1) * 30 + i) >> 5;
        g_room.left[i] = has_left ? G8(at + (left - 1) * 30 + i) & 31 : T_WALL;
        g_room.right[i] = has_right ? G8(at + (right - 1) * 30 + i) & 31 : T_WALL;
    }
    return true;
}
void light_frame_begins(void) { if (g_on) read_room(); }        /* now the screen shows the room that the game's variables name */

static void add_light(float x, float y, bool torch, float strength, const float rgb[3]) {
    if (g_lights == MAX_LIGHTS) return;
    Light *l = &g_light[g_lights++];
    l->x = x; l->y = y; l->torch = torch; l->strength = strength;
    memcpy(l->rgb, rgb, sizeof l->rgb);
}
static const float FIRE[3] = { 1, 0.47f, 0.13f };
static void find_lights(void) {
    static const float potion[3][3] = { { 1, 0.05f, 0.08f }, { 0.12f, 1, 0.12f }, { 0.15f, 0.2f, 1 } };        /* health, floating, poison */
    float fire = g_room.palace ? 5.5f : 7.5f;   /* the palace walls are brighter */
    g_lights = 0;
    for (int r = 0; r < 3; r++) {
        float y = (float)(TILE_H * r + 18);
        for (int c = 0; c < 10; c++) {
            int i = r * 10 + c;
            if (is_torch(g_room.tile[i])) add_light((float)(TILE_W * c + 48), y, true, fire, FIRE);
            if (g_room.tile[i] == T_POTION && g_room.kind[i]) add_light((float)(TILE_W * c + 27), y + 27, false, 1.1f, potion[SDL_min(g_room.kind[i] - 1, 5) / 2]);
        }
        /* The flame hangs one tile to the right of its own: the last torch of the room on the left is seen here. The next ones shine in. */
        for (int c = 9; c >= 7 && g_room.left[r * 10 + c] != T_WALL; c--)
            if (is_torch(g_room.left[r * 10 + c])) add_light((float)(TILE_W * (c - 10) + 48), y, true, fire, FIRE);
        if (g_room.right[r * 10] != T_WALL && is_torch(g_room.right[r * 10])) add_light(W + 48, y, true, fire, FIRE);
    }
}
static void find_scene_lights(void) {           /* the princess's room has two torches, but no tiles */
    float x[10] = { 0 }, y[10] = { 0 };
    int n[10] = { 0 };
    for (int i = 0; i < N; i++) if (is_flame(i)) { int c = i % W / TILE_W; x[c] += (float)(i % W); y[c] += (float)(i / W); n[c]++; }
    g_lights = 0;
    for (int c = 0; c < 10; c++) if (n[c] >= 4) add_light(x[c] / (float)n[c], y[c] / (float)n[c], true, 3.2f, FIRE);
}
/* ---- what every pixel is ---- */
static float g_linear[256][3], g_fade;          /* the palette as light; how far a cutscene is faded in */
static bool g_dark[256];
static void read_palette(void) {
    static float light[64];
    const uint8_t *dac = vga_dac();
    if (light[63] == 0) for (int i = 0; i < 64; i++) light[i] = SDL_powf((float)(i << 2 | i >> 4) / 255, 2.2f);
    for (int i = 0; i < 256; i++) {
        for (int k = 0; k < 3; k++) g_linear[i][k] = light[dac[i * 3 + k] & 63];
        g_dark[i] = !i || !(dac[i * 3] | dac[i * 3 + 1] | dac[i * 3 + 2]);      /* colour 0 is the background, also when it flashes */
    }
    g_fade = (float)dac[FLAME_1 * 3] / 63;
}
static void find_sky(void) {                    /* the balcony: what is behind the arches stays the night, black and with stars */
    static int open[N * 4];
    SDL_zeroa(g_sky);
    for (int t = 0; t < 30; t++) {
        if (g_place != IN_ROOM || g_room.tile[t] != T_ARCH || t % 10 == 9) continue;
        int n = 0, left = TILE_W * (t % 10), top = TILE_H * (t / 10), x0 = left + 36, x1 = left + 88, y0 = top ? top - 14 : 0, y1 = top + 50;
        for (int y = top + 4; y < top + 48; y += 3) for (int x = left + 50; x <= left + 70; x += 5) if (x < W && !g_idx[y * W + x]) open[n++] = y * W + x;
        while (n) {
            int i = open[--n], x = i % W, y = i / W;
            if (g_sky[i] || g_idx[i] || x < x0 || x > x1 || y < y0 || y > y1) continue;
            g_sky[i] = 1;
            if (n > N * 4 - 8) break;
            if (x) open[n++] = i - 1;
            if (x < W - 1) open[n++] = i + 1;
            if (y) open[n++] = i - W;
            if (y < ROOM_H - 1) open[n++] = i + W;
        }
    }
}
static void find_solid(void) {                  /* where light gets stuck, and where the floor is */
    SDL_zeroa(g_floor);
    if (g_place != IN_ROOM) { SDL_zeroa(g_stop); return; }
    for (int i = 0; i < N; i++)                 /* somebody or a flame in front of it: as it was */
        if (row(i) == ROW_WALL) g_walls[i] = 0.036f; else if (row(i) == ROW_ROOM || !g_idx[i]) g_walls[i] = 0;
    memcpy(g_stop, g_walls, sizeof g_stop);
    for (int t = 0; t < 30; t++) {
        int left = t % 10 * TILE_W, bottom = TILE_H * (t / 10 + 1);
        if (g_room.tile[t] == T_WALL)
            for (int y = bottom - TILE_H + 3; y < bottom && y < ROOM_H; y++) for (int x = left; x < left + TILE_W; x++) g_stop[y * W + x] = 0.036f;
        if (!has_floor(g_room.tile[t])) continue;
        for (int y = bottom - 13; y < bottom; y++)
            for (int x = left; x < left + TILE_W; x++) if (row(y * W + x) == ROW_ROOM || !g_idx[y * W + x]) g_floor[y * W + x] = 1;
        for (int y = bottom - 3; y < bottom + 3 && y < ROOM_H; y++) for (int x = left; x < left + TILE_W; x++) g_stop[y * W + x] = 0.2f;
    }
    for (int i = 0; i < 3 * W; i++) if (row(i) == ROW_ROOM && !g_stop[i]) g_stop[i] = 0.2f;        /* the floor of the room above */
}
static void lay_stone(void) {                   /* only the dungeon: bricks where the game has nothing, in line with the few that it draws */
    static uint8_t gap[N], mark[N];
    SDL_zeroa(g_wall);
    if (g_place != IN_ROOM || g_room.palace) return;
    if (g_stone[0] == 0)
        for (int i = 0; i < N; i++) {
            int x = i % W, r = (i / W + 3) / 8, in_y = (i / W + 3) % 8, along = x + 16 - JOINT[r & 3], c = along / 16;
            float v = 0.74f + 0.42f * noise(c + 7, r) + 0.16f * noise(x, i / W);
            if (noise(c * 3 + 1, r * 5 + 2) > 0.93f) v *= 0.62f;
            g_stone[i] = v * (!in_y || !(along % 16) ? 0.30f : in_y == 1 ? 1.20f : in_y == 7 ? 0.80f : 1);
        }
    /* The black dots of dithered stone are no gaps: a gap has room for 3 x 3 pixels. */
    SDL_zeroa(gap); SDL_zeroa(mark);
    for (int y = 1; y < ROOM_H - 1; y++)
        for (int x = 1; x < W - 1; x++) {
            const uint8_t *b = g_black + y * W + x;
            if (b[-W - 1] & b[-W] & b[-W + 1] & b[-1] & b[0] & b[1] & b[W - 1] & b[W] & b[W + 1] & 1) gap[y * W + x] = 1;
        }
#define AROUND(a, i) (a[i - W - 1] | a[i - W] | a[i - W + 1] | a[i - 1] | a[i] | a[i + 1] | a[i + W - 1] | a[i + W] | a[i + W + 1])
    for (int y = 1; y < ROOM_H - 1; y++)
        for (int x = 2; x < W - 2; x++) { int i = y * W + x; if (g_black[i] && !AROUND(gap, i)) g_black[i] = 2; }
    for (int y = 2; y < ROOM_H - 2; y++)        /* the game's marks are thin lines in the black; they melt into the wall */
        for (int x = 2; x < W - 2; x++) {
            int i = y * W + x, other = 0;
            if (g_idx[i] != WALL_MARK) continue;
            bool thin = false, open = false;    /* thin: black on both sides, or somebody or a sword in front of the black */
            for (int n = 0; n < 3; n++) {
                static const int step[3] = { 1, W, W + 1 };
                int a = i - step[n], b = i + step[n];
                thin |= (!g_idx[a] || in_front(a)) && (!g_idx[b] || in_front(b));
            }
            if (!thin) continue;
            for (int q = -2; q <= 2; q++) for (int p = -2; p <= 2; p++) {
                int j = i + q * W + p;
                open |= !g_idx[j];
                other += g_idx[j] && g_idx[j] != WALL_MARK && !in_front(j);
            }
            if (open && other <= 3) mark[i] = 1;
        }
    for (int i = 0; i < N; i++) if (mark[i]) g_black[i] = 1;
    for (int y = 1; y < ROOM_H - 1; y++) for (int x = 1; x < W - 1; x++) { int i = y * W + x; if (g_black[i] == 2 && AROUND(mark, i)) g_black[i] = 1; }
#undef AROUND
    const float *c = g_linear[STONE];           /* releases 1.3 and 1.4 have other colours in some levels */
    g_stone_bright = SDL_max(0.3f * c[0] + 0.6f * c[1] + 0.1f * c[2], 0.001f);
    for (int i = 0; i < N; i++) {
        if (g_black[i] != 1) continue;
        g_wall[i] = 1;
        for (int k = 0; k < 3; k++) g_albedo[k][i] = 0.031f * c[k] / g_stone_bright * g_stone[i];
    }
}
/* At most two in a room, in some none, well apart and always in the same places; the fire keeps the stone dry around and above it. */
static void choose_leaks(void) {
    int seed = g_room.level * 24 + g_room.number, wanted = (int)(noise(seed, 77) * 2.7f);
    g_leaks = 0;
    for (int a = 0; a < 90 && g_leaks < wanted; a++) {
        int id = (int)(noise(seed + a * 17, a + 3) * 29.99f), t = g_room.tile[id], r = id / 10, c = id % 10, seen = 0;
        if (t == T_WALL || t == T_DOOR_LEFT || t == T_DOOR_RIGHT || (c && g_room.tile[id - 1] == T_WALL)) continue;
        int n = TILE_H * r / 8 + 1 + (int)(noise(id, seed + 5) * 4), y = 8 * n - 3, x = c * TILE_W + (int)(noise(seed, id + 9) * 2) * 16 + JOINT[n & 3];
        bool good = !g_leaks || SDL_abs(g_leak[0].x - x) >= 80;
        for (int k = 0; k < g_lights; k++) if (g_light[k].torch && SDL_fabsf((float)x - g_light[k].x) < DRY && (float)y < g_light[k].y + 45) good = false;
        for (int q = 0; q < 20; q++) { int i = SDL_min(y + q, ROOM_H - 1) * W + x; seen += g_wall[i] || row(i) == ROW_PRINCE || row(i) == ROW_GUARD; }
        if (good && seen >= 18) g_leak[g_leaks++] = (Leak){ x, y, 30 + (int)(42 * noise(id + 11, seed)), id };
    }
}
static void let_water_out(float t) {            /* a thin thread with drops running down it, in a dark wet stain */
    int seed = g_room.level * 24 + g_room.number;
    static const float glint[3] = { 0.62f, 0.98f, 1.55f }, beside[3] = { 0.18f, 0.30f, 0.48f };
    for (int n = 0; n < g_leaks; n++) {
        Leak k = g_leak[n];
        float phase = noise(seed + 3, k.id) * 30, speed = 11 + 7 * noise(k.id, seed + 1);
        for (int q = 0, x = k.x; q < k.length && k.y + q < ROOM_H; q++) {
            if (q > 3 && q % 5 == 0 && noise(k.id * 7 + q / 5, seed) > 0.62f) x += noise(k.id + q, seed + 2) > 0.5f ? 1 : -1;
            if (k.y + q < 1) continue;
            if (x < 0 || x >= W) break;
            float f = (float)q / (float)k.length, fade = 1 - f * f;
            int half = 2 + (int)(5.5f * SDL_sinf(3.1416f * SDL_powf(f, 0.55f)) + 2.2f * noise(q / 3, k.id + seed)), at = (k.y + q) * W;
            for (int p = SDL_max(x - half, 0); p <= x + half && p < W; p++) {
                if (!g_wall[at + p]) continue;
                float dry = 1 - 0.78f * fade * (1 - 0.45f * (float)SDL_abs(p - x) / (float)(half + 1));
                for (int c = 0; c < 3; c++) g_albedo[c][at + p] *= dry;
            }
            if (!g_wall[at + x]) continue;
            float u = SDL_fmodf((float)q - SDL_fmodf(t * speed, 27) + phase + 270, 27), drop = u < 4 ? u / 4 : 0;
            float g = (0.075f + 0.055f * noise(q / 2, k.id)) * fade + 0.42f * drop * drop * (1 - 0.5f * f);
            g_wall[at + x] = 2;
            for (int c = 0; c < 3; c++) {
                g_albedo[c][at + x] += glint[c] * g;
                if (q < 30 && x + 1 < W && g_wall[at + x + 1]) g_albedo[c][at + x + 1] += beside[c] * g;
            }
        }
    }
}
static bool is_bubble(int i) {                  /* over a potion; other things have these colours, too, such as the shadow of the prince */
    int t = i / W / TILE_H * 10 + SDL_max(i % W - 8, 0) / TILE_W;
    return g_place == IN_ROOM && t < 30 && g_room.tile[t] == T_POTION;
}
static void read_picture(float t) {
    for (int i = 0; i < N; i++) {
        const float *c = g_linear[g_idx[i]];
        bool own = is_flame(i) || (g_idx[i] > 8 && g_idx[i] < 16 && is_bubble(i));
        g_black[i] = g_dark[g_idx[i]];
        for (int k = 0; k < 3; k++) {
            g_albedo[k][i] = own || !g_idx[i] ? 0 : c[k];
            g_own[k][i] = own ? c[k] * 1.6f : !g_idx[i] ? c[k] : 0;             /* colour 0: the flash when somebody is hit */
        }
        g_haze[i] = own ? 0 : 0.0085f * g_fade;
    }
    find_sky();
    find_solid();
    lay_stone();
    if (g_place == IN_ROOM && !g_room.palace) {
        if (g_room.fresh) choose_leaks();
        g_room.fresh = false;
        let_water_out(t);
    }
    for (int i = 0; i < N; i++) {
        g_ambient[i] = g_wall[i] == 1 ? 0.34f : 1;        /* our own wall stays behind the game's drawings */
        if (g_sky[i]) g_haze[i] = 0;
    }
    static float bright[N];
    for (int i = 0; i < N; i++) bright[i] = sqrtf(0.3f * (g_albedo[0][i] + g_own[0][i]) + 0.6f * (g_albedo[1][i] + g_own[1][i]) + 0.1f * (g_albedo[2][i] + g_own[2][i]));
    for (int y = 1; y < ROOM_H - 1; y++)
        for (int x = 1; x < W - 1; x++) {
            int i = y * W + x;
            g_slope_x[i] = clamp((bright[i + 1] - bright[i - 1]) * 2.2f, -1, 1);
            g_slope_y[i] = clamp((bright[i + W] - bright[i - W]) * 2.2f, -1, 1);
        }
}

/* ---- rays ---- */
enum { RAYS = 720, REACH = 190, OUT = 96 };     /* a light can be this far outside the picture; distances are in pixels of its width */
static void follow_rays(int k) {
    static float angle[2 * ROOM_H + 1][2 * (W + OUT) + 1], away[2 * ROOM_H + 1][2 * (W + OUT) + 1], left[RAYS + 1][REACH];
    static const float flame[5][2] = { { 0, 0 }, { -2, -4 }, { 2, -3 }, { -1, 4 }, { 1, -7 } };        /* a flame is no point: soft shadows */
    const Light *l = &g_light[k];
    int points = l->torch ? 5 : 1;
    if (away[0][0] == 0)
        for (int y = -ROOM_H; y <= ROOM_H; y++)
            for (int x = -W - OUT; x <= W + OUT; x++) {
                float down = (float)y * 1.2f;   /* pixels are higher than wide */
                angle[y + ROOM_H][x + W + OUT] = (SDL_atan2f(down, (float)x) / (2 * SDL_PI_F) + 0.5f) * RAYS;
                away[y + ROOM_H][x + W + OUT] = sqrtf((float)(x * x) + down * down);
            }
    SDL_zeroa(g_seen[k]);
    for (int p = 0; p < points; p++) {
        float ox = l->x + flame[p][0], oy = l->y + flame[p][1];
        int cx = (int)SDL_floorf(ox), cy = (int)SDL_floorf(oy);
        for (int a = 0; a < RAYS; a++) {
            float turn = ((float)a / RAYS - 0.5f) * 2 * SDL_PI_F, dx = SDL_cosf(turn), dy = SDL_sinf(turn) / 1.2f, rest = 1;
            for (int d = 0; d < REACH; d++) {
                int x = (int)SDL_floorf(ox + dx * (float)d), y = (int)SDL_floorf(oy + dy * (float)d);
                if ((unsigned)x < W && (unsigned)y < ROOM_H && d > 2) rest *= 1 - g_stop[y * W + x];
                left[a][d] = rest;
            }
        }
        memcpy(left[RAYS], left[0], sizeof left[0]);
        for (int y = 0; y < ROOM_H; y++) {
            const float *an = angle[y - cy + ROOM_H] + W + OUT - cx, *di = away[y - cy + ROOM_H] + W + OUT - cx;
            for (int x = 0; x < W; x++) {
                float d = di[x];
                if (d >= REACH - 2) continue;
                int a = SDL_min((int)an[x], RAYS - 1), n = (int)d;
                float fa = an[x] - (float)a, fd = d - (float)n, far = 1 - d / (REACH - 2);
                float rest = (left[a][n] * (1 - fd) + left[a][n + 1] * fd) * (1 - fa) + (left[a + 1][n] * (1 - fd) + left[a + 1][n + 1] * fd) * fa;
                g_seen[k][y * W + x] += rest * far * far / (1 + d * d * (l->torch ? 0.0011f : 0.006f)) / (float)points;
            }
        }
    }
    for (int i = 0; i < N; i++) {
        float dx = l->x - (float)(i % W), dy = (l->y - (float)(i / W)) * 1.2f, s = 1 / (sqrtf(dx * dx + dy * dy) + 6);
        g_dx[k][i] = dx * s; g_dy[k][i] = dy * s;
    }
}

/* ---- shadows of the prince and the guard ---- */
static struct { bool on; int row, low, x0, x1, floor_y; float feet, half, near_floor; } g_figure[2];
static void find_figures(void) {
    for (int i = 0; i < N; i++) g_contact[i] = 1;
    for (int c = 0; c < 2; c++) {
        int n = 0, low = 0, x0 = W, x1 = 0, a0 = W, a1 = 0, feet = 0, count = 0, r = ROW_PRINCE + c;
        g_figure[c].on = false;
        if (g_place != IN_ROOM) continue;
        for (int i = 0; i < N; i++) if (row(i) == r) { int x = i % W; n++; low = i / W; if (x < x0) x0 = x; if (x > x1) x1 = x; }
        if (n < 60) continue;
        for (int y = SDL_max(low - 7, 0); y <= low; y++)
            for (int x = x0; x <= x1; x++) if (row(y * W + x) == r) { feet += x; count++; if (x < a0) a0 = x; if (x > a1) a1 = x; }
        g_figure[c].on = true; g_figure[c].row = r; g_figure[c].low = low; g_figure[c].x0 = x0; g_figure[c].x1 = x1;
        g_figure[c].feet = (float)feet / (float)count; g_figure[c].half = clamp((float)(a1 - a0) / 2, 3, 14);
        g_figure[c].near_floor = 0; g_figure[c].floor_y = 0;
        int column = (int)g_figure[c].feet / TILE_W, storey = low / TILE_H;
        while (storey < 3 && !has_floor(g_room.tile[storey * 10 + column])) storey++;
        if (storey > 2) continue;
        int floor_y = SDL_max(TILE_H * (storey + 1) - 9, low);
        float k = SDL_expf((float)(low - floor_y) / 14), reach = g_figure[c].half + 4;          /* paler while he is in the air */
        g_figure[c].floor_y = floor_y; g_figure[c].near_floor = k;
        for (int y = floor_y - 4; y <= floor_y + 4 && y < ROOM_H; y++)
            for (int x = SDL_max((int)(g_figure[c].feet - reach) - 2, 0); x < W && (float)x <= g_figure[c].feet + reach + 2; x++) {
                float u = ((float)x - g_figure[c].feet) / reach, v = (float)(y - floor_y) / 3.2f, d = u * u + v * v;
                if (y >= 0 && g_floor[y * W + x] && d < 1) g_contact[y * W + x] = SDL_min(g_contact[y * W + x], 1 - 0.62f * k * (1 - d));
            }
    }
}
static void cast_shadows(const Light *l) {      /* what they take away from this light, on the floor and on the wall behind them */
    for (int i = 0; i < N; i++) g_cast[i] = 1;
    for (int c = 0; c < 2; c++) {
        if (!g_figure[c].on) continue;
        float feet = g_figure[c].feet, low = (float)g_figure[c].low, dx = feet - l->x, far = SDL_fabsf(dx), side = clamp(dx / 7, -1, 1);
        if (l->y > low + 4 || l->y < low - 62) continue;
        float length = g_figure[c].half + 10 + SDL_min(34, far * 0.7f), k = g_figure[c].near_floor;
        int floor_y = g_figure[c].floor_y;
        if (k > 0.05f)
            for (int y = SDL_max(floor_y - 5, 0); y <= floor_y + 9 && y < ROOM_H; y++)
                for (int x = 0; x < W; x++) {
                    float u = ((float)x - feet) * side;
                    if (!g_floor[y * W + x] || u < 0 || u > length) continue;
                    float v = ((float)(y - floor_y) - u * 0.09f) / (2.3f + u * 0.045f);
                    if (v * v < 1) g_cast[y * W + x] *= 1 - 0.92f * k * (1 - v * v) * (1 - u / length * 0.8f);
                }
        float shift = side * SDL_min(24, 8 + far * 0.17f), size = 1.14f;
        int x0 = SDL_max((int)((float)g_figure[c].x0 + shift) - 8, 0), x1 = SDL_min((int)((float)g_figure[c].x1 + shift) + 8, W - 1);
        for (int y = SDL_max(g_figure[c].low - 52, 0); y <= g_figure[c].low; y++)
            for (int x = x0; x <= x1; x++) {
                int i = y * W + x, r = row(i), hidden = 0;
                if (g_floor[i] || r == ROW_PRINCE || r == ROW_GUARD || r == ROW_WALL) continue;
                for (int q = -1; q <= 1; q++) for (int e = -1; e <= 1; e++) {
                    int px = (int)(feet + ((float)x + (float)e * 1.5f - shift - feet) / size + 0.5f), py = (int)(low + ((float)y + (float)q * 1.5f - low) / size + 0.5f);
                    if (px >= 0 && px < W && py >= 0 && py < ROOM_H) hidden += row(py * W + px) == g_figure[c].row;
                }
                g_cast[i] *= 1 - 0.93f * (float)hidden / 9;
            }
    }
}

/* ---- all light together ---- */
static void add_lights(float t) {
    SDL_zeroa(g_sum); SDL_zeroa(g_relief); SDL_zeroa(g_total);
    for (int k = 0; k < g_lights; k++) {
        const Light *l = &g_light[k];
        float s = l->strength * g_fade, at = l->x / TILE_W * 2.1f;
        if (l->torch) s *= 0.90f + 0.10f * SDL_sinf(t * 9 + at) * SDL_sinf(t * 5.3f + l->y / TILE_H) + 0.07f * SDL_sinf(t * 23 + l->x / TILE_W);
        cast_shadows(l);
        const float *seen = g_seen[k], *dx = g_dx[k], *dy = g_dy[k];
        for (int i = 0; i < N; i++) {
            float a = s * seen[i] * g_cast[i], r = 1 - (g_slope_x[i] * dx[i] + g_slope_y[i] * dy[i]) * 1.1f;
            float from_above = dy[i] < 0 ? 0.45f - 0.75f * dy[i] : 0.45f;       /* the floor lies flat */
            r *= g_floor[i] ? from_above : 1.0f;
            r = r < 0.25f ? 0.25f : r;
            g_total[i] += a; g_relief[i] += a * r;
            g_sum[0][i] += a * l->rgb[0]; g_sum[1][i] += a * l->rgb[1]; g_sum[2][i] += a * l->rgb[2];
        }
    }
    for (int i = 0; i < N; i++) g_relief[i] = g_total[i] > 1e-6f ? g_relief[i] / g_total[i] : 1;
}
static void reflect_once(void) {                /* what the lit pixels give back, spread softly over a picture of a quarter of the size */
    enum { QW = W / 4, QH = ROOM_H / 4, R = 5 };
    static float a[QW * QH], b[QW * QH];
    for (int k = 0; k < 3; k++) {
        SDL_zeroa(a);
        for (int i = 0; i < N; i++) a[i / W / 4 * QW + i % W / 4] += g_albedo[k][i] * g_sum[k][i] / 16;
        for (int pass = 0; pass < 3; pass++) {
            for (int y = 0; y < QH; y++)
                for (int x = 0; x < QW; x++) { float s = 0; for (int q = SDL_max(x - R, 0); q <= SDL_min(x + R, QW - 1); q++) s += a[y * QW + q]; b[y * QW + x] = s / (2 * R + 1); }
            for (int y = 0; y < QH; y++)
                for (int x = 0; x < QW; x++) { float s = 0; for (int q = SDL_max(y - R, 0); q <= SDL_min(y + R, QH - 1); q++) s += b[q * QW + x]; a[y * QW + x] = s / (2 * R + 1); }
        }
        for (int y = 0; y < ROOM_H; y++) {
            float v = clamp(((float)y + 0.5f) / 4 - 0.5f, 0, QH - 1.001f), fy = v - (float)(int)v;
            const float *p = a + (int)v * QW;
            for (int x = 0; x < W; x++) {
                float u = clamp(((float)x + 0.5f) / 4 - 0.5f, 0, QW - 1.001f), fx = u - (float)(int)u;
                int q = (int)u;
                g_bounce[k][y * W + x] = ((p[q] * (1 - fx) + p[q + 1] * fx) * (1 - fy) + (p[q + QW] * (1 - fx) + p[q + QW + 1] * fx) * fy) * 2.2f;
            }
        }
    }
}
/* The lit picture, scale x scale colours per game pixel: the drawing keeps its pixels, the light is smooth. */
static void develop(uint32_t *out, int scale) {
    static uint8_t shade[2048];
    static const float base[3][3] = { { 0.135f, 0.175f, 0.29f }, { 0.27f, 0.25f, 0.33f }, { 0.60f, 0.56f, 0.62f } };   /* never quite dark: dungeon, palace, scenes */
    const float *ambient = base[g_place == IN_SCENE ? 2 : g_room.palace];
    float line[7][W + 2], brighter = g_place == IN_ROOM && !g_lights ? 1.25f : 1;
    if (g_place == IN_ROOM && !g_room.palace) brighter *= clamp(0.22f / g_stone_bright, 1, 1.5f);    /* releases 1.3 and 1.4 have levels of dark stone */
    int tone[3][W];
    if (!shade[2047]) for (int i = 0; i < 2048; i++) { float c = (float)i / 2047; shade[i] = (uint8_t)(255 * SDL_powf(c * c, 1 / 2.2f) + 0.5f); }
    for (int y = 0; y < ROOM_H * scale; y++) {
        float v = clamp(((float)y + 0.5f) / (float)scale - 0.5f, 0, ROOM_H - 1.001f), fy = v - (float)(int)v;
        int above = (int)v * W, here = y / scale * W;
        const float *from[7] = { g_sum[0], g_sum[1], g_sum[2], g_bounce[0], g_bounce[1], g_bounce[2], g_contact };
        for (int n = 0; n < 7; n++) {
            const float *p = from[n] + above;
            for (int x = 0; x < W; x++) line[n][x + 1] = p[x] * (1 - fy) + p[x + W] * fy;
            line[n][0] = line[n][1]; line[n][W + 1] = line[n][W];
        }
        for (int s = 0; s < scale; s++) {
            float off = ((float)s + 0.5f) / (float)scale - 0.5f, w = SDL_fabsf(off), o = 1 - w;
            int to = off < 0 ? 0 : 2;
            for (int k = 0; k < 3; k++) {
                const float *l = line[k] + 1, *l2 = line[k] + to, *q = line[3 + k] + 1, *q2 = line[3 + k] + to, *c = line[6] + 1, *c2 = line[6] + to;
                const float *al = g_albedo[k] + here, *own = g_own[k] + here, *am = g_ambient + here, *re = g_relief + here, *hz = g_haze + here;
                float dark = ambient[k] * brighter;
                int *t = tone[k];
                for (int x = 0; x < W; x++) {
                    float light = l[x] * o + l2[x] * w, colour = own[x] + al[x] * (dark * am[x] + light * re[x] + q[x] * o + q2[x] * w) * (c[x] * o + c2[x] * w) + light * hz[x];
                    colour = colour / (1 + 0.22f * colour);
                    colour = colour > 1 ? 1 : colour;
                    t[x] = (int)(sqrtf(colour) * 2047 + 0.5f);
                }
            }
            uint32_t *d = out + y * W * scale + s;
            for (int x = 0; x < W; x++) d[x * scale] = 0xFF000000u | (uint32_t)shade[tone[0][x]] << 16 | (uint32_t)shade[tone[1][x]] << 8 | shade[tone[2][x]];
        }
    }
}

/* ---- interface ---- */
void light_settings(void) {
    bool on = g_version_known && setting_int("torchlight", 0) != 0;
    if (on != g_on) g_forced = true;
    if (on && !g_on) { g_place = NO_LIGHT; g_room.number = 0; }
    g_on = on;
}
static Place look(void) {                       /* the palette rows on the screen tell what it shows */
    int count[16] = { 0 };
    for (int i = 0; i < N; i++) count[g_idx[i] >> 4]++;
    if (count[ROW_SCENE_1] + count[ROW_SCENE_2] > 10000) return IN_SCENE;
    if (count[ROW_ROOM] + count[ROW_WALL] < 300 || count[ROW_TITLE_1] + count[ROW_TITLE_2]) return NO_LIGHT;
    return IN_ROOM;
}
static const uint32_t *lit_picture(bool changed, bool *redrawn) {
    const uint8_t *screen = vga_pixels();
    uint64_t ms = host_ms();
    bool new_picture = changed || g_forced;
    *redrawn = false;
    if (!g_on || !screen) {
        *redrawn = g_forced; g_forced = false;
        g_place = NO_LIGHT;
        return NULL;
    }
    if (!new_picture && (g_place == NO_LIGHT || ui_active() || ms - g_last_ms < TICK_MS)) return g_place == NO_LIGHT ? NULL : g_low;
    g_forced = false; g_last_ms = ms; *redrawn = true;
    memcpy(g_idx, screen, sizeof g_idx);
    Place before = g_place;
    g_place = look();
    if (g_place == IN_ROOM) {
        int other = 0;
        for (int i = 0; i < N; i++) other += g_idx[i] != g_before[i];
        if ((before != IN_ROOM || other > N / 4 || !g_room.number) && !read_room()) g_place = NO_LIGHT;       /* a new room came before the next frame of the game */
    }
    memcpy(g_before, g_idx, sizeof g_before);
    if (g_place == NO_LIGHT) return NULL;

    static struct { int level, number; Place place; Light light[MAX_LIGHTS]; int lights; } used;
    float t = (float)((double)(ms % 3600000) / 1000);
    read_palette();
    if (g_place == IN_ROOM) find_lights();
    else if (before != IN_SCENE || !g_lights) find_scene_lights();
    read_picture(t);
    if (used.place != g_place || used.lights != g_lights || memcmp(used.light, g_light, sizeof *g_light * (size_t)g_lights) || memcmp(g_stop, g_stop_used, sizeof g_stop)) {
        for (int k = 0; k < g_lights; k++) follow_rays(k);
        used.place = g_place; used.lights = g_lights;
        memcpy(used.light, g_light, sizeof g_light); memcpy(g_stop_used, g_stop, sizeof g_stop);
    }
    find_figures();
    add_lights(t);
    reflect_once();
    develop(g_low, 1);
    for (int i = N; i < W * H; i++) {           /* the bottom line has its own light */
        const uint8_t *c = vga_dac() + g_idx[i] * 3;
        g_low[i] = 0xFF000000u | (uint32_t)(c[0] << 2 | c[0] >> 4) << 16 | (uint32_t)(c[1] << 2 | c[1] >> 4) << 8 | (uint32_t)(c[2] << 2 | c[2] >> 4);
    }
    return g_low;
}
static uint64_t g_time_sum, g_time_max;
static unsigned g_pictures;
const uint32_t *light_picture(bool changed, bool *redrawn) {
    uint64_t begin = SDL_GetTicksNS();
    const uint32_t *lit = lit_picture(changed, redrawn);
    if (!lit || !*redrawn) return lit;
    uint64_t took = SDL_GetTicksNS() - begin;
    g_pictures++; g_time_sum += took; g_time_max = SDL_max(g_time_max, took);
    return lit;
}
void light_report(void) {
    if (g_pictures) log_msg("light: %u pictures, average %.2f ms, longest %.2f ms", g_pictures, (double)g_time_sum / g_pictures / 1e6, (double)g_time_max / 1e6);
}
/* shown = g_low with the user interface drawn over it: what differs is no longer the lit room. */
const uint32_t *light_detail(const uint32_t *shown, int *scale) {
    if (g_place == NO_LIGHT) return NULL;
    develop(g_fine, DETAIL);
    for (int i = 0; i < W * H; i++) {
        if (i < N && shown[i] == g_low[i]) continue;
        uint32_t *d = g_fine + (i / W * W * DETAIL + i % W) * DETAIL;
        for (int y = 0; y < DETAIL; y++, d += W * DETAIL) for (int x = 0; x < DETAIL; x++) d[x] = shown[i];
    }
    *scale = DETAIL;
    return g_fine;
}
