/* I/O port dispatch. */
#include "machine.h"

enum { MAX_HANDLERS = 64 };
static IoIn  g_in[MAX_HANDLERS + 1];            /* slot 0: unhandled */
static IoOut g_out[MAX_HANDLERS + 1];
static int g_count;
static uint8_t g_in_slot[0x10000], g_out_slot[0x10000];
static uint8_t g_logged[0x10000];               /* bit 0: reads, bit 1: writes */

void io_register(uint16_t first, uint16_t last, IoIn in, IoOut out) {
    int slot = 0;
    for (int i = 1; i <= g_count && !slot; i++) if (g_in[i] == in && g_out[i] == out) slot = i;     /* also after a restart */
    if (!slot) {
        if (g_count == MAX_HANDLERS) fatal("too many I/O handlers");
        slot = ++g_count;
        g_in[slot] = in; g_out[slot] = out;
    }
    for (uint32_t p = first; p <= last; p++) {
        if (in) g_in_slot[p] = (uint8_t)slot;
        if (out) g_out_slot[p] = (uint8_t)slot;
    }
}

static void unhandled(uint16_t port, int dir, uint8_t v) {
    if (g_logged[port] & dir) return;
    g_logged[port] |= (uint8_t)dir;
    if (dir == 1) log_msg("io: unhandled read of port %03x at %04x:%04x", port, R.cs, R.ip);
    else log_msg("io: unhandled write of %02x to port %03x at %04x:%04x", v, port, R.cs, R.ip);
}

uint8_t io_in8(uint16_t port) {
    IoIn f = g_in[g_in_slot[port]];
    if (f) return f(port);
    unhandled(port, 1, 0);
    return 0xFF;
}
void io_out8(uint16_t port, uint8_t v) {
    IoOut f = g_out[g_out_slot[port]];
    if (f) f(port, v);
    else unhandled(port, 2, v);
}
/* Every device is 8 bits wide: the bus splits word accesses, low byte first. */
uint16_t io_in16(uint16_t port) {
    uint8_t lo = io_in8(port);
    return (uint16_t)(lo | io_in8((uint16_t)(port + 1)) << 8);
}
void io_out16(uint16_t port, uint16_t v) {
    io_out8(port, (uint8_t)v);
    io_out8((uint16_t)(port + 1), (uint8_t)(v >> 8));
}
