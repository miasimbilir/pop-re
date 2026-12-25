/* Input: the PC keyboard, gamepads mapped to keyboard keys, menus, and key names for scripts and settings.
 *
 * Every key has a set of sources that hold it (keyboard, pad, script); the machine sees one make code when the first
 * source presses it and one break code when the last one lets go. Like a PC keyboard, the key pressed last repeats:
 * 500 ms after the press, then 30 times a second, on the virtual clock.
 *
 * Gamepads work everywhere because they press the keys the game knows. The d-pad and the left stick are the arrow keys;
 * the other buttons can be changed with settings named pad_<SDL button name> = <keys>, e.g. pad_a=shift or pad_back=ctrl+a.
 *
 * A key belongs to whoever had the input when it was pressed, the game or a menu (ui_active). When a menu opens, the game sees
 * all its keys released; when it closes, keys that are still held stay unknown to the game until they are pressed again.
 *
 * The game reads one key per frame and then empties the BIOS buffer: Esc right behind an arrow key would be lost. Esc, Enter and
 * Space therefore wait until the game has read what came before them.
 *
 * Letters go by the player's keyboard layout, all other keys by their place. While the game asks for a name (ui_typing) the
 * layout decides about everything that can be printed, and the pad works as in a menu.
 *
 * The menus ask what the player touched last, a key or a gamepad and which make, to show pictures of the right buttons. */
#include "host.h"
#include "../ui/ui.h"
#include "../ui/run.h"

#define REPEAT_DELAY  500
#define REPEAT_PERIOD 33
#define MENU_DELAY    400
#define MENU_PERIOD   100

typedef struct { const char *name; SDL_Scancode sdl; uint8_t key; } KeyInfo;
#define K(name, sdl, code) { name, SDL_SCANCODE_##sdl, code }
#define E(name, sdl, code) { name, SDL_SCANCODE_##sdl, KEY_EXT | code }
static const KeyInfo KEYS[] = {
    K("esc", ESCAPE, 0x01), K("1", 1, 0x02), K("2", 2, 0x03), K("3", 3, 0x04), K("4", 4, 0x05), K("5", 5, 0x06), K("6", 6, 0x07),
    K("7", 7, 0x08), K("8", 8, 0x09), K("9", 9, 0x0A), K("0", 0, 0x0B), K("minus", MINUS, 0x0C), K("equals", EQUALS, 0x0D),
    K("backspace", BACKSPACE, 0x0E), K("tab", TAB, 0x0F), K("q", Q, 0x10), K("w", W, 0x11), K("e", E, 0x12), K("r", R, 0x13),
    K("t", T, 0x14), K("y", Y, 0x15), K("u", U, 0x16), K("i", I, 0x17), K("o", O, 0x18), K("p", P, 0x19), K("lbracket", LEFTBRACKET, 0x1A),
    K("rbracket", RIGHTBRACKET, 0x1B), K("enter", RETURN, 0x1C), K("ctrl", LCTRL, 0x1D), K("a", A, 0x1E), K("s", S, 0x1F),
    K("d", D, 0x20), K("f", F, 0x21), K("g", G, 0x22), K("h", H, 0x23), K("j", J, 0x24), K("k", K, 0x25), K("l", L, 0x26),
    K("semicolon", SEMICOLON, 0x27), K("apostrophe", APOSTROPHE, 0x28), K("grave", GRAVE, 0x29), K("shift", LSHIFT, 0x2A),
    K("backslash", BACKSLASH, 0x2B), K("z", Z, 0x2C), K("x", X, 0x2D), K("c", C, 0x2E), K("v", V, 0x2F), K("b", B, 0x30), K("n", N, 0x31),
    K("m", M, 0x32), K("comma", COMMA, 0x33), K("period", PERIOD, 0x34), K("slash", SLASH, 0x35), K("rshift", RSHIFT, 0x36),
    K("kp*", KP_MULTIPLY, 0x37), K("alt", LALT, 0x38), K("space", SPACE, 0x39), K("capslock", CAPSLOCK, 0x3A),
    K("f1", F1, 0x3B), K("f2", F2, 0x3C), K("f3", F3, 0x3D), K("f4", F4, 0x3E), K("f5", F5, 0x3F), K("f6", F6, 0x40), K("f7", F7, 0x41),
    K("f8", F8, 0x42), K("f9", F9, 0x43), K("f10", F10, 0x44), K("numlock", NUMLOCKCLEAR, 0x45), K("scrolllock", SCROLLLOCK, 0x46),
    K("kp7", KP_7, 0x47), K("kp8", KP_8, 0x48), K("kp9", KP_9, 0x49), K("kp-", KP_MINUS, 0x4A), K("kp4", KP_4, 0x4B), K("kp5", KP_5, 0x4C),
    K("kp6", KP_6, 0x4D), K("kpplus", KP_PLUS, 0x4E), K("kp1", KP_1, 0x4F), K("kp2", KP_2, 0x50), K("kp3", KP_3, 0x51), K("kp0", KP_0, 0x52),
    K("kp.", KP_PERIOD, 0x53), K("oem102", NONUSBACKSLASH, 0x56), K("f11", F11, 0x57), K("f12", F12, 0x58),
    E("kpenter", KP_ENTER, 0x1C), E("rctrl", RCTRL, 0x1D), E("kp/", KP_DIVIDE, 0x35), E("ralt", RALT, 0x38), E("home", HOME, 0x47),
    E("up", UP, 0x48), E("pgup", PAGEUP, 0x49), E("left", LEFT, 0x4B), E("right", RIGHT, 0x4D), E("end", END, 0x4F), E("down", DOWN, 0x50),
    E("pgdn", PAGEDOWN, 0x51), E("ins", INSERT, 0x52), E("del", DELETE, 0x53),
};
#undef K
#undef E

