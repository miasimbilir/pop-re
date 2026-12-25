/* Log file ({data}/pop-re-log.txt or POP_LOG) and fatal errors. Lines also go to stderr when there is one. */
#include "host.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define LOG_LIMIT (4 << 20)                     /* a message repeated forever must not fill the disk */
static FILE *g_log;
static long g_written;

void log_open(const char *path) {
    g_log = fopen(path, "w");
    if (!g_log) fprintf(stderr, "cannot write the log file %s\n", path);
}
static void log_line(const char *text) {
    char line[1200];
    int n = snprintf(line, sizeof line, "%10.3f %s\n", (double)cpu_now() / (double)ICOUNT_HZ, text);
    if (n >= (int)sizeof line) line[sizeof line - 2] = '\n';
    fputs(line, stderr);
    if (!g_log || g_written > LOG_LIMIT) return;
    fputs(line, g_log);
    g_written += n;
    if (g_written > LOG_LIMIT) fputs("log limit reached\n", g_log);
    fflush(g_log);
}
void log_msg(const char *fmt, ...) {
    char text[1100];
    va_list a; va_start(a, fmt); vsnprintf(text, sizeof text, fmt, a); va_end(a);
    log_line(text);
}

void cpu_dump(void) {
    log_msg("AX %04x BX %04x CX %04x DX %04x SI %04x DI %04x BP %04x SP %04x", R.a.x, R.b.x, R.c.x, R.d.x, R.si, R.di, R.bp, R.sp);
    log_msg("CS:IP %04x:%04x (image %04x) SS %04x DS %04x ES %04x flags %04x, engine %s", R.cs, R.ip, (uint16_t)(R.cs - IMAGE_SEG),
            R.ss, R.ds, R.es, flags_get(), g_engine == ENGINE_GEN ? "translated" : "interpreter");
    char line[200]; int n = 0;
    for (int i = 0; i < 16; i++) n += snprintf(line + n, sizeof line - n, " %02x", rd8(R.cs, (uint16_t)(R.ip + i)));
    log_msg("code:%s", line);
    n = 0;
    for (int i = 0; i < 16; i++) n += snprintf(line + n, sizeof line - n, " %04x", rd16(R.ss, (uint16_t)(R.sp + 2 * i)));
    log_msg("stack:%s", line);
}

void fatal(const char *fmt, ...) {
    static bool inside;
    char text[1100];
    va_list a; va_start(a, fmt); vsnprintf(text, sizeof text, fmt, a); va_end(a);
    log_msg("FATAL: %s", text);
    if (inside) _Exit(2);                       /* an error while reporting an error */
    inside = true;
    cpu_dump();
    message_box(SDL_MESSAGEBOX_ERROR, tr_fill("box_fatal", text, g_data_dir));
    automation_close();
    exit(2);
}
