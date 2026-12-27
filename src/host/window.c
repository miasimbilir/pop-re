/* Window and picture. A frame (320x200, or 640x400 text) goes to the window in one of three looks:
 *   sharp   every source pixel becomes a kx x ky block (nearest), then a linear fit to the exact output size:
 *           crisp, and all pixels look equally large at any window size (default)
 *   smooth  linear filter straight from the source pixels: soft
 *   crt     sharp picture on a slightly curved screen with scanlines, phosphor stripes, glow and a vignette
 * The picture is 4:3 as on a VGA monitor (pixels 1.2 times as high as wide); setting aspect=square makes them square.
 * On a wider window a small side picture (the hourglass) stands in the black bar on the right, in the same look.
 *
 * Presenting never waits for the monitor: with vsync off the desktop compositor takes the newest finished picture,
 * so the emulated 70 Hz are independent of the monitor's rate. */
#include "host.h"

static SDL_Window *g_win;
static SDL_Renderer *g_ren;
static enum { LOOK_SHARP, LOOK_SMOOTH, LOOK_CRT } g_look;
static bool g_square, g_hidden;
static SDL_ThreadID g_thread;                   /* the only one that may draw */
static const VgaFrame *g_last;                  /* shown again when the window changes */
static const SidePicture *g_last_side;
static SDL_Texture *g_tex, *g_big;              /* the frame, the frame in blocks */
static SDL_Texture *g_side_tex, *g_side_big;    /* the same for the side picture */
static SDL_Texture *g_half, *g_glow, *g_scan, *g_mask, *g_vignette;

static SDL_Texture *texture(SDL_Texture **t, SDL_TextureAccess access, int w, int h, SDL_ScaleMode mode, SDL_BlendMode blend) {
    if (*t && (*t)->w == w && (*t)->h == h) return *t;
    if (*t) SDL_DestroyTexture(*t);
    *t = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888, access, w, h);
    if (!*t) fatal("cannot create a %dx%d texture: %s", w, h, SDL_GetError());
    SDL_SetTextureScaleMode(*t, mode);
    SDL_SetTextureBlendMode(*t, blend);
    return *t;
}
static SDL_FRect fit(int w, int h) {
    float aspect = g_square ? 1.6f : 4.0f / 3.0f, s = SDL_min((float)w / aspect, (float)h);
    float pw = SDL_roundf(aspect * s), ph = SDL_roundf(s);
    return (SDL_FRect){ SDL_floorf(((float)w - pw) / 2), SDL_floorf(((float)h - ph) / 2), pw, ph };
}

