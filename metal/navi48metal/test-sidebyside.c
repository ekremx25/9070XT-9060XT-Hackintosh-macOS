// test-sidebyside.c: host test of n48_sidebyside.h together with n48_computehazard.h. Random encoders are played against a model of the GPU: a
// dispatch may run together with every other one that no barrier separates it from. Serial encoders: two that touch the same resource, one of
// them writing, are never side by side. Concurrent ones: exactly the application's barriers separate, and no more barriers than it asked for.
#include "n48_computehazard.h"
#include "n48_sidebyside.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#define ND 400
static uint32_t seed = 1; static uint32_t rnd(uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; }
int main(void) {
    uint64_t left = 0, waits = 0, idle = 0, pairs = 0;
    for (int run = 0; run < 4000; run++) {
        const bool conc = run & 1, en = (run & 2) != 0; n48sb_state s; n48sb_begin(&s, conc, en); assert(s.on == (conc && en)); N48ComputeHazardTracker t; n48ch_init(&t);
        static uint8_t r[ND][8], w[ND][8]; int epoch[ND], app[ND], n = 1 + (int)rnd(ND - 1), e = 0, a = 0, rec = 0; bool some = false; uint32_t want = 0;
        for (int i = 0; i < n; i++) {
            if (!rnd(6)) {   // the application's barrier
                const n48sb_wait k = n48sb_ask(&s); a++;
                if (s.on) { assert(k == (some ? N48SB_COMPUTE : N48SB_NOTHING)); want += some; } else assert(k == N48SB_FULL);
                if (k) { e++; rec++; } if (k == N48SB_FULL) n48ch_reset(&t); some = false;
            }
            if (!rnd(40)) { n48ch_reset(&t); n48sb_flushed(&s); e++; some = false; }   // the driver's own full barrier
            memset(r[i], 0, 8); memset(w[i], 0, 8); n48ch_access c; n48ch_acc_begin(&c, false);
            for (int k = 0; k < 3; k++) { const uint32_t h = rnd(8); const bool wr = rnd(3) == 0; (wr ? w : r)[i][h] = 1; n48ch_acc_add(&c, h + 1, wr); }
            const bool hz = n48ch_pre_dispatch(&t, &c) != 0; const n48sb_wait k = n48sb_dispatch(&s, hz); assert(k != N48SB_FULL); assert(!s.on || k == N48SB_NOTHING); if (!s.on) assert((k == N48SB_COMPUTE) == hz);
            if (k) { e++; rec++; } epoch[i] = e; app[i] = a; some = true;
        }
        for (int i = 0; i < n; i++) for (int j = i + 1; j < n && epoch[j] == epoch[i]; j++) {
            pairs++; if (s.on) { assert(app[i] == app[j]); continue; }   // never together across a barrier of the application
            for (int h = 0; h < 8; h++) assert(!(w[i][h] && (w[j][h] || r[j][h])) && !(r[i][h] && w[j][h]));
        }
        if (s.on) assert(s.waits == 0 && (uint32_t)rec == want && s.asked - s.idle == want); else assert(s.left == 0 && s.idle == 0);
        assert(s.dispatches == (uint32_t)n); left += s.left; waits += s.waits; idle += s.idle;
    }
    assert(left > 10000 && waits > 10000 && idle > 100 && pairs > 100000);
    printf("sidebyside: %llu waits kept in serial encoders, %llu left out in concurrent ones, %llu of the application's had nothing to wait for\n", (unsigned long long)waits, (unsigned long long)left, (unsigned long long)idle);
    return 0;
}
