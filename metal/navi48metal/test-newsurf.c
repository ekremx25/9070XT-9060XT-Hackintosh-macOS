// The frames of surfaces the kernel's table does not know yet (n48_newsurf.h), forgetting a table entry (n48_m6route.h), and the wiring of both.
#include <stdio.h>
#include <string.h>
#include "n48_newsurf.h"
#include "n48_m6route.h"
#include "n48_test_source.h"
static int checks, bad;
#define CHECK(name, c) do { ++checks; if (!(c)) { ++bad; printf("FAIL %s (line %d)\n", name, __LINE__); } } while (0)
static size_t blob(uint8_t *b, uint32_t gen, const uint32_t (*e)[2], uint32_t n) {
    uint32_t w[3 + 3 * N48M6_MAX_SURF] = { 2, n, gen };
    for (uint32_t i = 0; i < n; i++) { w[3 + 3 * i] = e[i][0]; w[4 + 3 * i] = e[i][1]; w[5 + 3 * i] = 0; }
    for (uint32_t i = 0; i < 3 + 3 * n; i++) { b[4 * i] = (uint8_t)w[i]; b[4 * i + 1] = (uint8_t)(w[i] >> 8); b[4 * i + 2] = (uint8_t)(w[i] >> 16); b[4 * i + 3] = (uint8_t)(w[i] >> 24); }
    return 4 * (3 + 3 * (size_t)n);
}
int main(int argc, char **argv) {
    (void)argc; (void)argv;
    n48ns l; memset(&l, 0, sizeof l);
    CHECK("bad notes", n48ns_note(&l, 0, 1, 1, 1) < 0 && n48ns_note(&l, 5, 1, 0, 1) < 0);
    int a = n48ns_note(&l, 8, 1, 10, 100), b = n48ns_note(&l, 12, 1, 11, 100);
    CHECK("two surfaces, two entries", a >= 0 && b >= 0 && a != b);
    CHECK("the newer frame of a surface replaces the older", n48ns_note(&l, 8, 2, 12, 101) == a && l.e[a].seq == 12 && l.e[a].mask == 2 && n48ns_note(&l, 8, 2, 12, 101) < 0);
    CHECK("order", n48ns_next(&l, 0) == b && n48ns_next(&l, 11) == a && n48ns_next(&l, 12) < 0);
    CHECK("no display yet: wait", n48ns_decide(&l, a, -1, 0, 200) == N48NS_WAIT && l.e[a].valid);
    CHECK("the display took a newer frame: dropped", n48ns_decide(&l, b, 2, 50, 200) == N48NS_DROP && !l.e[b].valid && l.superseded == 1);
    CHECK("shown", n48ns_decide(&l, a, 1, 9, 200) == N48NS_SHOW && !l.e[a].valid && l.shown == 1 && n48ns_next(&l, 0) < 0);
    a = n48ns_note(&l, 9, 1, 20, 1000);
    CHECK("too old", n48ns_decide(&l, a, -1, 0, 1000 + N48NS_STALE_NS) == N48NS_WAIT && n48ns_decide(&l, a, -1, 0, 1001 + N48NS_STALE_NS) == N48NS_DROP && l.expired == 1);
    for (uint32_t i = 0; i < N48NS_MAX; i++) n48ns_note(&l, 100 + i, 1, 30 + i, 1);
    a = n48ns_note(&l, 500, 1, 90, 1);
    CHECK("full: the oldest leaves", a >= 0 && l.evicted == 1 && l.e[n48ns_next(&l, 0)].seq == 31);
    CHECK("pauses", n48ns_pause(0) == N48NS_FIRST_NS && n48ns_pause(N48NS_FIRST_NS) == 2 * N48NS_FIRST_NS && n48ns_pause(N48NS_LAST_NS) == N48NS_LAST_NS);

    n48m6_t s; memset(&s, 0, sizeof s); s.latch = 1; uint8_t buf[256];
    const uint32_t e1[][2] = { { 2, 2 }, { 8, 2 }, { 9, 1 } }, e2[][2] = { { 2, 2 }, { 9, 1 }, { 30, 0 } }, e3[][2] = { { 2, 2 }, { 9, 1 }, { 30, 0 }, { 8, 1 } };
    CHECK("table", n48m6_parse(&s, buf, blob(buf, 5, e1, 3)) == 0 && n48m6_find(&s, 8)->inst == 2);
    CHECK("forgotten", n48m6_forget(&s, 8, 7) == 1 && !n48m6_find(&s, 8) && n48m6_find(&s, 9)->inst == 1 && n48m6_find(&s, 2)->inst == 2 && s.n == 2);
    CHECK("the cache still counts as old", n48m6_table_stale(&s, 7));
    CHECK("an older table does not bring it back", n48m6_parse(&s, buf, blob(buf, 6, e1, 3)) == -2 && !n48m6_find(&s, 8));
    n48m6_t t; memset(&t, 0, sizeof t); (void)n48m6_parse(&t, buf, blob(buf, 6, e1, 3));
    CHECK("... nor through the refresh paths", n48m6_store(&s, &t) == -2 && !n48m6_find(&s, 8));
    CHECK("the new table", n48m6_parse(&s, buf, blob(buf, 7, e2, 3)) == 0 && !n48m6_find(&s, 8) && n48m6_find(&s, 30));
    CHECK("learnt again, for its new display", n48m6_parse(&s, buf, blob(buf, 8, e3, 4)) == 0 && n48m6_find(&s, 8)->inst == 1);
    CHECK("unknown number", n48m6_forget(&s, 77, 8) == 0 && s.n == 4 && n48m6_forget(&s, 0, 8) == 0);

    char *m = n48_bundle_source(".");
    if (m) {
        CHECK("glue: a display surface is announced where it becomes one", strstr(m, "n48s_surface_met(s);") != NULL);
        CHECK("glue: the mark is set only after the kernel took the word", strstr(m, "IOSurfaceSetValue(s, N48NS_KEY, kCFBooleanTrue);") && strstr(m, "if (rc || no != 3) {") );
        CHECK("glue: a lost frame is remembered", strstr(m, "if (!take && ptent == 2 && !_cuIs) n48ns_b_lost(dt, dmask, _nq);") != NULL);
        CHECK("glue: a frame that takes a slot is recorded", strstr(m, "atomic_store(&n48ns_taken[inst], atomic_load(&N48S.seq));") != NULL);
    } else CHECK("sources", 0);
    printf("newsurf: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
