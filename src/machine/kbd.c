/* Keyboard controller: ports 60h/64h, one scancode per IRQ 1.
 *
 * A byte stays readable at port 60h until the next one arrives, so a program's INT 9 handler and the BIOS handler it
 * chains to both see it. The next byte follows 1 ms after the first read, and never while IRQ 1 is still in service. */
#include "bios.h"

enum { QUEUE = 256, STATUS_FULL = 1 };
static uint8_t g_queue[QUEUE];
static unsigned g_head, g_tail;                 /* free running */
static uint8_t g_data, g_status, g_command;
static bool g_enabled;
static uint64_t g_ready;                        /* icount from which the next byte may be delivered */

static void schedule(void) {
    if (g_head == g_tail || (g_status & STATUS_FULL) || !g_enabled) return;
    uint64_t now = cpu_now();
    event_at(EV_KBD, now > g_ready ? now : g_ready);
}
static void deliver(uint64_t when) {
    if (g_head == g_tail || (g_status & STATUS_FULL) || !g_enabled) return;
    if (pic_in_service(1)) { event_at(EV_KBD, when + ICOUNT_PER_MS / 10); return; }
    g_data = g_queue[g_tail++ % QUEUE];
    g_status |= STATUS_FULL;
    pic_raise(1);
}
void kbd_scancode(uint8_t code) {
    if (g_head - g_tail == QUEUE) { log_msg("kbd: queue full, scancode %02x lost", code); return; }
    g_queue[g_head++ % QUEUE] = code;
    schedule();
}

static uint8_t kbd_in(uint16_t port) {
    if (port == 0x64) return g_status;
    if (g_status & STATUS_FULL) {
        g_status &= ~STATUS_FULL;
        g_ready = cpu_now() + ICOUNT_PER_MS;
        schedule();
    }
    return g_data;
}
static void kbd_out(uint16_t port, uint8_t v) {
    if (port == 0x64) {
        if (v == 0xAD) g_enabled = false;
        else if (v == 0xAE) { g_enabled = true; schedule(); }
        else if (v == 0xD1 || v == 0x60) g_command = v;         /* next data byte belongs to the controller */
        else log_msg("kbd: controller command %02x ignored", v);
    } else if (g_command) g_command = 0;
    else { log_msg("kbd: keyboard command %02x", v); kbd_scancode(0xFA); }      /* acknowledged, no effect */
}

void kbd_init(void) {
    g_head = g_tail = 0;
    g_data = g_command = 0;
    g_status = 0x14;                            /* self-test passed, not locked */
    g_enabled = true;
    g_ready = 0;
    io_register(0x60, 0x60, kbd_in, kbd_out);
    io_register(0x64, 0x64, kbd_in, kbd_out);
    event_bind(EV_KBD, deliver);
}
