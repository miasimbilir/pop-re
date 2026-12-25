#include "addresses.h"
#define IN_V10(name, a, b, c, d) .name = a,
#define IN_V11(name, a, b, c, d) .name = b,
#define IN_V13(name, a, b, c, d) .name = c,
#define IN_V14(name, a, b, c, d) .name = d,
const Addresses g_addresses[VERSION_COUNT] = { { ADDRESSES(IN_V10) }, { ADDRESSES(IN_V11) }, { ADDRESSES(IN_V13) }, { ADDRESSES(IN_V14) } };

#define NAME(name, a, b, c, d) #name,
uint16_t address_of(const char *name) {
    static const char *const names[] = { ADDRESSES(NAME) };
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(names[i], name)) return ((const uint16_t *)&g_addresses[g_version])[i];
    return 0xFFFF;
}
