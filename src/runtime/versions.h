/* The releases of the game that the program knows, by the SHA-256 of PRINCE.EXE. */
#ifndef RT_VERSIONS_H
#define RT_VERSIONS_H
typedef enum { V10, V11, V13, V14, VERSION_COUNT } Version;
typedef struct {
    const char *id;                     /* of its translated code: gen/<id> */
    const char *name;                   /* "1.0" */
    const char *sha256;
} VersionInfo;
extern const VersionInfo g_versions[VERSION_COUNT];
extern int  g_version;                  /* the one that runs, or the one that an unknown program resembles */
extern bool g_version_known;
int  version_find(const char *sha256);  /* -1 = unknown */
void version_guess(void);               /* for an unknown program in memory: the release that it was made from, for menus and texts */
#endif
