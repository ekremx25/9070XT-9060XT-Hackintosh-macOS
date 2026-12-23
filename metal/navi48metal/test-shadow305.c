// Metal 305: an animated window keeps its VRAM shadow; the log's table of surfaces read from the pages.
#include "n48_shadow305.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(!n48so305_out(3, 3) && !n48so305_out(80, 80));            // the start of an animation; half a second of one at 160 Hz
    assert(!n48so305_out(239, 239) && n48so305_out(240, 240));       // changing on every touch for seconds
    assert(!n48so305_out(1600, 600) && !n48so305_out(480, 240));     // redrawn at 60 Hz on a 160 Hz desktop: composited from the shadow more often than it changes
    assert(n48so305_out(479, 240));
    assert(n48so305_out(UINT32_MAX, UINT32_MAX));                    // no overflow in the comparison
    n48so305_ent t[N48SO305_N] = { { 0 } };
    assert(n48so305_top(t) == -1);
    for (int i = 0; i < 5; i++) n48so305_note(t, 7, 5120, 2718, 3, 100);
    n48so305_note(t, 9, 1920, 1080, 7, 200);
    assert(t[n48so305_top(t)].sid == 7 && t[n48so305_top(t)].reads == 5 && t[n48so305_top(t)].firstNs == 100);
    n48so305_note(t, 7, 2560, 1440, 3, 300);                         // the same number, another size: another surface
    assert(t[n48so305_top(t)].reads == 5);
    for (uint32_t s = 100; s < 100 + 3 * N48SO305_N; s++) n48so305_note(t, s, 10, 10, 3, 400);   // a full table drops the least read, never the busiest
    assert(t[n48so305_top(t)].sid == 7 && t[n48so305_top(t)].w == 5120);
    puts("test-shadow305: PASS"); return 0;
}
