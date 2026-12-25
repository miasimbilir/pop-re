/* Extra VGA interface for the host layer and hooks (the machine contract is in runtime/machine.h). */
#ifndef MACHINE_VGA_H
#define MACHINE_VGA_H
#include "machine.h"

void vga_render(VgaFrame *f);                   /* draw the current picture; unlike vga_snapshot, no change tracking */
const uint8_t *vga_dac(void);                   /* 256 x 3 bytes, 6-bit R, G, B */
uint64_t vga_next_vblank(uint64_t after);       /* icount of the first start of vertical blanking after 'after' */
int vga_text_line(int row, char *out, int n);   /* text mode: one row without trailing blanks, returns its length */
#endif
