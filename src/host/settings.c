/* Settings: "key=value" lines in {data}/saves/settings.ini, read at first use; every change rewrites the file.
 * The environment variable POP_SET_<key> overrides a value for one run without writing it. */
#include "host.h"
#include <stdio.h>
#include <stdlib.h>

#define MAX_SETTINGS 64
static struct { char key[48], value[208]; } g_items[MAX_SETTINGS];
static int g_count;
static bool g_loaded;

static FILE *settings_file(const char *mode) {
    char path[1100];
    SDL_snprintf(path, sizeof path, "%s/saves/settings.ini", g_data_dir);
    FILE *f = fopen(path, mode);
    if (!f && mode[0] == 'w') log_msg("settings: cannot write %s", path);
    return f;
}
static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && strchr(" \t\r\n", s[n - 1])) s[--n] = 0;
    return s;
}
static void load(void) {
    if (g_loaded) return;
    g_loaded = true;
    FILE *f = settings_file("rb");
    if (!f) return;
    char line[300];
    while (fgets(line, sizeof line, f) && g_count < MAX_SETTINGS) {
        char *eq = strchr(line, '=');
        if (!eq || strchr("#;[", line[0])) continue;
        *eq = 0;
        SDL_strlcpy(g_items[g_count].key, trim(line), sizeof g_items[0].key);
        SDL_strlcpy(g_items[g_count].value, trim(eq + 1), sizeof g_items[0].value);
        g_count++;
    }
    fclose(f);
}

const char *setting_get(const char *key, const char *def) {
    char env[80];
    SDL_snprintf(env, sizeof env, "POP_SET_%s", key);
    const char *e = SDL_getenv(env);
    if (e) return e;
    load();
    for (int i = 0; i < g_count; i++) if (!SDL_strcasecmp(g_items[i].key, key)) return g_items[i].value;
    return def;
}
int setting_int(const char *key, int def) {
    const char *v = setting_get(key, NULL);
    return v && *v ? atoi(v) : def;
}
void setting_set(const char *key, const char *value) {
    load();
    int i = 0;
    while (i < g_count && SDL_strcasecmp(g_items[i].key, key)) i++;
    if (i == MAX_SETTINGS) { log_msg("settings: too many keys, '%s' is not saved", key); return; }
    if (i == g_count) SDL_strlcpy(g_items[g_count++].key, key, sizeof g_items[0].key);
    SDL_strlcpy(g_items[i].value, value, sizeof g_items[0].value);
    FILE *f = settings_file("wb");
    if (!f) return;
    fputs("# " APP_TITLE " settings\r\n", f);
    for (i = 0; i < g_count; i++) fprintf(f, "%s=%s\r\n", g_items[i].key, g_items[i].value);
    fclose(f);
}
