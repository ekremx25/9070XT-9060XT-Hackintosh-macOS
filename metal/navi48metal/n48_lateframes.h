// n48_lateframes.h: which applications get the fixes against late frames, as plain C (host test: test-lateframes.c).
//
// An application that queues frames ahead of the GPU loses a frame whenever one of its calls waits for all queued work. Each fix takes one such wait
// out of the middle of a frame. To add an application: its process name as getprogname() gives it, and the fixes that were measured with it.
// To try one without building: its name, one on a line, in N48LF_TRY, a file that root owns, before it starts. It gets N48LF_TRIED:
// all but N48LF_EVEN, which needs to know the last pass of its frames.
#ifndef N48_LATEFRAMES_H
#define N48_LATEFRAMES_H
#include <stdint.h>
#include <string.h>
enum {
    N48LF_KEEPMEM = 1u,   // memory it gives up is used again, and freed when the GPU is idle (n48_pool.h (e))
    N48LF_KEEPCTR = 2u,   // for one that samples counters: query pools go back early, and some are made ahead (n48_ctrkeep.h)
    N48LF_LIMIT   = 4u,   // a client of Apple's OpenGL layer has no limit in -commit: at most N48BK_XCAP_NS of work is queued. Others keep their N48BK_CAP_NS
    N48LF_ROOM    = 8u,   // command buffers that may have outgrown their memory are reset when the GPU is idle (n48_cbroom.h)
    N48LF_EVEN    = 16u,  // one wait a frame, at its end (n48_even.h). Needs N48LF_LIMIT, and `last`
};
#define N48LF_TRY   "/private/tmp/n48m-lateframes"
#define N48LF_TRIED (N48LF_KEEPMEM | N48LF_KEEPCTR | N48LF_LIMIT | N48LF_ROOM)
typedef struct { const char *name; uint32_t fixes; const char *last; } n48lf_app;   // last: the label of the render encoder that ends a frame
static const n48lf_app n48lf_apps[] = {
    { "X-Plane", N48LF_KEEPMEM | N48LF_KEEPCTR | N48LF_LIMIT | N48LF_ROOM | N48LF_EVEN, "window direct present" },
};
static inline const n48lf_app *n48lf_find(const char *name) {   // NULL: not on the list
    for (uint32_t i = 0; name && i < sizeof n48lf_apps / sizeof n48lf_apps[0]; i++) if (!strcmp(n48lf_apps[i].name, name)) return &n48lf_apps[i];
    return NULL;
}
// What this process gets: the list decides, then whether it is named in N48LF_TRY. NULL: nothing
static inline const n48lf_app *n48lf_for(const char *name, int named) {
    static const n48lf_app tried = { "", N48LF_TRIED, NULL };
    const n48lf_app *a = n48lf_find(name); if (!a && named) a = &tried;
    return name && strcmp(name, "WindowServer") ? a : NULL;   // it paces itself
}
#endif
