#include "cpu.h"
#include "versions.h"
const VersionInfo g_versions[VERSION_COUNT] = {
    [V10] = { "v10", "1.0", "09451d0b19755dd03c4f7b3e58d3da63b7ee3bab6ad403732ee19b6c4caf3111" },
    [V11] = { "v11", "1.1", "39cab67459cdc82b076eb82877737de74487ad787a5cfb81a2f5328440ee4e5d" },
    [V13] = { "v13", "1.3", "1315bbf282c85a5d014ff4ef24b3a015f639a503044b43abe17fe0a33e55341d" },
    [V14] = { "v14", "1.4", "30f96da959e8a56739467fe6be4f57b0d0b9f219e08be2a9be2adc2160f38dbe" },
};
int  g_version = V10;
bool g_version_known;
int version_find(const char *sha256) {
    for (int i = 0; i < VERSION_COUNT; i++) if (!strcmp(g_versions[i].sha256, sha256)) return i;
    return -1;
}
void version_guess(void) {                      /* nothing fits (packed, or another program): 1.0, whose hooks wait until they do */
    const GenProgram *found = NULL;
    for (int i = 0; gen_programs[i]; i++) if (program_fits(gen_programs[i])) found = gen_programs[i];
    log_msg("unknown program: %s%s", found ? "made from release " : "resembles no release", found ? g_versions[version_find(found->sha256)].name : "");
    for (int i = 0; !found && gen_programs[i]; i++) if (!strcmp(gen_programs[i]->id, g_versions[V10].id)) found = gen_programs[i];
    if (!found) return;
    g_program = found;
    g_version = version_find(found->sha256);
}
