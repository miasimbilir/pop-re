/* Test doubles for everything the CPU core needs from the machine and host layers. */
#ifndef TESTS_SUPPORT_H
#define TESTS_SUPPORT_H
#include "../src/runtime/machine.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

/* fatal(): longjmp to g_fatal_jmp when armed, otherwise print and exit(3) */
extern jmp_buf g_fatal_jmp;
extern bool g_fatal_armed;
extern char g_fatal_text[512];
extern char g_log_last[512];
extern unsigned g_log_count;
extern bool g_log_echo;

extern int g_pic_vector;                /* vector pic_pending() reports; acknowledged = -1 again */
extern uint32_t g_io_state;             /* input ports return a deterministic sequence made from it */
extern uint32_t g_io_hash;              /* hash of every port access (direction, port, value, time) */
extern uint32_t g_io_last[2];           /* last two byte accesses, newest first: direction (1 in, 2 out) << 24 | port << 8 | value */
extern int (*g_hle)(uint8_t trap);

int stub_hook(void);
uint32_t rnd(void);                     /* deterministic generator */
extern uint32_t g_seed;
uint16_t rnd16(void);                   /* half of the time a boundary value */
#endif