/* ---- CRT look ---- */
enum { SCAN_STEPS = 8, NX = 32, NY = 24 };
static void crt_textures(int rows) {
    if (texture(&g_scan, SDL_TEXTUREACCESS_STATIC, 1, rows * SCAN_STEPS, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_MOD)) {
        static int made_rows;                   /* one brightness curve per source row, dark between the rows */
        if (made_rows != rows) {
            uint32_t *v = SDL_malloc((size_t)rows * SCAN_STEPS * 4);
            for (int i = 0; i < rows * SCAN_STEPS; i++) {
                float s = SDL_sinf((float)(i % SCAN_STEPS * 2 + 1) * SDL_PI_F / (2 * SCAN_STEPS));
                v[i] = 0xFF000000u | (uint32_t)(110 + 145 * SDL_sqrtf(s)) * 0x010101u;
            }
            SDL_UpdateTexture(g_scan, NULL, v, 4);
            SDL_free(v);
            made_rows = rows;
        }
    }
    if (!g_mask) {
        static const uint32_t stripes[3] = { 0xFFFFD2D2u, 0xFFD2FFD2u, 0xFFD2D2FFu };
        SDL_UpdateTexture(texture(&g_mask, SDL_TEXTUREACCESS_STATIC, 3, 1, SDL_SCALEMODE_NEAREST, SDL_BLENDMODE_MOD), NULL, stripes, 12);
    }
    if (!g_vignette) {
        static uint32_t v[64 * 48];
        for (int i = 0; i < 64 * 48; i++) {
            float x = ((float)(i % 64) + 0.5f) / 32 - 1, y = ((float)(i / 64) + 0.5f) / 24 - 1;
            float a = SDL_clamp((SDL_sqrtf(x * x * 0.85f + y * y) - 0.8f) / 0.6f, 0.0f, 1.0f);
            v[i] = (uint32_t)(a * a * 110) << 24;
        }
        SDL_UpdateTexture(texture(&g_vignette, SDL_TEXTUREACCESS_STATIC, 64, 48, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_BLEND), NULL, v, 64 * 4);
    }
}
static void crt_mesh(SDL_Texture *t, const SDL_FRect *dst, float strength) {    /* t on the curved screen */
    static SDL_Vertex v[(NX + 1) * (NY + 1)];
    static int idx[NX * NY * 6];
    const float curve = 0.03f;
    int n = 0;
    for (int j = 0; j <= NY; j++)
        for (int i = 0; i <= NX; i++) {
            SDL_Vertex *q = &v[j * (NX + 1) + i];
            float u = (float)i / NX, w = (float)j / NY, x = u * 2 - 1, y = w * 2 - 1;
            q->position = (SDL_FPoint){ dst->x + (x * (1 - curve * y * y) + 1) / 2 * dst->w, dst->y + (y * (1 - curve * x * x) + 1) / 2 * dst->h };
            q->tex_coord = (SDL_FPoint){ u, w };
            q->color = (SDL_FColor){ 1, 1, 1, strength };
            if (i == NX || j == NY) continue;
            int a = j * (NX + 1) + i, quad[6] = { a, a + 1, a + NX + 1, a + 1, a + NX + 2, a + NX + 1 };
            for (int k = 0; k < 6; k++) idx[n++] = quad[k];
        }
    SDL_RenderGeometry(g_ren, t, v, SDL_arraysize(v), idx, n);
}
static void crt_draw(const VgaFrame *f, const SDL_FRect *dst, SDL_Texture *target) {
    int rows = f->h == 400 ? 200 : f->h;        /* text mode: scanlines as coarse as in the game */
    crt_textures(rows);
    /* glow: the frame at a quarter of its size, in two steps because each linear 2:1 step averages exactly 2x2 pixels */
    SDL_SetRenderTarget(g_ren, texture(&g_half, SDL_TEXTUREACCESS_TARGET, f->w / 2, f->h / 2, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_NONE));
    SDL_SetTextureScaleMode(g_tex, SDL_SCALEMODE_LINEAR);
    SDL_RenderTexture(g_ren, g_tex, NULL, NULL);
    SDL_SetTextureScaleMode(g_tex, SDL_SCALEMODE_NEAREST);
    SDL_SetRenderTarget(g_ren, texture(&g_glow, SDL_TEXTUREACCESS_TARGET, f->w / 4, f->h / 4, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_ADD));
    SDL_RenderTexture(g_ren, g_half, NULL, NULL);
    SDL_SetRenderTarget(g_ren, target);
    crt_mesh(g_big, dst, 1);
    if (dst->h >= (float)rows * 2.5f) {         /* below that the lines and stripes would only flicker */
        crt_mesh(g_scan, dst, 1);
        SDL_RenderTextureTiled(g_ren, g_mask, NULL, 1, dst);
    }
    crt_mesh(g_glow, dst, 0.30f);
    SDL_RenderTexture(g_ren, g_vignette, NULL, dst);
}

/* ---- drawing ---- */
/* Uploads w x h pixels and enlarges them to blocks of at least the size they get on the screen. */
static void enlarge(SDL_Texture **tex, SDL_Texture **big, const uint32_t *px, int w, int h, float out_w, float out_h, int cell) {
    int kx = (int)SDL_ceilf(out_w / (float)w), ky = (int)SDL_ceilf(out_h / (float)h);
    if (g_look == LOOK_SMOOTH) kx = ky = cell;                 /* game pixels per source pixel */
    kx = SDL_clamp(kx, 1, 16 * cell); ky = SDL_clamp(ky, 1, 16 * cell);
    texture(tex, SDL_TEXTUREACCESS_STREAMING, w, h, SDL_SCALEMODE_NEAREST, SDL_BLENDMODE_NONE);
    SDL_UpdateTexture(*tex, NULL, px, w * 4);
    texture(big, SDL_TEXTUREACCESS_TARGET, w * kx, h * ky, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_NONE);
    SDL_SetRenderTarget(g_ren, *big);
    SDL_RenderTexture(g_ren, *tex, NULL, NULL);
}
/* Place of the side picture: scaled by a whole number of game pixels, in the part of the right bar that a 16:9 screen has.
 * Returns the scale, 0 = no room. */
