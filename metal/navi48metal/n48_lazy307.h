// n48_lazy307.h: Metal 307, which big surfaces WindowServer keeps copying back to system memory, and a tester's list of names whose copy may wait (host-tested:
// test-lazy307.c).
// Switching desktops draws a whole big picture anew in every frame, and each one was copied from VRAM to the surface's pages (59 a second instead of 4.5 in a quiet
// desktop; half-float, up to 112.5 MiB each, RX 9070 XT, HDR, 23 Dec 2026): frames waited up to 255 ms. When only WindowServer reads such a surface, on the GPU, nobody
// needs that copy (Metal 302 did the same for "CoreDisplay Assembly" and "CA Forward DM"). A surface that another program reads from its pages, a screen recording for
// one, needs it, so nothing is guessed here: the log names the surfaces, and a name counts only when it is in the root-made file.
#pragma once
#include <stdint.h>
#include <string.h>
#define N48LZ307_NAMES 8
#define N48LZ307_LEN   64
#define N48LZ307_N     16
typedef struct { int n; char name[N48LZ307_NAMES][N48LZ307_LEN]; } n48lz307_list;
static inline void n48lz307_parse(n48lz307_list *l, const char *b, size_t len) {   // one name per line; empty and overlong lines are skipped
    memset(l, 0, sizeof *l);
    size_t i = 0;
    while (i < len && l->n < N48LZ307_NAMES) {
        size_t j = i; while (j < len && b[j] != '\n' && b[j] != '\r' && b[j] != 0) j++;
        if (j > i && j - i < N48LZ307_LEN) { memcpy(l->name[l->n], b + i, j - i); l->n++; }
        i = j + 1;
    }
}
static inline int n48lz307_has(const n48lz307_list *l, const char *name) {
    if (!name || !name[0]) return 0;
    for (int i = 0; i < l->n; i++) if (!strcmp(l->name[i], name)) return 1;
    return 0;
}
typedef struct { char name[N48LZ307_LEN]; uint32_t w, h, n; uint64_t bytes; } n48lz307_ent;
static inline void n48lz307_note(n48lz307_ent *t, const char *name, uint32_t w, uint32_t h, uint64_t bytes) {   // by name and size; a full table drops the smallest sum
    n48lz307_ent *lo = &t[0];
    for (int i = 0; i < N48LZ307_N; i++) {
        if (t[i].n && t[i].w == w && t[i].h == h && !strncmp(t[i].name, name, N48LZ307_LEN - 1)) { t[i].n++; t[i].bytes += bytes; return; }
        if (t[i].bytes < lo->bytes) lo = &t[i];
    }
    memset(lo, 0, sizeof *lo); strncpy(lo->name, name, N48LZ307_LEN - 1); lo->w = w; lo->h = h; lo->n = 1; lo->bytes = bytes;
}
static inline int n48lz307_top(const n48lz307_ent *t) {
    int b = -1;
    for (int i = 0; i < N48LZ307_N; i++) if (t[i].n && (b < 0 || t[i].bytes > t[b].bytes)) b = i;
    return b;
}
