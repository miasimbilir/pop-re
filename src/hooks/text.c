/* The game's own messages in the player's language. With English selected the hooks change nothing, neither registers nor memory below 640 KB.
 *
 * Messages: the finished text on its way to the game's text drawing is compared with the original formats, which are read from the player's
 * program in memory; a match is replaced by the text of lang/game_<code>.txt, and stays English without one. The letters come from an own copy of
 * the game's font in upper memory, which the game never touches. Pictures with text: text_story.c. */
#include "text.h"
#include <stddef.h>

enum {
    OWN_SEG = 0xD000, STRING = 0x4000,          /* the font at offset 0, the translated string behind it */
    PORT_FONT = 0x2C                            /* in the drawing port: far pointer to the font */
};
static bool g_ready;                            /* this is the program that the addresses belong to, and its font is known */
static bool g_installed;                        /* the extended font is at OWN_SEG; written when another language is needed for the first time */

/* 0c79:3951: the graphics mode was set, the game is about to convert its font */
int hook_font(void) {
    const uint8_t code[4] = { 0xC4, 0x06, AT(DEFAULT_FONT) & 0xFF, AT(DEFAULT_FONT) >> 8 };
    g_ready = !memcmp(M + LIN(R.cs, R.ip), code, 4) && G8(AT(GRAPHICS_MODE)) == 5 && font_ready();
    if (!g_ready) log_msg("text: unknown program or graphics mode, the game's texts stay as they are");
    return HOOK_CONTINUE;
}

/* ---- messages ---- */
#define FORMAT(name) offsetof(Addresses, name)
static const struct { const char *key; size_t at, more; } FORMATS[] = {        /* the original format; more = text behind it, 0 = none */
    { GAME_KEY("level"), FORMAT(T_LEVEL) }, { GAME_KEY("minutes_left"), FORMAT(T_MINUTES_LEFT) },
    { GAME_KEY("seconds_left"), FORMAT(T_SECONDS_LEFT) }, { GAME_KEY("one_second_left"), FORMAT(T_ONE_SECOND_LEFT) },
    { GAME_KEY("time_expired"), FORMAT(T_TIME_EXPIRED) }, { GAME_KEY("press_button"), FORMAT(T_PRESS_BUTTON) },
    { GAME_KEY("paused"), FORMAT(T_PAUSED) }, { GAME_KEY("sound_on"), FORMAT(T_SOUND_ON) },
    { GAME_KEY("sound_off"), FORMAT(T_SOUND_OFF) }, { GAME_KEY("joystick_mode"), FORMAT(T_JOYSTICK_MODE) },
    { GAME_KEY("joystick_not_found"), FORMAT(T_JOYSTICK_NOT_FOUND) }, { GAME_KEY("joystick_unavailable"), FORMAT(T_JOYSTICK_UNAVAILABLE) },
    { GAME_KEY("keyboard_mode"), FORMAT(T_KEYBOARD_MODE) }, { GAME_KEY("game_saved"), FORMAT(T_GAME_SAVED) },
    { GAME_KEY("game_not_saved"), FORMAT(T_GAME_NOT_SAVED) }, { GAME_KEY("potion_status"), FORMAT(T_POTION_STATUS) },
    { GAME_KEY("loading"), FORMAT(T_LOADING) }, { GAME_KEY("potion_dialog"), FORMAT(T_POTION_DIALOG), FORMAT(T_ANY_MESSAGE_TAIL) },
    { GAME_KEY("system_error"), FORMAT(T_SYSTEM_ERROR) }, { GAME_KEY("drive_protected"), FORMAT(T_DRIVE_PROTECTED) },
    { GAME_KEY("drive_not_ready"), FORMAT(T_DRIVE_NOT_READY) }, { GAME_KEY("drive_unreadable"), FORMAT(T_DRIVE_UNREADABLE) },
    { GAME_KEY("insert_disk"), FORMAT(T_INSERT_DISK) }, { GAME_KEY("disk_name"), FORMAT(T_DISK_NAME) },
    { GAME_KEY("no_memory"), FORMAT(T_NO_MEMORY) }, { GAME_KEY("no_digital_sound"), FORMAT(T_NO_DIGITAL_SOUND) },
    { GAME_KEY("no_midi_sound"), FORMAT(T_NO_MIDI_SOUND) }, { GAME_KEY("any_message"), FORMAT(T_ANY_MESSAGE) },
};
static uint16_t format_at(size_t field) { return *(const uint16_t *)((const char *)&g_addresses[g_version] + field); }
enum { MAX_TEXT = 512, MAX_ARGS = 3 };
typedef char Args[MAX_ARGS][MAX_TEXT];

