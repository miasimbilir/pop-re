/* Internal interfaces of the host layer (SDL3 side). The rest of the program uses runtime/machine.h. */
#ifndef HOST_H
#define HOST_H
#include "../runtime/machine.h"
#include "../machine/vga.h"
#include "../ui/ui.h"
#include "version.h"
#include <SDL3/SDL.h>

/* main.c */
extern char g_data_dir[1024];                   /* writable folder, no trailing separator */
extern char g_save_dir[1100];                   /* {data}/saves: PRINCE.SAV, PRINCE.HOF and our own files */
bool host_find_file(const char *name, char *path, size_t size);         /* a file as the game sees it: saves, then the game folder */

const char *game_file(int version, int i);      /* the files that a release needs besides PRINCE.EXE; NULL = no more */
bool game_data_whole(const char *name, const uint8_t *start, size_t start_size, int64_t file_size);

/* setup.c */
int  setup_command(bool identify, const char *from);    /* --prepare, --identify: the exit code */
bool setup_ask(void);                           /* first start: asks for the player's copy; true = the game is in {data}/game */

/* log.c */
void log_open(const char *path);

/* host.c */
uint64_t host_ms(void);                         /* finished virtual milliseconds */
void host_quit_by_user(void);
void host_picture(VgaFrame *f);                 /* for captures: the game's picture with the user interface drawn over it */

/* window.c */
bool window_open(void);
bool window_visible(void);                      /* false in automated runs and with POP_HIDDEN */
void window_close(void);
void window_present(const VgaFrame *f, const SidePicture *side);        /* both must stay valid; f = NULL: show the last ones again */
bool window_event(const SDL_Event *e);          /* true: the event was for the window */
void window_toggle_fullscreen(void);
void window_text_input(bool on);                /* text comes as SDL events, too */
void present_apply_settings(void);              /* reads aspect, filter, fullscreen and volume again and shows the result */
SDL_Surface *window_compose(const VgaFrame *f, const SidePicture *side, int w, int h);  /* the final picture for a w x h output */
void open_link(const char *address);           /* in the player's browser, https; only logged when automated or hidden */
void message_box(uint32_t flags, const char *text);             /* only logged when automated or hidden */

/* light.c */
void light_settings(void);                      /* reads the setting 'torchlight' */
void light_report(void);                        /* to the log: how long it took */
const uint32_t *light_picture(bool changed, bool *redrawn);     /* 320x200, the picture on the screen lit by its torches; NULL: as it is */
const uint32_t *light_detail(const uint32_t *shown, int *scale);        /* the same with the user interface, scale x scale colours per game pixel */

/* input.c: keys are set-1 make codes, KEY_EXT marks the E0 prefix */
enum { KEY_EXT = 0x80, KEY_COUNT = 0x100, KEY_COMBO = 4 };
enum { SRC_KEYBOARD = 1, SRC_PAD = 2, SRC_SCRIPT = 4, SRC_FOCUS = 8 };
void input_open(void);
void input_close(void);
bool input_event(const SDL_Event *e);
void input_tick(uint64_t ms);                   /* key repeat, gamepads */
void input_key(int key, int source, bool down);
int  input_parse_keys(const char *text, int keys[KEY_COMBO]);   /* "ctrl+a" -> number of keys, 0 = unknown name */
bool input_test_pad(const char *control, bool down);            /* virtual gamepad for tests */

/* audio_out.c */
void audio_out_open(void);
void audio_out_close(void);
void audio_out_event(const SDL_Event *e);
void audio_out_tick(void);
void audio_out_volume(int percent);
void audio_out_flush(void);                     /* after a stall */
float audio_out_queued_ms(void);                /* < 0: no running device */
#define AUDIO_TARGET_MS 40.0f

/* automation.c */
void automation_open(void);
bool automation_uses_pad(void);                 /* the input script drives a virtual gamepad */
void automation_start(void);
void automation_tick(uint64_t ms);
void automation_audio(const float *stereo, int frames);
void automation_close(void);
bool automation_testcard(void);                 /* POP_TESTCARD: runs without the game */

/* png.c, sha256.c */
bool png_save(const char *path, const uint32_t *argb, int w, int h, int pitch_px);
uint32_t crc32_update(uint32_t crc, const void *data, size_t n);        /* start with 0 */
void sha256_hex(const void *data, size_t n, char out[65]);
#endif
