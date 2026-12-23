// Metal 303: when an HDR picture may be copied instead of computed.
#include "n48_tonereuse.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    uint8_t a[12288], b[12288]; for (size_t i = 0; i < sizeof a; i++) a[i] = b[i] = (uint8_t)(i * 7);
    assert(n48tr_hash(a, sizeof a) == n48tr_hash(b, sizeof b) && n48tr_hash(a, 0) != 0);
    for (size_t i = 0; i < sizeof a; i += 61) { b[i] ^= 1; assert(n48tr_hash(a, sizeof a) != n48tr_hash(b, sizeof b)); b[i] ^= 1; }      // any byte counts
    assert(n48tr_hash(a, 100) != n48tr_hash(a, 101) && n48tr_hash("\0\0\0", 3) != n48tr_hash("\0\0\0\0", 4));
    for (size_t o = 0; o < 40; o++) for (size_t n = 0; n < 200; n += 7) assert(n48tr_hash_vram(a + o, n) == n48tr_hash(a + o, n));      // any alignment and length
    assert(n48tr_hash_vram(a, sizeof a) == n48tr_hash(a, sizeof a) && n48tr_hash_vram(a, N48TR_MAX_BUF + 1) == 0);
    n48tr_key x = { 0 }, y;
    x.source = 5; assert(n48tr_add(&x, 1) && n48tr_add(&x, 2)); y = x; assert(n48tr_diff(&x, &y) == -1);
    y.source = 6; assert(n48tr_diff(&x, &y) == -2); y.source = 5; y.part[1] = 3; assert(n48tr_diff(&x, &y) == 1);
    y = x; assert(n48tr_add(&y, 9) && n48tr_diff(&x, &y) == 2); x.source = y.source = 0; assert(n48tr_diff(&x, &y) == -2);      // an unknown source never matches
    x.n = N48TR_PARTS; assert(!n48tr_add(&x, 1) && x.n == N48TR_PARTS);
    puts("test-tonereuse: PASS"); return 0;
}