static int read_string(uint16_t seg, uint16_t off, char *s, int size) {
    int n = 0;
    while (n < size - 1 && (s[n] = (char)rd8(seg, (uint16_t)(off + n)))) n++;
    s[n] = 0;
    return n;
}
/* Can the format f have produced s? Collects the values of %d, %c, %s and %Fs. */
static bool match(const char *f, const char *s, Args arg, int n) {
    for (; *f != '%'; f++, s++) { if (*f != *s) return false; if (!*f) return true; }
    f++;
    f += *f == 'F';
    char kind = *f++;
    if (n == MAX_ARGS || !strchr("dcs", kind)) return false;
    for (int len = 1; s[len - 1] && (kind != 'c' || len == 1) && (kind != 'd' || (s[len - 1] >= '0' && s[len - 1] <= '9')); len++)
        if (match(f, s + len, arg, n + 1)) { memcpy(arg[n], s, (size_t)len); arg[n][len] = 0; return true; }
    return false;
}
/* The translation of s in the codes of the extended font; returns the length, 0 = no translation. */
static int translate(const char *s, bool bottom, uint8_t *out, int size) {
    static Args args[3];                        /* one set per level: a value can be a message itself */
    static int level;
    char format[MAX_TEXT];
    if (level == 3) return 0;
    char (*arg)[MAX_TEXT] = args[level];
    for (int i = 0; i < (int)(sizeof FORMATS / sizeof *FORMATS); i++) {
        if (format_at(FORMATS[i].at) == 0xFFFF) continue;       /* a text of another release */
        int n = read_string(GAME_DS, format_at(FORMATS[i].at), format, MAX_TEXT);
        if (FORMATS[i].more) read_string(GAME_DS, format_at(FORMATS[i].more), format + n, MAX_TEXT - n);
        const char *t = game_text(FORMATS[i].key);
        if (!n || !t || !match(format, s, arg, 0)) continue;
        bool backwards = !strncmp(format, "PAGE ", 5);   /* 'WORD %d LINE %d PAGE %d' of 1.0; the later releases name the page first */
        n = 0;
        for (uint32_t ch; (ch = utf8_next(&t)) && n < size - 1;) {
            if (ch != '{') { out[n++] = ch == '\n' ? '\r' : (uint8_t)font_code(ch, bottom); continue; }
            const char *a = arg[(backwards ? '3' - *t : *t - '1') % MAX_ARGS];
            t += 2;                             /* {1} */
            level++;
            int len = translate(a, bottom, out + n, size - n);
            level--;
            if (len) n += len; else while (*a && n < size - 1) out[n++] = (uint8_t)*a++;
        }
        out[n] = 0;
        return n;
    }
    return 0;
}

/* 0c79:3e4f draws a text; arguments: far rectangle, x align, y align, far string. The last one is at SS:SP+4. The hook can run twice for one call. */
int hook_show_text(void) {
    uint16_t arg = (uint16_t)(R.sp + 4), seg = rd16(R.ss, (uint16_t)(arg + 2)), font = (uint16_t)(G16(AT(PORT)) + PORT_FONT);
    if (!g_ready || seg == OWN_SEG) return HOOK_CONTINUE;
    if (!lang_now()->game) {
        if (G16(font + 2) == OWN_SEG) { G16_SET(font, G16(AT(DEFAULT_FONT))); G16_SET(font + 2, G16(AT(DEFAULT_FONT) + 2)); }  /* the language was changed */
        if (G16(AT(STATUS_TOP)) == 192) G16_SET(AT(STATUS_TOP), 193);
        return HOOK_CONTINUE;
    }
    if (!g_installed) {
        unsigned size = font_write(OWN_SEG);
        g_installed = size && size <= STRING;
        if (!g_installed) { log_msg("text: no room for a font of %u bytes", size); g_ready = false; return HOOK_CONTINUE; }
    }
    G16_SET(font, 0); G16_SET(font + 2, OWN_SEG);
    G16_SET(AT(STATUS_TOP), 192);                   /* one row more for the accents of capital letters: it is empty otherwise */
    char s[MAX_TEXT];
    read_string(seg, rd16(R.ss, arg), s, sizeof s);
    bool bottom = rd16(R.ss, (uint16_t)(arg + 4)) == 1;                         /* only the message line is aligned at the bottom */
    if (translate(s, bottom, M + LIN(OWN_SEG, STRING), MAX_TEXT)) { wr16(R.ss, arg, STRING); wr16(R.ss, (uint16_t)(arg + 2), OWN_SEG); }
    return HOOK_CONTINUE;
}

/* 0000:1c7a in the function that draws the pictures of the title: index [bp+10], image list [bp+0e], DX:AX = the decoded picture: height, width, stride, pixels */
int hook_title_picture(void) {
    if (!g_ready || !(R.d.x | R.a.x)) return HOOK_CONTINUE;
    int index = rd16(R.ss, (uint16_t)(R.bp + 0x10)), list = rd16(R.ss, (uint16_t)(R.bp + 0x0E));
    int id = index + (list == G16(AT(CHTAB_40)) ? 41 : list == G16(AT(CHTAB_50)) ? 51 : 0);
    story_picture(id, M + LIN(R.d.x, R.a.x) + 6, rd16(R.d.x, (uint16_t)(R.a.x + 2)), rd16(R.d.x, R.a.x));
    return HOOK_CONTINUE;
}
