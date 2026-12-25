/* What SETUP.EXE leaves in the game folder, so that nobody has to run it. Releases 1.0 and 1.1 find the hardware themselves.
 *   1.3 reads CONFIG.DAT, 1.4 reads SETUP.DAT: sixteen words with the choices of the player. We always give our own ones, for the
 *       hardware of this machine; the program reads the file once, at its start.
 *   1.4 also loads the sound drivers DIGI.DRV and MIDI.DRV and the instruments PRESETS.DEF. SETUP copies them from the folder
 *       SNDDRVRS; here the names lead to these files themselves.
 * Unknown programs get the same when they ask: they are changed copies of a release. */
#include "bios.h"
#include "sound_int.h"
#include "versions.h"

/* Words 2, 5, 6 and 13..15 are not read by the two games. -1 = let the driver find it. */
enum { GRAPHICS, INPUT, DIGITAL = 3, MUSIC, DIGITAL_PORT = 7, DIGITAL_IRQ, DIGITAL_DMA, MUSIC_PORT, MUSIC_IRQ, MUSIC_DMA, WORDS = 16 };

static const uint16_t k_config_13[WORDS] = {
    [GRAPHICS] = 5,                             /* 0 best one found, 1 CGA, 2 Hercules, 3 Tandy, 4 EGA (3 and 4 are exchanged at once), 5 VGA */
    [INPUT] = 2,                                /* 2 = look for a joystick, as the other releases always do */
    [DIGITAL] = 3, [MUSIC] = 3,                 /* 0 speaker, 1 AdLib, 3 Sound Blaster; as the words of the command line, see analysis/sound.md */
    [DIGITAL_PORT] = SB_BASE, [DIGITAL_IRQ] = SB_IRQ, [DIGITAL_DMA] = SB_DMA,
    [MUSIC_PORT] = 0xFFFF, [MUSIC_IRQ] = 0xFFFF, [MUSIC_DMA] = 0xFFFF,          /* only for MIDI interfaces */
};
static const uint16_t k_config_14[WORDS] = {    /* graphics and input are always VGA and "look for a joystick" */
    [DIGITAL] = 1,                              /* 0 = no digital sound; any other value loads DIGI.DRV */
    [MUSIC] = 33,                               /* the kind of music data for MIDI.DRV: 33 = FM */
    [DIGITAL_PORT] = SB_BASE, [DIGITAL_IRQ] = SB_IRQ, [DIGITAL_DMA] = SB_DMA,
    [MUSIC_PORT] = 0xFFFF, [MUSIC_IRQ] = 0xFFFF, [MUSIC_DMA] = 0xFFFF,          /* not read by the driver: FM is at 388h */
};

const void *setup_config(const char *name, size_t *size) {
    *size = sizeof k_config_13;
    if ((g_version == V13 || !g_version_known) && !strcmp(name, "CONFIG.DAT")) return k_config_13;
    if ((g_version == V14 || !g_version_known) && !strcmp(name, "SETUP.DAT")) return k_config_14;
    return NULL;
}
const char *setup_driver(const char *name) {
    static const char *const from[][2] = { { "DIGI.DRV", "DSB_PRO.DRV" }, { "MIDI.DRV", "MSB_PRO.DRV" }, { "PRESETS.DEF", "PRESET33.DEF" } };
    if (g_version == V14 || !g_version_known) for (int i = 0; i < 3; i++) if (!strcmp(name, from[i][0])) return from[i][1];
    return NULL;
}
