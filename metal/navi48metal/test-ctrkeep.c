// Host test of n48_ctrkeep.h: every pool is in exactly one place (spare, in use, destroyed), and the limits hold.
#include "n48_ctrkeep.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails;
#define CK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
enum { MAXP = 200000 };
static unsigned char st[MAXP]; static uint64_t out[4096]; static int nout; static uint64_t next = 1, made, dropped; static n48ck K;   // st: 0 not made, 1 spare, 2 in use, 3 destroyed
static uint64_t R = 88172645463325252ull; static uint32_t rnd(uint32_t n) { R ^= R << 13; R ^= R >> 7; R ^= R << 17; return (uint32_t)(R >> 20) % n; }
static void take(void) { uint64_t p = n48ck_take(&K); if (p) { CK(st[p] == 1, "pool %llu given out in state %d", (unsigned long long)p, st[p]); } else { p = next++; made++; n48ck_out(&K); } st[p] = 2; out[nout++] = p; }
static void give(int i) { const uint64_t p = out[i]; out[i] = out[--nout]; if (n48ck_give(&K, p)) st[p] = 1; else { st[p] = 3; dropped++; } }
static void ahead(void) { if (n48ck_short(&K)) { const uint64_t p = next++; made++; const int in = n48ck_add(&K, p); CK(in, "a pool made ahead has no room"); st[p] = in ? 1 : 3; } }
static void check(void) {
    CK(K.used == nout, "%d in use, %d are", K.used, nout); CK(K.n >= 0 && K.n <= (K.keep ? N48CK_MOST : N48CK_PLAIN), "%d spare", K.n);
    static uint64_t seen[MAXP]; static uint64_t mark; mark++; for (int i = 0; i < K.n; i++) { const uint64_t p = K.v[i]; CK(p && p < next && st[p] == 1 && seen[p] != mark, "place %d holds %llu", i, (unsigned long long)p); seen[p] = mark; }
    CK((uint64_t)(K.n + K.used) + dropped == made, "%d + %llu are not %llu", K.n + K.used, (unsigned long long)dropped, (unsigned long long)made);
}
int main(void) {
    // keep off: the reserve of 32, as before
    { uint64_t a[N48CK_PLAIN]; int n = 0; for (int round = 0; round < 200; round++) { const int k = 1 + (int)rnd(80); while (nout < k) { const uint64_t p = n ? a[--n] : 0; const uint64_t was = next; take(); CK(p ? out[nout - 1] == p : out[nout - 1] == was, "not the pool the old list gives"); }
        while (nout) { const uint64_t p = out[nout - 1]; const uint64_t d = dropped; give(nout - 1); if (n < N48CK_PLAIN) { a[n++] = p; CK(dropped == d, "destroyed with room"); } else CK(dropped == d + 1, "kept without room"); } check(); } CK(!n48ck_short(&K), "wants pools with keep off"); }
    // keep on: the stock, then nothing is made or destroyed while up to 240 are in use
    K.keep = 1; while (n48ck_short(&K)) ahead();
    CK(K.n + K.used == N48CK_STOCK, "stock %d", K.n + K.used); { const uint64_t m = made, d = dropped; for (int i = 0; i < 20000; i++) { if (nout < 240 && (!nout || rnd(2))) take(); else give((int)rnd((uint32_t)nout)); } check(); CK(made == m && dropped == d, "made %llu destroyed %llu", (unsigned long long)(made - m), (unsigned long long)(dropped - d)); while (nout) give(0); }
    // a higher peak: made then, topped up afterwards, and the same peak needs nothing more
    while (nout < 300) take();
    while (nout) give(0);
    while (n48ck_short(&K)) ahead();
    CK(K.n + K.used == 300 + N48CK_MORE, "after a peak of 300: %d", K.n + K.used); { const uint64_t m = made; while (nout < 300) take(); CK(made == m, "the second peak made some"); check(); }
    // the bound
    while (nout < 1500) take();
    while (nout) give(0);
    check(); CK(K.n == N48CK_MOST, "%d kept", K.n); CK(!n48ck_short(&K), "wants more than the most");
    // at random, checked after every step
    for (int i = 0; i < 60000 && next < MAXP - 2; i++) { const uint32_t r = rnd(1000); if (r < 40) ahead(); else if (nout && (nout > 700 || rnd(2))) give((int)rnd((uint32_t)nout)); else take(); check(); if (fails > 20) break; }
    printf(fails ? "test-ctrkeep: %d FAILED\n" : "test-ctrkeep: ok (%d failures)\n", fails); return fails != 0;
}