static uint8_t g_from_sdl[SDL_SCANCODE_COUNT];  /* SDL scancode -> key, 0 = none */
static uint8_t g_held[KEY_COUNT];               /* sources that hold the key; the game knows about it */
static uint8_t g_muted[KEY_COUNT];              /* sources that hold it, but the press went to a menu or was taken back */
static bool g_menu;                             /* ui_active() at the last look */
static struct { int key, holder; uint64_t at; } g_menu_repeat;      /* holder: key, or PAD_HOLDER + button; -1 = off */
static struct { int key; bool released; uint64_t until; } g_late;           /* a key that waits, 0 = none */
static uint64_t g_sent_ms;
static int g_repeat_key;
static uint64_t g_repeat_at;
static uint8_t g_pressed_as[SDL_SCANCODE_COUNT];        /* the key that went down for this one, 0 = none; the layout may change meanwhile */
static uint8_t g_letter[26];
static bool g_text_input;                       /* the window delivers text */
static enum { NOTHING, A_KEY, A_PAD } g_touched;        /* by the player, last */

/* ---- keys ---- */
static void send(int key, bool down) {
    g_sent_ms = host_ms();
    if (key == 0x01 && down) ui_esc_sent();
    if (key & KEY_EXT) kbd_scancode(0xE0);
    kbd_scancode((uint8_t)((key & 0x7F) | (down ? 0 : 0x80)));
}
static bool keys_unread(void) {                 /* scancodes are on their way, or the ring at 0040:001A is not empty */
    return host_ms() - g_sent_ms < 4 || rd16(0x40, 0x1A) != rd16(0x40, 0x1C);
}
static void late_key(uint64_t ms) {
    if (!g_late.key || (keys_unread() && ms < g_late.until)) return;
    send(g_late.key, true);
    if (g_late.released) send(g_late.key, false);
    g_late.key = 0;
}
static void game_key(int key, int source, bool down) {
    uint8_t before = g_held[key];
    g_held[key] = (uint8_t)(down ? before | source : before & ~source);
    if (!before == !g_held[key]) return;
    if (down && !g_late.key && (key == 0x01 || key == 0x1C || key == 0x39) && keys_unread()) {
        g_late.key = key; g_late.released = false; g_late.until = host_ms() + 500;
    } else if (key == g_late.key) g_late.released = !down;
    else send(key, down);
    if (down) { g_repeat_key = key; g_repeat_at = host_ms() + REPEAT_DELAY; }
    else if (g_repeat_key == key) g_repeat_key = 0;
}
static int menu_key(int key) {                  /* UiKey, -1 = no meaning in a menu */
    switch (key) {
    case KEY_EXT | 0x48: case 0x48: return UI_UP;
    case KEY_EXT | 0x50: case 0x50: return UI_DOWN;
    case KEY_EXT | 0x4B: case 0x4B: return UI_LEFT;
    case KEY_EXT | 0x4D: case 0x4D: return UI_RIGHT;
    case 0x1C: case KEY_EXT | 0x1C: case 0x39: return UI_OK;
    case 0x01: case 0x0E: return UI_BACK;
    default: return -1;
    }
}
static void menu_press(int k, int holder) {
    if (k < 0) return;
    g_menu_repeat.holder = k <= UI_RIGHT ? holder : -1;
    g_menu_repeat.key = k; g_menu_repeat.at = host_ms() + MENU_DELAY;
    ui_input((UiKey)k);
}
static void pads_mute(void);
/* Notices that a menu opened or closed since the last look. */
static void menu_watch(void) {
    if (ui_active() == g_menu) return;
    g_menu = !g_menu;
    g_menu_repeat.holder = -1;
    if (!g_menu) return;
    g_late.key = 0;
    pads_mute();
    for (int k = 0; k < KEY_COUNT; k++) {
        g_muted[k] |= g_held[k] & ~SRC_PAD;
        if (g_held[k]) game_key(k, g_held[k], false);
    }
}
void input_key(int key, int source, bool down) {
    menu_watch();
    if (down && source == SRC_SCRIPT) g_touched = A_KEY;
    if (!down) {
        g_muted[key] &= (uint8_t)~source;
        if (g_menu_repeat.holder == key) g_menu_repeat.holder = -1;
        if (g_held[key] & source) game_key(key, source, false);
    } else if (g_menu) {
        if ((g_held[key] | g_muted[key]) & source) return;
        g_muted[key] |= (uint8_t)source;
        menu_press(menu_key(key), key);
    } else if (!(g_muted[key] & source)) game_key(key, source, true);
}
static void release_all(int source) { for (int k = 0; k < KEY_COUNT; k++) if ((g_held[k] | g_muted[k]) & source) input_key(k, source, false); }

