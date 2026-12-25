/* Game events for the user interface: one small function per hooked address, see tools/hooks.py and ui/ui.h. */
#include "hooks.h"
#include "../ui/ui.h"
int hook_start_game(void)    { return ui_event(HK_START_GAME); }
int hook_title(void)         { return ui_event(HK_TITLE); }
int hook_key(void)           { return ui_event(HK_KEY); }
int hook_controls(void)      { return ui_event(HK_CONTROLS); }
int hook_pause_begin(void)   { return ui_event(HK_PAUSE_BEGIN); }
int hook_pause_loop(void)    { return ui_event(HK_PAUSE_LOOP); }
int hook_pause_end(void)     { return ui_event(HK_PAUSE_END); }
int hook_new_game(void)      { return ui_event(HK_NEW_GAME); }
int hook_level_loaded(void)  { return ui_event(HK_LEVEL_LOADED); }
int hook_level_visible(void) { return ui_event(HK_LEVEL_VISIBLE); }
int hook_frame(void)         { return ui_event(HK_FRAME); }
int hook_scene_begin(void)   { return ui_event(HK_SCENE_BEGIN); }
int hook_scene_end(void)     { return ui_event(HK_SCENE_END); }
int hook_ending(void)        { return ui_event(HK_ENDING); }
int hook_ending_music(void)  { return ui_event(HK_ENDING_MUSIC); }
int hook_saved(void)         { return ui_event(HK_SAVED); }
int hook_read_key(void)      { return ui_event(HK_READ_KEY); }
int hook_load(void)          { return ui_event(HK_LOAD); }
int hook_time_text(void)     { return ui_event(HK_TIME_TEXT); }
int hook_death(void)         { return ui_event(HK_DEATH); }
