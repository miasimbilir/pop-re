/* Where the code and the variables of the game are in each release: one line per address, one column per release (runtime/versions.h).
 * 0xFFFF = this release does not have it. Facts from reading the programs; tools/match_versions.py helps to find them. */
#ifndef UI_ADDRESSES_H
#define UI_ADDRESSES_H
#include "../runtime/cpu.h"
#include "../runtime/versions.h"
/*        name                    1.0     1.1     1.3     1.4 */
#define ADDRESSES(X) \
    /* the program */ \
    X(DATA_SEG,              0x1ACE, 0x1B03, 0x1BA3, 0x179F)   /* image segment of DS */ \
    X(FONT_SEG,              0x1A13, 0x1A47, 0x1AEC, 0x173E)   /* image segment of the built-in font, offset 0 */ \
    /* code: far functions and places, image segment and offset */ \
    X(START_GAME_SEG,        0x0000, 0x0000, 0x0000, 0x0000)   /* every way into the title or a level */ \
    X(START_GAME,            0x0358, 0x0358, 0x0417, 0x03DB) \
    X(SAVE_GAME_SEG,         0x0000, 0x0000, 0x0000, 0x0000)   /* writes PRINCE.SAV; far, no arguments */ \
    X(SAVE_GAME,             0x1D45, 0x1D78, 0x1F13, 0x1D46) \
    X(NAME_INPUT_SEG,        0x0C79, 0x0C83, 0x0CC8, 0x0C74)   /* return address of the key reading in the line editor of the high scores */ \
    X(NAME_INPUT,            0x064B, 0x0653, 0x0647, 0x04E1) \
    X(ENDING_FADE,           0x0C7B, 0x31DB, 0x35E6, 0x0C04)   /* in the segment of hook_ending_music: behind the last loop of the ending */ \
    X(PAUSE_LOOP_SEG,        0x0000, 0x0000, 0x0000, 0x0000)   /* the pause loop, 8 bytes: push cs, call (key pressed?), or ax ax, jz */ \
    X(PAUSE_LOOP,            0x14D7, 0x150A, 0x169A, 0x1591) \
    /* variables (offsets in DS), see analysis/GAME_MAP.md */ \
    X(LEVEL,                 0x0F9E, 0x0FB2, 0x10B0, 0x10AA)   /* being played; 0 demo, -1 before the first and after the hour */ \
    X(LEVEL_DATA,            0x4F84, 0x50C2, 0x5174, 0x4F48)   /* 24 rooms of 30 tiles, as many modifiers; +7A0h: rooms left, right, above, below */ \
    X(ROOM,                  0x409E, 0x40DE, 0x4298, 0x406A)   /* on the screen */ \
    X(NEXT_LEVEL,            0x3D18, 0x3D58, 0x3F12, 0x3CE4) \
    X(START_LEVEL,           0x42B8, 0x42F8, 0x44B2, 0x4284)   /* 0 = title */ \
    X(REM_MIN,               0x4F7E, 0x50BA, 0x516E, 0x4F40)   /* minutes left */ \
    X(REM_TICK,              0x4F82, 0x50C0, 0x5172, 0x4F46)   /* frames left in the minute */ \
    X(KID_ALIVE,             0x4365, 0x43A3, 0x4563, 0x4335)   /* -1 = alive, then frames since he died */ \
    X(LEVEL_DOOR,            0x409C, 0x40DC, 0x4294, 0x4068)   /* the door behind level 13 is open */ \
    X(CHEATS,                0x009C, 0x00B4, 0x012C, 0x00F6) \
    X(KEEP_TIME,             0x42B4, 0x42F4, 0x44AE, 0x4280)   /* a saved game was loaded */ \
    X(HP,                    0x4C98, 0x4CD6, 0x4E96, 0x4C6A) \
    X(HP_DELTA,              0x5FF0, 0x612E, 0x61E0, 0x5FB4)   /* added to HP at the end of the frame */ \
    X(KID_FRAME,             0x4358, 0x4396, 0x4556, 0x4328) \
    X(KID_FALL,              0x4360, 0x439E, 0x455E, 0x4330)   /* falling speed */ \
    X(KID_SWORD,             0x4364, 0x43A2, 0x4562, 0x4334)   /* 2 = drawn */ \
    X(GUARD_FRAME,           0x42DC, 0x431C, 0x44D6, 0x42A8) \
    X(GUARD_HP_DELTA,        0x4C4A, 0x4C76, 0x4E36, 0x4C0A) \
    X(CONTROL_X,             0x4612, 0x4650, 0x4810, 0x45E4) \
    X(CONTROL_Y,             0x461C, 0x465A, 0x481A, 0x45EE) \
    X(CONTROL_SHIFT,         0x4CC6, 0x4E04, 0x4EB6, 0x4C8A) \
    X(FIRST_START,           0x02C2, 0x01DE, 0x0266, 0x022C)   /* 1 until the title was shown once */ \
    X(WAIT_TIMER,            0x31EC, 0x336C, 0x34C6, 0x32EA) \
    X(FADING,                0x4CCA, 0x4E08, 0x4EBA, 0x4C8E) \
    X(CUTSCENE,              0x42CA, 0x430A, 0x44C4, 0x4294) \
    X(SHOW_TIME,             0x431C, 0x435C, 0x451A, 0x42EC) \
    X(TEXT_TOTAL,            0x4C56, 0x4C94, 0x4E56, 0x4C28)   /* time of the text on the bottom line */ \
    X(TEXT_LEFT,             0x5F8A, 0x60C8, 0x617A, 0x5F4E) \
    X(SCORE_COUNT,           0x405E, 0x409C, 0x4258, 0x4028) \
    X(SCORE_LIST,            0x589A, 0x59D8, 0x5A8A, 0x585E)   /* 29 bytes per entry */ \
    X(PORT,                  0x3010, 0x3024, 0x3124, 0x316A)   /* near pointer to the current drawing port */ \
    X(DEFAULT_FONT,          0x303E, 0x3052, 0x3152, 0x3198)   /* far pointer */ \
    X(GRAPHICS_MODE,         0x3021, 0x3035, 0x3135, 0x317B)   /* 5 = MCGA, VGA */ \
    X(STATUS_TOP,            0x0F96, 0x0FAA, 0x10A8, 0x10A2)   /* first row of the bottom line */ \
    X(CHTAB_40,              0x4CBA, 0x4DF8, 0x4EAA, 0x4C7E)   /* image list 40 of TITLE.DAT */ \
    X(CHTAB_50,              0x4CD0, 0x4E0E, 0x4EC0, 0x4C94)   /* image list 50 */ \
    /* texts: the original formats (offsets in DS) */ \
    X(T_LEVEL,               0x096E, 0x099C, 0x0A9A, 0x0A04) \
    X(T_MINUTES_LEFT,        0x094C, 0x097A, 0x0A78, 0x09E2) \
    X(T_SECONDS_LEFT,        0x093C, 0x096A, 0x0A68, 0x09D2) \
    X(T_ONE_SECOND_LEFT,     0x092E, 0x095C, 0x0A5A, 0x09C4) \
    X(T_TIME_EXPIRED,        0x095C, 0x098A, 0x0A88, 0x09F2) \
    X(T_PRESS_BUTTON,        0x0978, 0x09A6, 0x0AA4, 0x0A0E) \
    X(T_PAUSED,              0x0A64, 0x0A7A, 0x0B78, 0x0AE2) \
    X(T_SOUND_ON,            0x09F2, 0x0A20, 0x0B1E, 0x0A88) \
    X(T_SOUND_OFF,           0x09FC, 0x0A2A, 0x0B28, 0x0A92) \
    X(T_JOYSTICK_MODE,       0x0A34, 0x0A4A, 0x0B48, 0x0AB2) \
    X(T_JOYSTICK_NOT_FOUND,  0x0A42, 0x0A58, 0x0B56, 0x0AC0) \
    X(T_JOYSTICK_UNAVAILABLE, 0x0A1E, 0x0A34, 0x0B32, 0x0A9C) \
    X(T_KEYBOARD_MODE,       0x0A56, 0x0A6C, 0x0B6A, 0x0AD4) \
    X(T_GAME_SAVED,          0x0A8E, 0x0AA4, 0x0BA2, 0x0B0C) \
    X(T_GAME_NOT_SAVED,      0x0A9A, 0x0AB0, 0x0BAE, 0x0B18) \
    X(T_POTION_STATUS,       0x0AC6, 0x0ADC, 0x0BDA, 0x0B44) \
    X(T_LOADING,             0x0B36, 0x0B4C, 0x0C4A, 0x0BB4) \
    X(T_POTION_DIALOG,       0x0ADE, 0x0AF4, 0x0BF2, 0x0B5C) \
    X(T_SYSTEM_ERROR,        0x0B46, 0x0B5A, 0x0C58, 0x0BC2) \
    X(T_DRIVE_PROTECTED,     0x0B76, 0x0B8A, 0x0C88, 0x0BF2) \
    X(T_DRIVE_NOT_READY,     0x0BD0, 0x0BE4, 0x0CE2, 0x0C4C) \
    X(T_DRIVE_UNREADABLE,    0x0C42, 0x0C56, 0x0D54, 0x0CBE) \
    X(T_INSERT_DISK,         0x0CAC, 0x0CC0, 0x0DBE, 0x0D28) \
    X(T_DISK_NAME,           0x0AAE, 0x0AC4, 0x0BC2, 0x0B2C) \
    X(T_NO_MEMORY,           0x0D3C, 0x0D50, 0x0E4E, 0x0DB8) \
    X(T_NO_DIGITAL_SOUND,    0xFFFF, 0xFFFF, 0xFFFF, 0x0E0E) \
    X(T_NO_MIDI_SOUND,       0xFFFF, 0xFFFF, 0xFFFF, 0x0E5C) \
    X(T_ANY_MESSAGE,         0x0D72, 0x0D86, 0x0E84, 0x0DEE) \
    X(T_ANY_MESSAGE_TAIL,    0x0D74, 0x0D88, 0x0E86, 0x0DF0)   /* the same without its first two characters: what follows the potion dialog */

#define FIELD(name, a, b, c, d) uint16_t name;
typedef struct { ADDRESSES(FIELD) } Addresses;
#undef FIELD
extern const Addresses g_addresses[VERSION_COUNT];
#define AT(name) (g_addresses[g_version].name)
uint16_t address_of(const char *name);           /* by name, for test scripts; 0xFFFF = unknown */
#endif