static int key_by_name(const char *name, size_t n) {
    for (size_t i = 0; i < SDL_arraysize(KEYS); i++)
        if (strlen(KEYS[i].name) == n && !SDL_strncasecmp(KEYS[i].name, name, n)) return KEYS[i].key;
    return 0;
}
int input_parse_keys(const char *text, int keys[KEY_COMBO]) {
    int count = 0;
    while (*text) {
        size_t n = strcspn(text, "+");
        int k = key_by_name(text, n);
        if (!k || count == KEY_COMBO) return 0;
        keys[count++] = k;
        text += n;
        if (*text == '+') text++;
    }
    return count;
}

/* ---- gamepads ---- */
enum { MAX_PADS = 8, PAD_LT = SDL_GAMEPAD_BUTTON_COUNT, PAD_RT, PAD_BUTTONS,                    /* triggers and stick count as buttons */
       STICK_LEFT = PAD_BUTTONS, STICK_RIGHT, STICK_UP, STICK_DOWN, PAD_CONTROLS, PAD_HOLDER = 0x1000 };
enum { TRIGGER_ON = 12000, STICK_ON = 14000, STICK_OFF = 11000 };
static SDL_Gamepad *g_pads[MAX_PADS];
static struct { int count, keys[KEY_COMBO]; } g_pad_map[PAD_BUTTONS];
static bool g_stick_active[MAX_PADS];
static bool g_pad_on[PAD_CONTROLS], g_pad_muted[PAD_CONTROLS];              /* held on any pad; the press does not belong to the game */
static bool g_resume;                           /* the pause button is held to go on, see below */
static int g_key_up, g_key_down, g_key_left, g_key_right, g_key_esc, g_key_enter;
static SDL_Joystick *g_test_pad;
static SDL_JoystickID g_test_pad_id;
static int g_pad_used;                          /* its slot */

