/* Languages: shared by lang.c, font.c and src/hooks/text*.c; the functions for menu texts are in ui.h.
 * A new language is a line in lang/languages.txt, the files lang/ui_<code>.txt and lang/game_<code>.txt, and any letters that are still missing
 * in font.c (table OWN) and src/hooks/text_story.c (MARKED, DRAWN); tools/make_lang.py says which. */
#ifndef LANG_H
#define LANG_H
#include "ui.h"

/* src/ui/lang_data.c, made by tools/make_lang.py. The texts of a language stand in the order of the sorted keys; UTF-8, '\n' = line break,
 * NULL = no text: menus then show the first language (English), the game its own text. */
typedef struct { const char *code, *name; const char *const *ui, *const *game; } Language;      /* code as in ISO 639-1, own name; game NULL = English */
extern const Language lang_table[];
extern const char *const lang_ui_keys[], *const lang_game_keys[];
extern const int lang_count, lang_ui_count, lang_game_count;
const Language *lang_now(void);
void lang_force(const char *code);              /* for this run, whatever the settings say */
const char *game_text(const char *key);         /* the current language's text of lang/game_<code>.txt, or NULL */

/* For the options page. Choice 0 = the system's language, 1 .. lang_choices() - 1 = the languages of lang/languages.txt. */
int  lang_choices(void);
int  lang_choice(void);                         /* the setting; an unknown one counts as 0 */
const char *lang_choice_name(int i);            /* "System" in the current language, else the language's own name */
void lang_choose(int i);                        /* applied at once, kept in settings.ini */

uint32_t utf8_next(const char **s);             /* the next character; 0 at the end, '?' for broken bytes */

/* The font for the game's own text engine: the built-in glyphs with one more row on top, then the letters of font.c.
 * Same format as the game's converted font (one byte per pixel); returns the size, 0 without a built-in font. */
bool font_ready(void);                          /* reads the built-in glyphs once, before the game converts them */
unsigned font_write(uint16_t seg);
int  font_code(uint32_t ch, bool bottom);       /* its code in that font; bottom = for the bottom line, where descenders are off screen */
#endif
