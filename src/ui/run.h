/* State of the current run and the small files that go with it (implemented in stats.c). */
#ifndef UI_RUN_H
#define UI_RUN_H
#include "ui.h"

bool ui_on(void);                       /* setting 'ui': 1 by default, 0 in automated runs; read once */
bool run_active(void);                  /* from the first level (or its cutscene) until the title comes back; the demo does not count */
bool run_counts(void);                  /* the run can set a best time: whole hour from level 1, no cheat keys */
bool run_in_play(void);                 /* gameplay frames are running right now: no title, menu, cutscene or ending */

/* The game's clock: DS:4F82 goes 719..1 in every minute, then DS:4F7E loses one. It stands while the prince is dead, in
 * cutscenes, and at the end of level 13. */
enum { RUN_MINUTE = 719, RUN_HOUR = 60 * RUN_MINUTE };
int  run_remaining_frames(void);        /* RUN_HOUR .. 0 */
bool run_hour_runs(void);               /* the game counts the hour now; see above */
uint64_t run_last_frame(void);          /* when the last gameplay frame began, cpu_now() */
static inline int run_seconds(int frames) { return (int)((int64_t)frames * 60 / RUN_MINUTE); }
#endif