static const char *pad_button_name(int b) {
    return b == PAD_LT ? "lefttrigger" : b == PAD_RT ? "righttrigger" : SDL_GetGamepadStringForButton((SDL_GamepadButton)b);
}
static const char *pad_default(int b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:    return "up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  return "down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  return "left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "right";
    case SDL_GAMEPAD_BUTTON_SOUTH:      return "up";                /* jump */
    case SDL_GAMEPAD_BUTTON_EAST:       return "down";              /* crouch, put the sword away */
    case SDL_GAMEPAD_BUTTON_WEST:                                   /* careful step, hang on, drink, strike */
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
    case PAD_LT: case PAD_RT:           return "shift";
    case SDL_GAMEPAD_BUTTON_NORTH:      return "space";             /* time left */
    case SDL_GAMEPAD_BUTTON_BACK:       return "enter";
    case SDL_GAMEPAD_BUTTON_START:      return "esc";               /* pause */
    default:                            return "";
    }
}
static void pad_map_load(void) {
    for (int b = 0; b < PAD_BUTTONS; b++) {
        char key[48];
        SDL_snprintf(key, sizeof key, "pad_%s", pad_button_name(b));
        const char *text = setting_get(key, pad_default(b));
        g_pad_map[b].count = input_parse_keys(text, g_pad_map[b].keys);
        if (*text && SDL_strcasecmp(text, "none") && !g_pad_map[b].count) log_msg("input: unknown key in setting %s=%s", key, text);
    }
    g_key_up = key_by_name("up", 2); g_key_down = key_by_name("down", 4);
    g_key_left = key_by_name("left", 4); g_key_right = key_by_name("right", 5);
    g_key_esc = key_by_name("esc", 3); g_key_enter = key_by_name("enter", 5);
}
static void pad_added(SDL_JoystickID id) {
    int slot = -1;
    for (int i = MAX_PADS; i-- > 0;) {
        if (!g_pads[i]) slot = i;
        else if (SDL_GetGamepadID(g_pads[i]) == id) return;
    }
    if (slot < 0 || !(g_pads[slot] = SDL_OpenGamepad(id))) return;
    g_stick_active[slot] = false;
    log_msg("input: gamepad connected: %s", SDL_GetGamepadName(g_pads[slot]));
}
static void pad_removed(SDL_JoystickID id) {
    for (int i = 0; i < MAX_PADS; i++)
        if (g_pads[i] && SDL_GetGamepadID(g_pads[i]) == id) {
            log_msg("input: gamepad disconnected: %s", SDL_GetGamepadName(g_pads[i]));
            SDL_CloseGamepad(g_pads[i]);
            g_pads[i] = NULL;
        }
}
/* Left stick -> up to two directions. A direction counts when it is more than half of the stronger one, so the four
 * straight directions are wider (53 degrees) than the diagonals (37 degrees): running does not turn into jumping. */
