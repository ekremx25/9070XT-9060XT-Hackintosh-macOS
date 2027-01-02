// n48_lol.h: what the driver does for League of Legends only (host test: test-lol.c). Each part has a file that leaves it out, read once when the game starts:
//   /private/tmp/n48m-nololorder, /private/tmp/n48m-nololmem, /private/tmp/n48m-nololpipes
//   ORDER  Vertex positions are added up in the order the game wrote (n48_spvcanon.h, mode 2, as for Shadow of the Tomb Raider). The game draws a character
//          with one vertex function (camera matrix read as 16 floats) and its hover outline with another (4 rows of float4). The one canonical order comes
//          from a hash that tells the two readings apart: the depths differ in the last bits and the outline comes out full of holes that flicker.
//   MEM    A shader a pipeline already used comes back from memory instead of being hashed and read from the disk cache again (n48_lolmem.h).
//          A pipeline that joins two shaders an earlier one joined takes over their modules and reflection (n48_lolpair.inc).
//   PIPES  A pipeline no cache holds is linked from separately compiled stages; the full compile runs behind it and takes over (n48_lolpipes.inc).
// No other process looks at these files, and nothing changes in any other process.
// The game also keeps its descriptor sets from frame to frame (n48_setcache.h, n48s_moving_slots_lol); /private/tmp/n48m-nosetcache leaves that out.
#ifndef N48_LOL_H
#define N48_LOL_H
#include <string.h>
#include <unistd.h>
enum { N48LOL_ORDER = 1, N48LOL_MEM = 2, N48LOL_PIPES = 4 };
static inline int n48lol_app(const char *name) { return name && !strcmp(name, "LeagueofLegends"); }
static inline int n48lol_read(const char *name, int (*has)(const char *path)) {
    if (!n48lol_app(name)) return 0;
    return (has("/private/tmp/n48m-nololorder") ? 0 : N48LOL_ORDER) |
           (has("/private/tmp/n48m-nololmem") ? 0 : N48LOL_MEM) |
           (has("/private/tmp/n48m-nololpipes") ? 0 : N48LOL_PIPES);
}
static inline int n48lol_has(const char *path) { return access(path, F_OK) == 0; }
#endif
