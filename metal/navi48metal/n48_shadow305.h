// n48_shadow305.h: Metal 305, when WindowServer stops keeping a window in VRAM (host-tested: test-shadow305.c).
// A window drawn by the CPU lives in system memory; WindowServer copies it into a VRAM shadow when it changed and composites from there. Since Metal 273 a window whose
// pages had changed on most touches was "opted out" for 30 s after THREE changes. A zoom, restore or resize animation changes the window on every frame, so every
// animated window was opted out within ~20 ms, and the textures made meanwhile stayed on the pages for as long as they lived. A full-size window (5120x2718, 53 MiB)
// is then read over PCIe by every pass of every composite: 2.05 ms instead of 0.22 ms for the same pass (RX 9070 XT, 4K HiDPI at 160 Hz, 23 Dec 2026), 2.9 ms of the
// 6.25 ms a frame has. With HDR on (and an HDR video) the frames no longer fitted.
// The measurement with the rule on and off (same day) showed few opt-outs and no difference to see: what kept the big surfaces on the pages was the deferral of Metal 294
// (n48_shadow306.h). The rule stays because an animated window still has no reason to leave VRAM.
// One copy costs about as much as ONE such pass, so the shadow only loses for a window that keeps changing on most touches for seconds.
#pragma once
#include <stdint.h>
#define N48SO305_UPLOADS 240u              // changes within the 10 s window of n48sh_note: an animation (0.2 - 0.5 s) stays far below
#define N48SO305_OUT_NS  3000000000ull     // and the window gets its shadow back soon after
static inline int n48so305_out(uint32_t touches, uint32_t uploads) { return uploads >= N48SO305_UPLOADS && (uint64_t)uploads * 2u > touches; }
// The big surfaces WindowServer still reads from the pages, for the log: up to N48SO305_N at a time, the least read one makes room.
#define N48SO305_N 24
typedef struct { uint32_t sid, w, h, reads, why; uint64_t firstNs; } n48so305_ent;
static inline n48so305_ent *n48so305_note(n48so305_ent *t, uint32_t sid, uint32_t w, uint32_t h, uint32_t why, uint64_t now) {
    n48so305_ent *lo = &t[0];
    for (int i = 0; i < N48SO305_N; i++) {
        if (t[i].sid == sid && t[i].w == w && t[i].h == h) { t[i].reads++; t[i].why = why; return &t[i]; }
        if (t[i].reads < lo->reads) lo = &t[i];
    }
    *lo = (n48so305_ent){ .sid = sid, .w = w, .h = h, .reads = 1, .why = why, .firstNs = now };
    return lo;
}
static inline int n48so305_top(const n48so305_ent *t) {   // the most read entry, -1 = none
    int b = -1;
    for (int i = 0; i < N48SO305_N; i++) if (t[i].reads && (b < 0 || t[i].reads > t[b].reads)) b = i;
    return b;
}
