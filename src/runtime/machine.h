/* Interfaces between the machine layer (src/machine), the host layer (src/host) and the core. */
#ifndef RT_MACHINE_H
#define RT_MACHINE_H
#include "cpu.h"

/* ---- Events: one slot per source, times are icounts (cpu_now()) --------------------------------- */
enum { EV_HOST, EV_VBLANK, EV_PIT0, EV_KBD, EV_SB, EV_SCRIPT, EV_COUNT };
typedef void (*EventFn)(uint64_t when);         /* 'when' is the scheduled time; reschedule relative to it */
void event_bind(int id, EventFn fn);
void event_at(int id, uint64_t when);
void event_cancel(int id);

/* ---- Interrupt controller (pic.c) --------------------------------------------------------------- */
void pic_init(void);
void pic_raise(int irq);                        /* edge: latch IRR */
int  pic_pending(void);                         /* vector to deliver now, or -1 (does not acknowledge) */
void pic_acknowledge(int vector);               /* IRR -> ISR */

/* ---- I/O ports ---------------------------------------------------------------------------------- */
typedef uint8_t (*IoIn)(uint16_t port);
typedef void    (*IoOut)(uint16_t port, uint8_t v);
void     io_register(uint16_t first, uint16_t last, IoIn in, IoOut out);   /* NULL = unhandled direction */
uint8_t  io_in8(uint16_t port);                 /* unhandled: 0xFF, logged once */
void     io_out8(uint16_t port, uint8_t v);
uint16_t io_in16(uint16_t port);
void     io_out16(uint16_t port, uint16_t v);

/* ---- ROM stubs (rom.c) --------------------------------------------------------------------------
 * Every vector initially points into ROM_SEG. Stubs are real x86 bytes run by the interpreter; the
 * three-byte opcode 0F FF nn is a trap into C: hle_trap(nn). After HLE_WAIT the trap is executed again
 * once the next event has run (used by blocking calls such as "wait for a key"; the stub enables IF). */
enum { HLE_DONE, HLE_WAIT };
typedef int (*HleFn)(void);
void hle_register(uint8_t trap, HleFn fn);
int  hle_trap(uint8_t trap);
void rom_init(void);                            /* writes stubs and the vector table */
/* Inside a trap reached through INT: change the FLAGS image the IRET will restore. */
void ret_cf(bool v);
void ret_zf(bool v);

/* ---- Devices: each has an init that registers ports, traps and events --------------------------- */
void dos_init(const char *game_dir, const char *save_dir);
void dos_load_program(const char *exe, const char *cmdline);    /* PSP, environment, image, start registers */
void bios_init(void);
void pit_init(void);
uint32_t pit_reload(int channel);               /* current reload value, 1..65536 */
void kbd_init(void);
void kbd_scancode(uint8_t code);                /* host: queue one set-1 byte (0xE0 prefix sent separately) */
void joy_init(void);
typedef struct { bool present; float x, y; bool b1, b2; } JoyState;
extern JoyState g_joy;                          /* host writes, port 201h / INT 15h read */

void vga_init(void);
int  vga_mode(void);
void vga_set_mode(int mode);
/* 320x200 (or text converted to 640x400) frame as 0xAARRGGBB; returns true if it changed since last call */
typedef struct { int w, h; uint32_t px[720 * 480]; } VgaFrame;
bool vga_snapshot(VgaFrame *f);

/* ---- Audio (src/machine/audio.c): everything is rendered on the virtual clock -------------------- */
#define AUDIO_RATE 48000
void audio_init(void);                          /* OPL2, Sound Blaster, PC speaker, mixer */
void audio_sync(void);                          /* render up to cpu_now(); call before any audible state change */
int  audio_take(float *stereo, int max_frames); /* host: fetch rendered frames */
void speaker_gate(bool timer_gate, bool data);  /* port 61h bits 0/1 */
void speaker_pit2(uint32_t reload, int mode);   /* channel 2 programmed */

/* ---- Host layer (src/host) ---------------------------------------------------------------------- */
void host_init(void);
void host_shutdown(void);
void host_start(void);                          /* bind EV_HOST / EV_VBLANK / EV_SCRIPT */
bool host_drivers_dir(char *path, size_t size); /* the folder SNDDRVRS of release 1.4 beside the game, whatever its case */
const char *setting_get(const char *key, const char *def);      /* {data}/saves/settings.ini, env POP_SET_<key> wins */
int  setting_int(const char *key, int def);
void setting_set(const char *key, const char *value);
extern bool g_automated;                        /* POP_AUTO=1: no window, no sound device, no real-time waiting */
#endif