static int side_place(const SDL_FRect *pic, int w, const SidePicture *s, SDL_FRect *r) {
    float px = pic->w / 320, py = pic->h / 200, bar = SDL_min((float)w - pic->x - pic->w, pic->h * (16.0f / 9 - 4.0f / 3) / 2);
    int k = (int)(bar / (px * (float)(s->w + 2)));
    if (k < 1) return 0;
    r->w = SDL_roundf(px * (float)(s->w * k)); r->h = SDL_roundf(py * (float)(s->h * k));
    r->x = SDL_roundf(pic->x + pic->w + (bar - r->w) / 2);
    r->y = SDL_roundf(pic->y + (pic->h - r->h) * 0.55f);
    return k;
}
static void side_draw(const SidePicture *s, const SDL_FRect *r, int k) {
    SDL_RenderTexture(g_ren, g_side_big, NULL, r);
    if (g_look != LOOK_CRT) return;
    int rows = s->h * k;                        /* scanlines as coarse as in the game's picture */
    SDL_FRect lines = { 0, 0, 1, (float)(rows * SCAN_STEPS) };
    if (r->h >= (float)rows * 2.5f && rows * SCAN_STEPS <= g_scan->h) {
        SDL_RenderTexture(g_ren, g_scan, &lines, r);
        SDL_RenderTextureTiled(g_ren, g_mask, NULL, 1, r);
    }
    SDL_SetTextureScaleMode(g_side_tex, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(g_side_tex, SDL_BLENDMODE_ADD);
    SDL_SetTextureAlphaModFloat(g_side_tex, 0.12f);          /* it glows less than a tube */
    SDL_RenderTexture(g_ren, g_side_tex, NULL, r);
    SDL_SetTextureAlphaModFloat(g_side_tex, 1);
    SDL_SetTextureBlendMode(g_side_tex, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(g_side_tex, SDL_SCALEMODE_NEAREST);
}
static void compose(const VgaFrame *f, const SidePicture *side, SDL_Texture *target, int w, int h) {
    SDL_FRect dst = fit(w, h), beside;
    int k = side ? side_place(&dst, w, side, &beside) : 0;
    int fine = 1;
    const uint32_t *lit = g_look == LOOK_SHARP && f->w == 320 ? light_detail(f->px, &fine) : NULL;
    enlarge(&g_tex, &g_big, lit ? lit : f->px, f->w * fine, f->h * fine, dst.w, dst.h, 1);
    if (k) enlarge(&g_side_tex, &g_side_big, side->px, side->w, side->h, beside.w, beside.h, k);
    SDL_SetRenderTarget(g_ren, target);
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
    SDL_RenderClear(g_ren);
    if (g_look == LOOK_CRT) crt_draw(f, &dst, target);
    else SDL_RenderTexture(g_ren, g_big, NULL, &dst);
    if (k) side_draw(side, &beside, k);
}
void window_present(const VgaFrame *f, const SidePicture *side) {
    if (f) { g_last = f; g_last_side = side; }
    if (!g_ren || !g_last) return;
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(g_ren, &w, &h);
    if (w <= 0 || h <= 0) return;
    compose(g_last, g_last_side, NULL, w, h);
    SDL_RenderPresent(g_ren);
}
SDL_Surface *window_compose(const VgaFrame *f, const SidePicture *side, int w, int h) {
    static SDL_Texture *target;
    if (!g_ren && !window_open()) return NULL;
    texture(&target, SDL_TEXTUREACCESS_TARGET, w, h, SDL_SCALEMODE_NEAREST, SDL_BLENDMODE_NONE);
    compose(f, side, target, w, h);
    SDL_Surface *s = SDL_RenderReadPixels(g_ren, NULL), *argb = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888) : NULL;
    SDL_DestroySurface(s);
    SDL_SetRenderTarget(g_ren, NULL);
    return argb;
}

/* ---- settings ---- */
static void read_look(void) {
    const char *filter = setting_get("filter", "sharp");
    g_look = !SDL_strcasecmp(filter, "crt") ? LOOK_CRT : !SDL_strcasecmp(filter, "smooth") ? LOOK_SMOOTH : LOOK_SHARP;
    g_square = !SDL_strcasecmp(setting_get("aspect", "4:3"), "square");
}
static bool is_fullscreen(void) { return (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN) != 0; }
void present_apply_settings(void) {
    read_look();
    audio_out_volume(setting_int("volume", 100));
    light_settings();
    if (!g_win) return;
    bool full = setting_int("fullscreen", 1) != 0;
    if (!g_hidden && full != is_fullscreen()) SDL_SetWindowFullscreen(g_win, full);
    window_present(NULL, NULL);
}
void window_toggle_fullscreen(void) {
    if (!g_win || g_hidden) return;
    setting_set("fullscreen", is_fullscreen() ? "0" : "1");
    present_apply_settings();
}

/* ---- window ---- */
/* While the title bar or a border is dragged, Windows keeps the program inside its own loop: redraw from there. */
static bool SDLCALL while_dragging(void *user, SDL_Event *e) {
    (void)user;
    if (e->type == SDL_EVENT_WINDOW_EXPOSED && SDL_GetCurrentThreadID() == g_thread) window_present(NULL, NULL);
    return true;
}
bool window_open(void) {
    if (g_win) return true;
    int w = 1280, h = 720;                      /* 16:9: room for the hourglass beside the 4:3 picture */
    const char *size = SDL_getenv("POP_WINDOW");
    if (size) SDL_sscanf(size, "%dx%d", &w, &h);
    g_hidden = g_automated || SDL_getenv("POP_HIDDEN");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return false;
    g_win = SDL_CreateWindow(APP_TITLE, w, h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!g_win) return false;
#ifdef _WIN32
    static const char *const best = "direct3d11";           /* SDL's own first choice is the young "gpu" driver */
#elif defined __APPLE__
    static const char *const best = "metal";
#else
    static const char *const best = "opengl";
#endif
    const char *driver = SDL_getenv("POP_RENDERER");
    if (!(g_ren = SDL_CreateRenderer(g_win, driver ? driver : best)) && !(g_ren = SDL_CreateRenderer(g_win, NULL))) return false;
    SDL_SetRenderVSync(g_ren, 0);
    SDL_SetWindowMinimumSize(g_win, 320, 240);
    g_thread = SDL_GetCurrentThreadID();
    read_look();
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
    SDL_RenderClear(g_ren);
    SDL_RenderPresent(g_ren);
    if (!g_hidden) {
        if (setting_int("fullscreen", 1)) SDL_SetWindowFullscreen(g_win, true);
        SDL_ShowWindow(g_win);
        SDL_RaiseWindow(g_win);
        SDL_HideCursor();
    }
    SDL_AddEventWatch(while_dragging, NULL);
    log_msg("window: %dx%d%s, renderer %s", w, h, g_hidden ? ", hidden" : "", SDL_GetRendererName(g_ren));
    return true;
}
bool window_visible(void) { return g_win && !g_hidden; }
void window_close(void) {
    SDL_RemoveEventWatch(while_dragging, NULL);
    if (g_ren) SDL_DestroyRenderer(g_ren);      /* frees the textures, too */
    if (g_win) SDL_DestroyWindow(g_win);
    g_ren = NULL; g_win = NULL;
}
bool window_event(const SDL_Event *e) {
    static int w, h;
    switch (e->type) {
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
        window_present(NULL, NULL);
        if (e->window.data1 != w || e->window.data2 != h) {
            w = e->window.data1; h = e->window.data2;
            SDL_FRect r = fit(w, h);
            log_msg("window: output %dx%d%s, picture %.0fx%.0f", w, h, is_fullscreen() ? " full screen" : "", r.w, r.h);
        }
        return true;
    }
    case SDL_EVENT_RENDER_TARGETS_RESET: case SDL_EVENT_RENDER_DEVICE_RESET:
        /* the CRT textures lost their content with the device */
        if (g_scan) { SDL_DestroyTexture(g_scan); SDL_DestroyTexture(g_mask); SDL_DestroyTexture(g_vignette); g_scan = g_mask = g_vignette = NULL; }
        window_present(NULL, NULL);
        return true;
    default: return false;
    }
}

void window_text_input(bool on) {               /* SDL_EVENT_TEXT_INPUT; off while playing, or an input method would take the game's keys */
    if (window_visible()) on ? SDL_StartTextInput(g_win) : SDL_StopTextInput(g_win);
}

void open_link(const char *address) {
    char url[128];
    SDL_snprintf(url, sizeof url, "https://%s", address);
    log_msg("link: %s", url);
    if (g_automated || SDL_getenv("POP_HIDDEN")) return;
    if (!SDL_OpenURL(url)) log_msg("link: cannot open it: %s", SDL_GetError());
}
void message_box(uint32_t flags, const char *text) {
    log_msg("message box: %s", text);
    if (g_automated || SDL_getenv("POP_HIDDEN")) return;
    if (g_win) { SDL_SetWindowFullscreen(g_win, false); SDL_SyncWindow(g_win); SDL_ShowCursor(); }
    SDL_ShowSimpleMessageBox(flags, APP_TITLE, text, g_win);
    if (g_win) SDL_HideCursor();
}
