/* Shared by the PC firmware and DOS parts of the machine layer (rom.c, bios.c, dos.c, pic.c, kbd.c). */
#ifndef MACHINE_BIOS_H
#define MACHINE_BIOS_H
#include "machine.h"

#define BDA 0x0040                              /* BIOS data area segment */

/* Traps 0..7Fh serve the interrupt with the same number. */
enum { TRAP_UNHANDLED = 0xFE };

bool pic_in_service(int irq);

typedef struct { int year, month, day, weekday, hour, minute, second, hundredth; } PcClock;
void bios_clock(PcClock *c);                    /* wall clock: start time + virtual time (fixed start when automated) */
bool bios_fixed_clock(void);

bool bios_key(uint16_t *key, bool remove);      /* next key of the BIOS buffer: scancode << 8 | character */
void bios_flush_keys(void);
void bios_tty(uint8_t ch);                      /* text modes only */
bool rom_owns_vector(uint8_t n);                /* false once a program has hooked it */

/* setup_files.c: by DOS names in capitals, NULL = an ordinary file */
const void *setup_config(const char *name, size_t *size);       /* our own bytes instead of a file */
const char *setup_driver(const char *name);     /* the file of the player's copy that belongs to this name */
#endif