static void stick_read(int i, bool on[PAD_CONTROLS]) {
    float x = SDL_GetGamepadAxis(g_pads[i], SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(g_pads[i], SDL_GAMEPAD_AXIS_LEFTY);
    float ax = SDL_fabsf(x), ay = SDL_fabsf(y);
    g_stick_active[i] = SDL_sqrtf(x * x + y * y) > (g_stick_active[i] ? STICK_OFF : STICK_ON);
    if (!g_stick_active[i]) return;
    if (ax * 2 > ay) on[x < 0 ? STICK_LEFT : STICK_RIGHT] = true;
    if (ay * 2 > ax) on[y < 0 ? STICK_UP : STICK_DOWN] = true;
}
/* Is the game in the loop of its "GAME PAUSED" message (image 0000:14d7 in version 1.0, waits for a key)? That is so when
 * the return address of the loop's call is on the stack; the loop's own bytes are checked first. */
static bool game_paused(void) {
    uint16_t seg = (uint16_t)(IMAGE_SEG + AT(PAUSE_LOOP_SEG)), loop = AT(PAUSE_LOOP);
    if (!g_version_known || rd8(seg, loop) != 0x0E || rd8(seg, (uint16_t)(loop + 1)) != 0xE8) return false;     /* push cs, call */
    if (R.cs == seg && R.ip >= loop && R.ip < loop + 8) return true;
    for (int i = 0; i < 128; i += 2) if (rd16(R.ss, (uint16_t)(R.sp + i)) == loop + 4 && rd16(R.ss, (uint16_t)(R.sp + i + 2)) == seg) return true;
    return false;
}
static int pad_menu_key(int control) {
    switch (control) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:    case STICK_UP:    return UI_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  case STICK_DOWN:  return UI_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  case STICK_LEFT:  return UI_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: case STICK_RIGHT: return UI_RIGHT;
    case SDL_GAMEPAD_BUTTON_SOUTH: return UI_OK;
    case SDL_GAMEPAD_BUTTON_EAST:  case SDL_GAMEPAD_BUTTON_BACK: return UI_BACK;
    case SDL_GAMEPAD_BUTTON_START: return UI_MENU;
    default: return -1;
    }
}
static void pads_mute(void) { for (int c = 0; c < PAD_CONTROLS; c++) g_pad_muted[c] |= g_pad_on[c]; }
static void pads_poll(void) {
    static bool were_open;
    bool want[KEY_COUNT] = { false }, on[PAD_CONTROLS] = { false }, open = false;
    int by[PAD_CONTROLS] = { 0 };                       /* the pad it is held on */
    for (int i = 0; i < MAX_PADS; i++) {
        bool mine[PAD_CONTROLS] = { false };
        if (!g_pads[i]) continue;
        open = true;
        for (int b = 0; b < PAD_BUTTONS; b++)
            mine[b] = b >= PAD_LT ? SDL_GetGamepadAxis(g_pads[i], b == PAD_LT ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_ON
                                  : SDL_GetGamepadButton(g_pads[i], (SDL_GamepadButton)b);
        stick_read(i, mine);
        for (int c = 0; c < PAD_CONTROLS; c++) if (mine[c]) { on[c] = true; by[c] = i; }
    }
    if (!open && !were_open) return;
    were_open = open;
    const int stick_key[4] = { g_key_left, g_key_right, g_key_up, g_key_down };
    for (int c = 0; c < PAD_CONTROLS; c++) {
        bool pressed = on[c] && !g_pad_on[c];
        g_pad_on[c] = on[c];
        if (pressed) { g_touched = A_PAD; g_pad_used = by[c]; }
        if (!on[c]) {
            g_pad_muted[c] = false;
            if (g_menu_repeat.holder == PAD_HOLDER + c) g_menu_repeat.holder = -1;
        } else if (pressed && (g_menu || ui_typing())) {
            g_pad_muted[c] = true;
            menu_press(pad_menu_key(c), PAD_HOLDER + c);
            menu_watch();                       /* the press may have closed the menu */
        } else if (!g_pad_muted[c]) {
            if (c >= STICK_LEFT) want[stick_key[c - STICK_LEFT]] = true;
            else for (int k = 0; k < g_pad_map[c].count; k++) want[g_pad_map[c].keys[k]] = true;
        }
    }
    /* In the game's own pause another Esc only advances one frame; Enter goes on. The pause button should do both. */
    if (!want[g_key_esc]) g_resume = false;
    else if (!(g_held[g_key_esc] & SRC_PAD) && game_paused()) g_resume = true;
    if (g_resume) { want[g_key_esc] = false; want[g_key_enter] = true; }
    for (int k = 1; k < KEY_COUNT; k++) if (want[k] != ((g_held[k] & SRC_PAD) != 0)) input_key(k, SRC_PAD, want[k]);
}

PadStyle input_pad(void) {
    int i = g_pad_used;
    if (!g_pads[i]) for (i = 0; !g_pads[i];) if (++i == MAX_PADS) return PAD_NONE;
    const char *test = g_test_pad && SDL_GetGamepadID(g_pads[i]) == g_test_pad_id ? SDL_getenv("POP_PAD_STYLE") : NULL;
    if (test) return *test == 'p' ? PAD_PLAYSTATION : *test == 'n' ? PAD_NINTENDO : PAD_XBOX;
    switch (SDL_GetGamepadType(g_pads[i])) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return PAD_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: return PAD_NINTENDO;
    default: return PAD_XBOX;
    }
}
bool input_by_pad(void) { return g_touched != A_KEY && input_pad() != PAD_NONE; }

