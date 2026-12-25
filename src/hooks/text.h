/* Shared by text.c and text_story.c. */
#ifndef HOOKS_TEXT_H
#define HOOKS_TEXT_H
#include "hooks.h"
#include "../ui/lang.h"

#define GAME_KEY(key) key                       /* a key of lang/game_<code>.txt; tools/make_lang.py checks that it exists */

/* Changes a decoded picture of TITLE.DAT (one byte per pixel): the page in the current language, and the credit of the recompilation.
 * False: nothing to change, or no text for this page; it stays as it is. */
bool story_picture(int id, uint8_t *px, int w, int h);
#endif
