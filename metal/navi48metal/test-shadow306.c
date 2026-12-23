// Metal 306: the first-use budget of VRAM shadows.
#include "n48_shadow306.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    const uint64_t s = 1000000000ull, mb = 1ull << 20;
    n48fs306 b = { 0 };
    int n = 0; for (int i = 0; i < 100; i++) n += n48fs306_take(&b, 24 * mb, s + (uint64_t)i * 1000ull);       // a resized HDR window: 100 tiles of 24 MiB at once
    assert(n == 42);                                                                                          // 1 GiB
    n48fs306 c = { 0 }; n = 0; for (int i = 0; i < 100; i++) n += n48fs306_take(&c, 4 * mb, s);                // small ones: the count is the limit
    assert(n == 48);
    n48fs306 d = { 0 }; n = 0; for (int i = 0; i < 71 * 60; i++) n += n48fs306_take(&d, 20 * mb, s + (uint64_t)i * (s / 71));   // Chromium's stream for a minute
    assert(n >= 12 * 60 - 20 && n <= 12 * 60 + 60);                                                           // about 12 a second, not 71
    n48fs306 e = { 0 }; for (int i = 0; i < 100; i++) (void)n48fs306_take(&e, 24 * mb, s);
    assert(!n48fs306_take(&e, 24 * mb, s + s / 100) && n48fs306_take(&e, 24 * mb, s + s / 5));                 // it comes back quickly
    n = 0; for (int i = 0; i < 100; i++) n += n48fs306_take(&e, 24 * mb, 60 * s);
    assert(n == 42);                                                                                          // full again, never more than full
    assert(!n48fs306_take(&e, 24 * mb, 1));                                                                   // a clock that steps back gives nothing
    n48fs306 f = { 0 }; n = 0; (void)n48fs306_take(&f, 1024 * mb, s); for (int i = 1; i <= 100000; i++) n += n48fs306_take(&f, 4 * mb, s + (uint64_t)i * 20000ull);   // asked every 20 us for 2 s
    assert(n >= 24 && n <= 24 + 48);
    n48fs306 h = { 0 }; for (int i = 0; i < 48; i++) (void)n48fs306_take(&h, 4 * mb, s);
    n = 0; for (int i = 1; i <= 100000; i++) n += n48fs306_take(&h, 4 * mb, s + (uint64_t)i * 20000ull);
    assert(n >= 22 && n <= 24);                                                                               // the count comes back too when it is asked all the time
    n48fs306 g = { 0 }; assert(!n48fs306_take(&g, 2048 * mb, s) && n48fs306_take(&g, 81 * mb, s));             // one that can never fit takes nothing from the others
    puts("test-shadow306: PASS"); return 0;
}