/* Force feedback on every pad that has it. Setting 'rumble' = 0 switches it off. */
void input_rumble(float low, float high, int ms) {
    if (!setting_int("rumble", 1)) return;
    for (int i = 0; i < MAX_PADS; i++)
        if (g_pads[i]) SDL_RumbleGamepad(g_pads[i], (Uint16)(SDL_clamp(low, 0.0f, 1.0f) * 65535), (Uint16)(SDL_clamp(high, 0.0f, 1.0f) * 65535), (Uint32)ms);
}
static bool SDLCALL test_rumble(void *user, Uint16 low, Uint16 high) {
    (void)user;
    if (low || high) log_msg("test pad: rumble %u%% low, %u%% high", (low * 100u + 32767) / 65535, (high * 100u + 32767) / 65535);
    return true;
}

/* Tests without hardware: "attach", "detach", an SDL button name, "lefttrigger", or "stickleft/right/up/down". The environment variable
 * POP_PAD_STYLE = xbox | playstation | nintendo says which make this pad counts as. */
bool input_test_pad(const char *control, bool down) {
    if (!SDL_strcasecmp(control, "attach") && down) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD; d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "Test pad";
        d.Rumble = test_rumble;
        g_test_pad_id = SDL_AttachVirtualJoystick(&d);
        g_test_pad = g_test_pad_id ? SDL_OpenJoystick(g_test_pad_id) : NULL;
        if (!g_test_pad) log_msg("input: no virtual gamepad: %s", SDL_GetError());
        return true;
    }
    if (!g_test_pad) return false;
    if (!SDL_strcasecmp(control, "detach") && down) {
        SDL_CloseJoystick(g_test_pad);
        SDL_DetachVirtualJoystick(g_test_pad_id);
        g_test_pad = NULL;
        return true;
    }
    if (SDL_strstr(control, "trigger"))
        return SDL_SetJoystickVirtualAxis(g_test_pad, control[0] == 'l' ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, down ? 32767 : -32768);
    if (!SDL_strncasecmp(control, "stick", 5)) {
        bool x = control[5] == 'l' || control[5] == 'r', negative = control[5] == 'l' || control[5] == 'u';
        return SDL_SetJoystickVirtualAxis(g_test_pad, x ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_LEFTY, down ? (negative ? -32767 : 32767) : 0);
    }
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(control);
    return b != SDL_GAMEPAD_BUTTON_INVALID && SDL_SetJoystickVirtualButton(g_test_pad, b, down);
}

/* ---- focus ---- */
/* The player went to another window: press the pause key for him, unless a menu is open, time never stops in this mode, or he
 * comes back before the game takes keys again (between levels). */
static bool g_away;
static uint64_t g_away_release;
static void pause_when_away(uint64_t ms) {
    if (g_away_release && ms >= g_away_release) { input_key(g_key_esc, SRC_FOCUS, false); g_away_release = 0; }
    if (!g_away || g_menu || !run_in_play()) return;
    g_away = false;
    if (run_never_stops() || !ui_on()) return;
    input_key(g_key_esc, SRC_FOCUS, true);
    g_away_release = ms + 80;
}

