// test-panels.c: host test of n48_panels.h. Pictures are numbers: the pages hold one, the card's copy another. X-Plane's passes and copies, other GPU work,
// CPU writes and the switch come in any order; every reader has to find the newest picture, except a CPU reader while nobody else reads: a bounded age.
#include "n48_panels.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint64_t seed = 88172645463325252ull; static uint32_t rnd(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (uint32_t)(seed >> 20) % n; }
int main(void) {
    assert(n48pan_surface(3145728, 0, 4, 0) && n48pan_surface(1572864, 1, 4, 0) && !n48pan_surface(3145728, 0, 4, 'BGRA') && !n48pan_surface(4u << 20, 0, 4, 0) && !n48pan_surface(65536, 0, 4, 0) && !n48pan_surface(3145728, 2, 4, 0) && !n48pan_surface(3145728, 0, 8, 0));
    uint64_t own = 0, onpages = 0, lazy = 0, late = 0;
    for (int run = 0; run < 3000; run++) {
        n48pan_state s; memset(&s, 0, sizeof s); s.turn = rnd(9); uint64_t now = rnd(2) ? 0 : rnd(1000000000), truth = 1, pages = 1, card = 0, pagesNs = now; uint32_t sd = 7, wrote = 0, n[N48PAN_COUNTS] = { 0 };
        const int seldom = rnd(3) == 0, others = rnd(3), cpu = rnd(3) == 0, flips = rnd(2); int can = 1, cbw = 0; uint64_t next = 2;
        for (int i = 0; i < 400; i++) {
            now += rnd(8) ? rnd(20000000) : rnd(900000000); if (flips && !rnd(30)) can = !can;
            uint32_t k = rnd(20); if (seldom && k < 7 && rnd(12)) k = 8;   // some runs: screens that hardly ever change
            if (k < 12) {   // X-Plane: 0-5 a pass that clears, 6 one that keeps, 7-11 a copy out of it
                const int write = k < 7, need = k > 5; const n48pan_act a = n48pan_own(&s, can, now, sd, need, write);
                assert(!(a.card && a.flush) && !(a.load && !a.card) && (!a.card || can));
                if (a.flush) { pages = card; n[N48PAN_FLUSHED]++; } if (!a.card) cbw = 0; if (a.load) { card = pages; n[N48PAN_LOADED]++; }
                if (need) assert((a.card ? card : pages) == truth);
                if (write) { truth = next++; if (a.card) { card = truth; cbw = 1; wrote = s.gen; } else { pages = truth; pagesNs = now; } }
                if (a.card) own++; else onpages++;
            } else if (k < 14 && others) {   // other GPU work: reads, or with others == 2 also writes
                const int write = others == 2 && !rnd(3), need = !write || rnd(2);
                if (n48pan_other(&s, now, sd, need, write)) { pages = card; n[N48PAN_FLUSHED]++; }
                if (need || write) cbw = 0;   // a command buffer that uses the pages has nothing to bring back any more
                if (need) assert(pages == truth);
                if (write) { truth = pages = next++; pagesNs = now; }
            } else if (k == 14 && cpu && !cbw) {   // the CPU writes the whole picture under a lock, between two command buffers
                truth = pages = next++; pagesNs = now; sd++;
            } else if (k > 14) {   // the command buffer ends
                if (cbw) {
                    const int was = pages == truth, b = n48pan_end(&s, now, wrote); const uint64_t age = now - pagesNs;
                    if (b) { pages = card; pagesNs = now; n[N48PAN_BACKS]++; } else if (!was) { lazy++; if (age > late) late = age; assert(!n48pan_recent(s.readNs, now) && (!s.backNs || now - s.backNs < N48PAN_BACK + 7 * 37000000ull)); }
                }
                cbw = 0;
            }
            if (!s.dirty) assert(pages == truth); else if (s.seed == sd) assert(s.valid && card == truth);
        }
        assert(n[N48PAN_FLUSHED] == s.n[N48PAN_FLUSHED] && n[N48PAN_LOADED] == s.n[N48PAN_LOADED] && n[N48PAN_BACKS] == s.n[N48PAN_BACKS]);
    }
    // X-Plane's own frames: nothing else touches the surface. No load, no flush, about two write-backs a second
    n48pan_state s; memset(&s, 0, sizeof s); uint64_t now = 5;
    for (int f = 0; f < 6000; f++) { now += 16666667; n48pan_act a = n48pan_own(&s, 1, now, 3, 0, 1); assert(a.card && !a.load && !a.flush); (void)n48pan_end(&s, now, s.gen); a = n48pan_own(&s, 1, now, 3, 1, 0); assert(a.card && !a.load); }
    assert(s.n[N48PAN_DRAWN] == 6000 && s.n[N48PAN_READ] == 6000 && !s.n[N48PAN_LOADED] && !s.n[N48PAN_FLUSHED] && s.n[N48PAN_BACKS] > 150 && s.n[N48PAN_BACKS] < 205);
    // two command buffers, the later one encoded first: the earlier one must not hide the later picture
    memset(&s, 0, sizeof s); (void)n48pan_own(&s, 1, 10, 3, 0, 1); const uint32_t g1 = s.gen; (void)n48pan_own(&s, 1, 11, 3, 0, 1); const uint32_t g2 = s.gen;
    s.readNs = 11; assert(n48pan_end(&s, 12, g1) && s.dirty && n48pan_end(&s, 13, g2) && !s.dirty); assert(n48pan_end(&s, 14, g1));   // read by others lately: every time
    // a texture that does not fit appeared after the last drawing: the picture comes back at the end of the command buffer, however lately one did
    memset(&s, 0, sizeof s); (void)n48pan_own(&s, 1, 10, 3, 0, 1); s.backNs = 11; assert(!n48pan_end(&s, 12, s.gen) && s.dirty); s.off = 1; assert(n48pan_end(&s, 13, s.gen) && !s.dirty);
    assert(own > 100000 && onpages > 10000 && lazy > 1000);
    printf("panels: %llu uses of the card's copy, %llu on the pages, %llu ends with the pages behind\n", (unsigned long long)own, (unsigned long long)onpages, (unsigned long long)lazy);
    return 0;
}
