// n48_panels.h: X-Plane's instrument panels are drawn in video memory. Pure C, host test: test-panels.c.
// X-Plane draws every instrument screen into an IOSurface (OpenGL plugins may draw on the screens too) and copies it into an ordinary texture, in every
// frame. A surface under 4 MiB gets no shadow (n48sh_*, the kernel refuses it), so on its system-memory pages these passes and copies go over PCIe
// (RX 9060 XT, PCIe 3.0: 2.9 ms of an 18.7 ms frame).
// Such a surface gets a texture of its own in video memory, "the card's copy". Render passes and texture copies use it instead of the pages. Everything
// else keeps using the pages, and the card's copy is brought back to them first. The rules, for one surface:
//   * valid: the card's copy holds the picture. dirty: the pages do not have it yet.
//   * any other GPU use that reads makes the pages current before it, and for a while every command buffer that draws brings them up to date at its end;
//   * any other GPU use that writes makes the card's copy stale, and for a while the surface is used on its pages, as before;
//   * the CPU changed the pages (the surface's seed): they are loaded again; if the card's copy was dirty the pages win, and the surface stays on them for a while;
//   * otherwise the pages are brought up to date a few times in two seconds, for a CPU reader that asks nobody.
#ifndef N48_PANELS_H
#define N48_PANELS_H
#include <stdint.h>
#define N48PAN_MIN (256ull << 10)
#define N48PAN_MAX (4ull << 20)        // from here on the surface has a shadow
#define N48PAN_HOLD 2000000000ull      // "a while"
#define N48PAN_BACK 500000000ull       // pages this old are brought up to date
enum { N48PAN_DRAWN, N48PAN_READ, N48PAN_LOADED, N48PAN_BACKS, N48PAN_FLUSHED, N48PAN_ONPAGES, N48PAN_OREADS, N48PAN_OWRITES, N48PAN_CPU, N48PAN_LOST, N48PAN_COUNTS };
typedef struct { uint64_t readNs, writeNs, backNs; uint32_t seed, gen, turn; uint8_t valid, dirty, off; uint32_t n[N48PAN_COUNTS]; } n48pan_state;   // turn: its number, so that not all are brought up to date in one frame
typedef struct { uint8_t card, load, flush; } n48pan_act;   // use the card's copy; the pages into it first; it into the pages first

// A surface X-Plane made itself: no pixel format (a window's drawable has one), one plane, 4 bytes per pixel, rows of whole pixels
static inline int n48pan_surface(uint64_t bytes, uint64_t planes, uint64_t bpe, uint32_t pf) { return bytes >= N48PAN_MIN && bytes < N48PAN_MAX && planes <= 1 && bpe == 4 && pf == 0; }
static inline int n48pan_recent(uint64_t then, uint64_t now) { return then && now - then < N48PAN_HOLD; }
// Did the CPU change the pages since the card's copy was made? Then they are the newest picture
static inline void n48pan_cpu(n48pan_state *s, uint64_t now, uint32_t seed) {
    if (!s->valid || s->seed == seed) return;
    s->valid = 0; s->n[N48PAN_CPU]++; if (s->dirty) { s->dirty = 0; s->n[N48PAN_LOST]++; s->writeNs = now ? now : 1; }
}
// A render pass (need: it keeps what is there) or a texture copy of X-Plane's. can: the switch is on and there is a card's copy
static inline n48pan_act n48pan_own(n48pan_state *s, int can, uint64_t now, uint32_t seed, int need, int write) {
    n48pan_act a = { 0, 0, 0 }; n48pan_cpu(s, now, seed);
    if (!can || s->off || n48pan_recent(s->writeNs, now)) {
        a.flush = s->dirty && need; if (a.flush) s->n[N48PAN_FLUSHED]++;
        if (need || write) s->dirty = 0;
        if (write) s->valid = 0;
        if (can) s->n[N48PAN_ONPAGES]++;
        return a;
    }
    a.card = 1; a.load = need && !s->valid; if (a.load) s->n[N48PAN_LOADED]++;
    if (!s->valid) { s->valid = 1; s->seed = seed; }
    if (write) { s->dirty = 1; s->gen++; }
    s->n[write ? N48PAN_DRAWN : N48PAN_READ]++;
    return a;
}
// Any other use of the surface. 1: the card's copy into the pages first
static inline int n48pan_other(n48pan_state *s, uint64_t now, uint32_t seed, int need, int write) {
    if (!need && !write) return 0;
    n48pan_cpu(s, now, seed);
    const int flush = s->dirty && need; s->dirty = 0; if (flush) s->n[N48PAN_FLUSHED]++;
    if (need) { s->readNs = now ? now : 1; s->n[N48PAN_OREADS]++; }
    if (write) { s->valid = 0; s->writeNs = now ? now : 1; s->n[N48PAN_OWRITES]++; }
    return flush;
}
// The end of a command buffer that drew into the card's copy, last as its change number `gen`, and has not brought it back since. 1: bring it back now
static inline int n48pan_end(n48pan_state *s, uint64_t now, uint32_t gen) {
    if (!s->off && !n48pan_recent(s->readNs, now) && (!s->dirty || (s->backNs && now - s->backNs < N48PAN_BACK + (uint64_t)(s->turn % 8u) * 37000000ull))) return 0;
    s->backNs = now ? now : 1; if (s->gen == gen) s->dirty = 0;
    s->n[N48PAN_BACKS]++; return 1;
}
#endif
