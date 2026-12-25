/* Game port 201h, one joystick (A) with two axes and two buttons.
 *
 * A write starts one one-shot per axis; its bit reads 1 until the time that belongs to the stick position is over.
 * Programs measure that with a polling loop. On real hardware every IN takes about 1 us of bus time, which this machine
 * does not charge (an IN is one instruction, 1/14 us), so the one-shots are shortened to keep the loop counts of such
 * programs in the usual range: PRINCE.EXE gives up after 2000 rounds of a 3-instruction loop. */
#include "machine.h"

JoyState g_joy;
static uint64_t g_end[2];                       /* icount at which the X and Y one-shots end */

enum { SHOT_MIN = 60, SHOT_HALF = 1950 };       /* instructions: x = -1 -> 60, 0 -> 2010, 1 -> 3960 */

static uint64_t shot(float pos) {
    if (!(pos > -1.0f)) pos = -1.0f;
    if (pos > 1.0f) pos = 1.0f;
    return (uint64_t)(SHOT_MIN + SHOT_HALF * (pos + 1.0f));
}
static uint8_t joy_in(uint16_t port) {
    (void)port;
    if (!g_joy.present) return 0xFF;
    uint64_t now = cpu_now();
    return (uint8_t)(0xCC | (now < g_end[0]) | (now < g_end[1]) << 1 | !g_joy.b1 << 4 | !g_joy.b2 << 5);
}
static void joy_out(uint16_t port, uint8_t v) {
    (void)port; (void)v;
    g_end[0] = cpu_now() + shot(g_joy.x);
    g_end[1] = cpu_now() + shot(g_joy.y);
}
void joy_init(void) {
    g_end[0] = g_end[1] = 0;
    io_register(0x201, 0x201, joy_in, joy_out);
}
