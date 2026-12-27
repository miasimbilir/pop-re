/* Host side of the machine: the once-per-millisecond event (keys; SDL events, sound and real-time pacing every few
 * milliseconds) and the vertical blank event (picture). In automated runs nothing waits and nothing is shown. */
#include "host.h"

bool g_automated;

#define STEP_MS     4                           /* real time goes in such steps: events, sound, one sleep; each costs more than emulating a millisecond */
#define NS_PER_MS   1000000
#define MAX_LAG_NS  (100 * NS_PER_MS)

static uint64_t g_ms;                           /* finished virtual milliseconds */
static uint64_t g_wall_base;                    /* wall clock (ns) of virtual millisecond 0 */
static uint64_t g_start_wall, g_present_ns, g_present_max;
static unsigned g_presents, g_stalls;
static bool g_window_closed;
static VgaFrame g_game, g_shown;                /* the game's picture; the same with the user interface drawn over it */
static bool g_dirty;                            /* g_shown is newer than the window */

static uint64_t ms_to_icount(uint64_t ms) { return ms / 1000 * ICOUNT_HZ + ms % 1000 * ICOUNT_HZ / 1000; }
uint64_t host_ms(void) { return g_ms; }
void host_quit_by_user(void) { g_window_closed = g_quit = true; }

static void dispatch(const SDL_Event *e) {
    if (e->type == SDL_EVENT_QUIT) { host_quit_by_user(); return; }
    audio_out_event(e);
    if (!input_event(e)) window_event(e);
}

/* Wait until the wall clock reaches the virtual clock. The sound device has its own clock: for every millisecond its queue
 * is longer (shorter) than wanted, virtual time runs 0.05 % slower (faster); normal clock drift needs less than 1 ms. */
static void pace(void) {
    float queue = audio_out_queued_ms();
    if (queue >= 0) g_wall_base += (int64_t)SDL_clamp((queue - AUDIO_TARGET_MS) * 500, -40000.0f, 40000.0f) * STEP_MS;
    uint64_t now = SDL_GetTicksNS();
    int64_t lead = (int64_t)(g_wall_base + g_ms * NS_PER_MS - now);
    if (lead < -MAX_LAG_NS) {                   /* window dragged, debugger, sleep: go on from here instead of racing */
        if (g_stalls++ < 20) log_msg("host: %lld ms behind, dropped", (long long)(-lead / NS_PER_MS));
        g_wall_base = now - g_ms * NS_PER_MS;
        audio_out_flush();
    } else if (lead > 3 * NS_PER_MS / 2) SDL_DelayNS((uint64_t)lead);
}

static void on_host(uint64_t when) {
    (void)when;
    g_ms++;
    event_at(EV_HOST, ms_to_icount(g_ms + 1));
    bool step = g_ms % STEP_MS == 0;
    if (step && (!g_automated || automation_uses_pad())) for (SDL_Event e; SDL_PollEvent(&e);) dispatch(&e);
    input_tick(g_ms);
    if (step || g_automated) audio_out_tick();
    automation_tick(g_ms);
    if (step && !g_automated) pace();
}

static bool draw_ui(VgaFrame *f) { return f->w == 320 && ui_compose(f); }       /* nothing to draw over in text mode */
void host_picture(VgaFrame *f) {
    bool redrawn;
    vga_render(f);
    const uint32_t *lit = light_picture(true, &redrawn);
    if (lit) memcpy(f->px, lit, 320 * 200 * 4);
    if (draw_ui(f)) g_dirty = true;             /* a change is reported only once, and the window has not seen it */
}
static void on_vblank(uint64_t when) {
    static uint32_t side_serial;
    static bool had_side;
    event_at(EV_VBLANK, vga_next_vblank(when));
    hourglass_tick();
    if (g_automated) return;                    /* captures render the picture themselves */
    bool redrawn, changed = vga_snapshot(&g_game);
    const uint32_t *lit = light_picture(changed, &redrawn);
    if (changed || redrawn) g_dirty = true;
    g_shown.w = g_game.w; g_shown.h = g_game.h;
    memcpy(g_shown.px, lit ? lit : g_game.px, (size_t)g_game.w * g_game.h * 4);
    if (draw_ui(&g_shown)) g_dirty = true;
    const SidePicture *side = ui_side();
    if (had_side != (side != NULL) || (side && side->serial != side_serial)) g_dirty = true;
    had_side = side != NULL;
    if (side) side_serial = side->serial;
    if (!g_dirty) return;
    uint64_t t = SDL_GetTicksNS();
    window_present(&g_shown, side);
    g_dirty = false;
    t = SDL_GetTicksNS() - t;
    g_present_ns += t; g_presents++;
    if (t > g_present_max && g_presents > 3) g_present_max = t;
}

void host_init(void) {
    automation_open();
    if (!g_automated && !window_open()) fatal("cannot open a window: %s", SDL_GetError());
    input_open();
    audio_out_open();
    audio_out_volume(setting_int("volume", 100));
    light_settings();
}

void host_start(void) {
    event_bind(EV_HOST, on_host);
    event_bind(EV_VBLANK, on_vblank);
    g_ms = cpu_now() / ICOUNT_HZ * 1000 + cpu_now() % ICOUNT_HZ * 1000 / ICOUNT_HZ;
    event_at(EV_HOST, ms_to_icount(g_ms + 1));
    event_at(EV_VBLANK, vga_next_vblank(cpu_now()));
    automation_start();
    g_start_wall = SDL_GetTicksNS();
    g_wall_base = g_start_wall - g_ms * NS_PER_MS;
    if (!g_automated) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);       /* mostly asleep; late wake-ups would be heard */
}

/* DOS programs leave messages on the text screen; show them until a key is pressed. */
static void show_last_text(void) {
    char line[81];
    bool any = false;
    for (int y = 0; y < 25 && vga_mode() <= 3; y++) if (vga_text_line(y, line, sizeof line)) { log_msg("screen: %s", line); any = true; }
    if (!any || g_window_closed || !window_visible()) return;
    vga_render(&g_game);
    light_picture(true, &(bool){ false });
    window_present(&g_game, NULL);
    for (SDL_Event e; SDL_WaitEvent(&e);) {
        if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) break;
        window_event(&e);
    }
}

void host_shutdown(void) {
    double wall = (double)(SDL_GetTicksNS() - g_start_wall) / NS_PER_MS;
    log_msg("host: %llu virtual ms in %.0f ms (%.2fx), %u pictures (average %.2f ms, longest %.2f ms), %u stalls", (unsigned long long)g_ms, wall,
            (double)g_ms / (wall > 0 ? wall : 1), g_presents, g_presents ? (double)g_present_ns / g_presents / NS_PER_MS : 0,
            (double)g_present_max / NS_PER_MS, g_stalls);
    light_report();
    show_last_text();
    automation_close();
    audio_out_close();
    input_close();
    window_close();
    SDL_Quit();
}
