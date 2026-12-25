/* Language of the user interface and of the translated game texts. Setting 'language' = auto or a code of lang/languages.txt. */
#include "../host/host.h"
#include "lang.h"

static int g_lang = -1;                         /* -1 = look it up */

static int find(const char *code) {             /* "de", also with a region: "de-AT", "de_AT" */
    size_t n = strcspn(code, "-_");
    for (int i = 0; i < lang_count; i++) if (!SDL_strncasecmp(code, lang_table[i].code, n) && !lang_table[i].code[n]) return i;
    return -1;
}
static int system_language(void) {              /* the first of the user's languages that we have */
    const char *test = SDL_getenv("POP_LOCALES");       /* for tests: "pl,fr-CA" instead of the system's languages, automated runs included */
    char codes[64], *next = NULL;
    int count = 0, lang = -1;
    if (test) {
        SDL_strlcpy(codes, test, sizeof codes);
        for (char *c = SDL_strtok_r(codes, ",", &next); c && lang < 0; c = SDL_strtok_r(NULL, ",", &next)) lang = find(c);
    } else if (!g_automated) {
        SDL_Locale **list = SDL_GetPreferredLocales(&count);
        for (int i = 0; list && i < count && lang < 0; i++) lang = find(list[i]->language);
        SDL_free(list);
    }
    return SDL_max(lang, 0);
}
int lang_current(void) {
    if (g_lang < 0) {
        const char *v = setting_get("language", "auto");
        g_lang = find(v);
        if (g_lang < 0) g_lang = system_language();
        log_msg("language: %s (setting '%s')", lang_table[g_lang].code, v);
    }
    return g_lang;
}
const Language *lang_now(void) { return &lang_table[lang_current()]; }
void lang_force(const char *code) { g_lang = SDL_max(find(code), 0); }
void lang_changed(void) { g_lang = -1; }        /* the game's texts follow with the next one shown, see src/hooks/text.c */

int lang_choices(void) { return lang_count + 1; }
int lang_choice(void) { return find(setting_get("language", "auto")) + 1; }
const char *lang_choice_name(int i) { return i > 0 && i <= lang_count ? lang_table[i - 1].name : tr("language_auto"); }
void lang_choose(int i) {
    setting_set("language", i > 0 && i <= lang_count ? lang_table[i - 1].code : "auto");
    lang_changed();
}

static int key_index(const char *const *keys, int count, const char *key) {     /* -1 = unknown */
    for (int low = 0, high = count - 1; low <= high;) {
        int mid = (low + high) / 2, c = strcmp(key, keys[mid]);
        if (!c) return mid;
        if (c < 0) high = mid - 1; else low = mid + 1;
    }
    return -1;
}
const char *tr(const char *key) {
    int i = key_index(lang_ui_keys, lang_ui_count, key);
    const char *s = i < 0 ? key : lang_now()->ui[i];
    return s ? s : lang_table[0].ui[i] ? lang_table[0].ui[i] : key;
}
const char *game_text(const char *key) {
    const char *const *texts = lang_now()->game;
    int i = texts ? key_index(lang_game_keys, lang_game_count, key) : -1;
    return i < 0 ? NULL : texts[i];
}
const char *tr_fill(const char *key, const char *a, const char *b) {
    static char out[4000];
    size_t n = 0;
    out[0] = 0;
    for (const char *s = tr(key); *s && n < sizeof out - 1;)
        if (s[0] == '{' && (s[1] == '1' || s[1] == '2') && s[2] == '}') { SDL_strlcat(out, s[1] == '1' ? a : b, sizeof out); n = strlen(out); s += 3; }
        else { out[n++] = *s++; out[n] = 0; }
    return out;
}
