// Host test of n48_heldset.h: cc -O2 -fsanitize=address,undefined -o t test-heldset.c && ./t
#include "n48_heldset.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int bad; static long checks;
#define OK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)
static uint32_t rnd(void) { static uint32_t x = 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static uintptr_t *grow(uintptr_t *t, uint32_t *cap) {   // as -n48RSetAdd: does
    uint32_t nc = *cap ? *cap * 2 : 256; uintptr_t *n = calloc(nc, sizeof *n);
    for (uint32_t i = 0; i < *cap; i++) if (t[i]) { uint32_t h = n48hs_at(t[i], nc); while (n[h]) h = (h + 1) & (nc - 1); n[h] = t[i]; }
    free(t); *cap = nc; return n;
}
int main(void) {
    OK(n48hs_find(NULL, 0, 16) == 0); OK(!n48hs_known(NULL, 0, 16, N48HS_BUFFER));
    for (uintptr_t k = 0x600000000000; k < 0x600000004000; k += 16) for (unsigned g = 1; g < 6; g++) OK(n48hs_at(k | g, 1024) == n48hs_at(k, 1024));   // the kind does not move an entry
    for (int run = 0; run < 40; run++) {
        enum { N = 5000 }; static uintptr_t obj[N]; static unsigned kind[N]; uintptr_t *t = NULL; uint32_t cap = 0, n = 0;
        for (int i = 0; i < N; i++) { obj[i] = 0x7f0000000000 + (uintptr_t)i * (run & 1 ? 0x1000 : 0x30) + (uintptr_t)(rnd() % 2) * 16; kind[i] = 0; }
        for (int i = 0; i < N; i++) { int d = 0; for (int j = i - 2; j < i; j++) if (j >= 0 && obj[j] == obj[i]) d = 1; if (d) obj[i] = 0x7e0000000000 + (uintptr_t)i * 64; }
        for (int step = 0; step < 20000; step++) {
            const int i = (int)(rnd() % (N / 2)); const uintptr_t k = obj[i]; uint32_t h = n48hs_find(t, cap, k); const int in = h < cap;
            if (!in) {   // hold
                if (n * 2 >= cap) t = grow(t, &cap);
                h = n48hs_at(k, cap); while (t[h]) h = (h + 1) & (cap - 1); t[h] = k; n++;
            }
            OK(n48hs_find(t, cap, k) < cap); OK(N48HS_OBJ(t[n48hs_find(t, cap, k)]) == k); OK(N48HS_KIND(t[n48hs_find(t, cap, k)]) == kind[i]);
            if (rnd() & 1 && !kind[i]) { kind[i] = 1 + rnd() % 5; t[n48hs_find(t, cap, k)] = k | kind[i]; }
            for (unsigned g = 1; g < 6; g++) OK(n48hs_known(t, cap, k, g) == (kind[i] == g));
            const uintptr_t q = obj[N / 2 + rnd() % (N / 2)]; OK(n48hs_find(t, cap, q) == cap); OK(!n48hs_known(t, cap, q, N48HS_BUFFER));
        }
        OK(!n48hs_known(t, cap, 0, N48HS_BUFFER)); OK(n48hs_find(t, cap, 0) == cap);
        free(t);
    }
    printf("test-heldset: %ld checks, %d failed\n", checks, bad); return bad != 0;
}