/* ---- host interface ---- */
void input_open(void) {
    g_menu_repeat.holder = -1;
    for (size_t i = 0; i < SDL_arraysize(KEYS); i++) g_from_sdl[KEYS[i].sdl] = KEYS[i].key;
    for (int c = 0; c < 26; c++) g_letter[c] = g_from_sdl[SDL_SCANCODE_A + c];
    g_joy.present = false;                      /* the pad types keys; the game's own joystick mode stays off */
    pad_map_load();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, g_automated ? "1" : "0");
    if (g_automated && !automation_uses_pad()) return;      /* a real pad on the desk must not change a test run */
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) log_msg("input: no gamepad support: %s", SDL_GetError());
}
void input_close(void) {
    for (int i = 0; i < MAX_PADS; i++) if (g_pads[i]) { SDL_CloseGamepad(g_pads[i]); g_pads[i] = NULL; }
}

/* This press comes (or came) as text, too: a printable key without Ctrl (AltGr is Ctrl+Alt), a dead key, the number pad. */
static bool is_text(const SDL_KeyboardEvent *k) {
    bool ctrl = (k->mod & SDL_KMOD_CTRL) && !(k->mod & SDL_KMOD_ALT), pad = k->scancode >= SDL_SCANCODE_KP_DIVIDE && k->scancode <= SDL_SCANCODE_KP_PERIOD;
    if (pad) return k->scancode != SDL_SCANCODE_KP_ENTER;
    return !ctrl && k->key >= ' ' && k->key != SDLK_DELETE && k->key < 0x20000000 /* beyond: keys without a character */;
}
static void keyboard_event(const SDL_KeyboardEvent *k) {
    SDL_Scancode s = k->scancode;
    if (k->repeat || (unsigned)s >= SDL_SCANCODE_COUNT) return;     /* the repeat of this file is used */
    if (k->down) g_touched = A_KEY;
    if (!k->down) {
        if (g_pressed_as[s]) input_key(g_pressed_as[s], SRC_KEYBOARD, false);
        g_pressed_as[s] = 0;
    } else if ((s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER) && (k->mod & SDL_KMOD_ALT)) window_toggle_fullscreen();
    else if (!g_text_input || !is_text(k)) {
        g_pressed_as[s] = k->key >= 'a' && k->key <= 'z' ? g_letter[k->key - 'a'] : g_from_sdl[s];
        if (g_pressed_as[s]) input_key(g_pressed_as[s], SRC_KEYBOARD, true);
    }
}
static void text_input_watch(void) {
    if (ui_typing() == g_text_input) return;
    g_text_input = !g_text_input;
    if (g_text_input) release_all(SRC_KEYBOARD);
    window_text_input(g_text_input);
}

bool input_event(const SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: keyboard_event(&e->key); return true;
    case SDL_EVENT_TEXT_INPUT: if (ui_typing()) ui_type(e->text.text); return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST: release_all(SRC_KEYBOARD); memset(g_pressed_as, 0, sizeof g_pressed_as); g_away = true; return false;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: g_away = false; return false;
    case SDL_EVENT_GAMEPAD_ADDED: pad_added(e->gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_REMOVED: pad_removed(e->gdevice.which); return true;
    default: return false;
    }
}

void input_tick(uint64_t ms) {
    menu_watch();
    text_input_watch();
    pads_poll();
    pause_when_away(ms);
    late_key(ms);
    if ((g_menu || ui_typing()) && g_menu_repeat.holder >= 0 && ms >= g_menu_repeat.at) { g_menu_repeat.at += MENU_PERIOD; ui_input((UiKey)g_menu_repeat.key); }
    if (g_repeat_key && g_repeat_key != g_late.key && ms >= g_repeat_at) { send(g_repeat_key, true); g_repeat_at += REPEAT_PERIOD; }
}
