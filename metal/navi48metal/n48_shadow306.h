// n48_shadow306.h: Metal 306, a new big surface may live in VRAM from its first use, within a budget (host-tested: test-shadow306.c).
// Metal 294 (0.10.0) gave a surface its VRAM shadow only when its import was taken a SECOND time, because Chromium can hand over a new 20 MiB surface per frame
// (71 a second, 1.4 GiB/s of shadows). But a window's tiles are imported once and then stay: they never got a second import, so they were drawn by the browser and read
// by WindowServer over PCIe for as long as they lived. With HDR on they are half-float, 24 MiB each (Edge, 4608x672 x3 + 5120x704, read in EVERY frame, RX 9070 XT,
// 23 Dec 2026), and every resize made new ones: WindowServer's frames waited up to 413 ms behind the browser's passes.
// Now: a token bucket. A burst (a window resized, opened, zoomed) is served at once, a steady stream of one-shot surfaces only at the refill rate; the rest is deferred
// as before.
#pragma once
#include <stdint.h>
#define N48FS306_BURST     48u                    // surfaces
#define N48FS306_PER_S     12u
#define N48FS306_BURST_B   (1024ull << 20)        // bytes
#define N48FS306_PER_S_B   (512ull << 20)         // a page that redraws hands over about five 81 MiB half-float surfaces a second
typedef struct { uint64_t lastNs, bytes; uint64_t milli; int init; } n48fs306;   // milli = thousandths of a surface, so a short interval is not lost
static inline int n48fs306_take(n48fs306 *b, uint64_t size, uint64_t now) {
    if (!b->init) { b->init = 1; b->lastNs = now; b->bytes = N48FS306_BURST_B; b->milli = N48FS306_BURST * 1000ull; }
    uint64_t dt = now > b->lastNs ? now - b->lastNs : 0ull;
    if (dt > 10000000000ull) dt = 10000000000ull;   // a full bucket after at most 4 s anyway
    const uint64_t us = dt / 1000ull;
    if (us >= 1000ull) {   // in steps of a millisecond at least: a shorter interval would round to nothing and still move the clock
        b->lastNs = now;
        b->milli += us * N48FS306_PER_S / 1000ull; if (b->milli > N48FS306_BURST * 1000ull) b->milli = N48FS306_BURST * 1000ull;
        b->bytes += us * (N48FS306_PER_S_B / 1000000ull); if (b->bytes > N48FS306_BURST_B) b->bytes = N48FS306_BURST_B;
    }
    if (b->milli < 1000ull || b->bytes < size) return 0;
    b->milli -= 1000ull; b->bytes -= size; return 1;
}
