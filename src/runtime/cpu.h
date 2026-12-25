/* CPU state and memory of the emulated real-mode PC. Shared by translated code (gen/), the reference
 * interpreter (interp.c) and the machine layer. Everything runs on one thread. */
#ifndef RT_CPU_H
#define RT_CPU_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef union { uint16_t x; struct { uint8_t l, h; } b; } Reg16;   /* little-endian host */

typedef struct Cpu {
    Reg16 a, c, d, b;
    uint16_t sp, bp, si, di;
    uint16_t es, cs, ss, ds;
    uint16_t ip;                        /* valid whenever control is outside a translated chunk */
    uint8_t cf, pf, af, zf, sf, tf, iF, df, of;      /* each 0 or 1, always up to date at block leaders */
} Cpu;

extern Cpu R;
extern uint8_t M[0x100000 + 16];

/* Fixed load layout: DOS below, PSP, then the program image (relocations applied for IMAGE_SEG). */
#define PSP_SEG    0x0800
#define IMAGE_SEG  0x0810
#define ROM_SEG    0xF000               /* BIOS/DOS entry stubs, see machine.h */

static inline uint32_t LIN(uint16_t seg, uint16_t off) { return (((uint32_t)seg << 4) + off) & 0xFFFFF; }   /* A20 off */
static inline uint8_t  rd8(uint16_t s, uint16_t o)  { return M[LIN(s, o)]; }
static inline void     wr8(uint16_t s, uint16_t o, uint8_t v) { M[LIN(s, o)] = v; }
static inline uint16_t rd16(uint16_t s, uint16_t o) { return (uint16_t)(rd8(s, o) | rd8(s, (uint16_t)(o + 1)) << 8); }
static inline void     wr16(uint16_t s, uint16_t o, uint16_t v) { wr8(s, o, (uint8_t)v); wr8(s, (uint16_t)(o + 1), (uint8_t)(v >> 8)); }
static inline void     push16(uint16_t v) { R.sp -= 2; wr16(R.ss, R.sp, v); }
static inline uint16_t pop16(void) { uint16_t v = rd16(R.ss, R.sp); R.sp += 2; return v; }

/* FLAGS image: bit 1 always 1, bits 12-15 read as 0 (the game must see a 286+ in real mode: bits 12-14 are 0 there). */
uint16_t flags_get(void);
void     flags_set(uint16_t v);         /* calls cpu_irq_hint() when IF goes 0 -> 1 */

/* ---- Virtual time -------------------------------------------------------------------------------
 * The clock is the number of executed instructions. ICOUNT_PER_PIT instructions = 1 PIT input tick
 * (1193182 Hz), so the machine is a constant ~14 MIPS (fast 486). Host speed never matters.
 *
 * Every block leader does:   if (g_countdown <= 0) { R.cs:R.ip = leader; cpu_poll(); return; }
 *                            g_countdown -= number_of_instructions_in_block;
 * The interpreter does exactly the same at the same addresses, so both engines take interrupts at the
 * same instruction and stay bit-identical. A REP string instruction counts as 1. */
#define ICOUNT_PER_PIT 12
#define PIT_HZ         1193182
#define ICOUNT_HZ      ((uint64_t)ICOUNT_PER_PIT * PIT_HZ)
#define ICOUNT_PER_MS  (ICOUNT_HZ / 1000)
extern int32_t  g_countdown;
extern uint64_t g_deadline;             /* icount at which g_countdown reaches 0 */
static inline uint64_t cpu_now(void) { return (uint64_t)((int64_t)g_deadline - g_countdown); }

void cpu_poll(void);                    /* run due events, deliver an interrupt; R.cs:R.ip says where to go on */
void cpu_irq_hint(void);                /* something may have become deliverable: poll at the next leader */
void cpu_idle(void);                    /* nothing to do until the next event: jump the clock there */
void cpu_run(void);                     /* main loop until g_quit */
extern bool g_quit;

/* software interrupt: pushes FLAGS, CS, ret_ip; clears IF/TF; sets R.cs:R.ip from the vector table */
void cpu_int(uint8_t n, uint16_t ret_ip);
void cpu_divide_error(uint16_t ip);     /* INT 0 with the address of the faulting instruction */

/* ---- Engines ------------------------------------------------------------------------------------ */
enum { ENGINE_GEN, ENGINE_INTERP };
extern int g_engine;

/* One entry per block leader, produced by tools/recompile.py (gen/<version>/tables.c). */
typedef struct { uint16_t cs, ip; uint16_t ninsn; uint16_t chunk; } GenLeader;      /* cs already includes IMAGE_SEG */
typedef void (*GenChunk)(void);         /* enter at R.cs:R.ip (a leader); returns with the next R.cs:R.ip */

const GenLeader *gen_find(uint16_t cs, uint16_t ip);      /* NULL if (cs,ip) is not a translated leader */

/* interp.c: run from R.cs:R.ip. Returns after a cpu_poll(), or (g_engine == ENGINE_GEN) as soon as
 * control is at a translated leader. */
void interp_run(void);

/* ---- Hooks (src/hooks) --------------------------------------------------------------------------
 * Handwritten C called right before the instruction at an address (which becomes a leader). */
enum { HOOK_CONTINUE, HOOK_JUMP };      /* HOOK_JUMP: the hook changed R.cs:R.ip, go there */
typedef int (*HookFn)(void);
typedef struct { uint16_t cs, ip; HookFn fn; const char *name; uint8_t code[4]; } HookEntry;    /* code: the bytes at cs:ip */

/* The translation of one executable: gen/<id>/. gen/programs.c lists them all. */
typedef struct {
    const char *id, *sha256;            /* "v10"; of the executable that the player has */
    const GenLeader *leaders; unsigned leader_count;
    const GenChunk  *chunks;
    const HookEntry *hooks;   unsigned hook_count;              /* from tools/hooks.py */
} GenProgram;
extern const GenProgram *const gen_programs[];                  /* ends with NULL */
extern const GenProgram *g_program;     /* the one in use; without translated code an empty one. Set it before cpu_run(). */
#define gen_leaders      (g_program->leaders)
#define gen_leader_count (g_program->leader_count)
#define gen_chunks       (g_program->chunks)
#define gen_hooks        (g_program->hooks)
#define gen_hook_count   (g_program->hook_count)
HookFn hook_find(uint16_t cs, uint16_t ip);                      /* NULL = no hook at this address */
bool   program_fits(const GenProgram *p);        /* the expected code is in memory at every hook of p */
bool   hooks_fit(void);                 /* ... of g_program: changed copies of a release run on the interpreter (version_guess) */

/* ---- Diagnostics -------------------------------------------------------------------------------- */
void log_msg(const char *fmt, ...);
void fatal(const char *fmt, ...);       /* logs, dumps registers, exits (shows a box unless automated) */
void cpu_dump(void);
#endif
