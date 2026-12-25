/* Faults of the older releases that a later one no longer has, put right for the older ones as well. With ui=0 the program is the game
 * of its year, faults included. Not needed here: since 1.3 Esc in a cutscene skips it instead of freezing it; our pause menu opens. */
#include "hooks.h"
#include "../ui/run.h"

/* 1.0, 0000:1c21 (fixed in 1.1): the end of a title picture frees two palette tables that are made once and used again. */
int hook_fix_palettes(void) {
    if (!ui_on()) return HOOK_CONTINUE;
    R.ip = pop16(); R.cs = pop16();             /* the retf behind it */
    return HOOK_JUMP;
}
/* 1.0, 06cb:00ef (fixed in 1.1): the tile above the room and beside its last column. It has no number; the wrong one made a floor that
 * falls there write behind an array, over the flag of the checkpoint on level 3. Arguments: row [bp+6], column [bp+8]. */
int hook_fix_tile(void) {
    if (!ui_on() || (int16_t)rd16(R.ss, (uint16_t)(R.bp + 6)) >= 0 || rd16(R.ss, (uint16_t)(R.bp + 8)) < 10) return HOOK_CONTINUE;
    R.a.x = 30;                                 /* no tile */
    R.ip = 0x0120;
    return HOOK_JUMP;
}
/* 1.0, 0c79:7220 (fixed in 1.1): a sound that was not loaded was played from the start of the memory. Argument: far pointer, retf 4. */
int hook_fix_sound(void) {
    if (!ui_on() || rd16(R.ss, (uint16_t)(R.sp + 4)) || rd16(R.ss, (uint16_t)(R.sp + 6))) return HOOK_CONTINUE;
    R.ip = pop16(); R.cs = pop16();
    R.sp += 4;
    return HOOK_JUMP;
}
/* 1.0, 1.1, 1.3 (fixed in 1.4): the high scores show -1:59 for a player who won on level 13 after the hour. Before each line; [bp-2] = its number. */
int hook_fix_score(void) {
    uint16_t minutes = (uint16_t)(AT(SCORE_LIST) + 29 * rd16(R.ss, (uint16_t)(R.bp - 2)) + 25);
    if (ui_on() && !G16(minutes)) { G16_SET(minutes, 1); G16_SET(minutes + 2, 0); }
    return HOOK_CONTINUE;
}
