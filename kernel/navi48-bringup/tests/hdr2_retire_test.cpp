// d28: in HDR the second display's un-encoded working surface (a former scanout surface with the same ID) is not shown. The kernel's table and the bundle's own reader / planner over the published blob; no hardware.
#include <cstdio>
#include <cstring>
#include "../src/amd/native_m6_pure.h"
#include "../../../metal/navi48metal/n48_m6x.h"
static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
using namespace n48m6;
static SurfTable t {};
static uint32_t gen = 0;
static int plan(uint32_t sid) {                    // what the bundle does with a frame drawn into `sid`: the published blob, its parser, its planner
    static uint8_t b[kBlobBufBytes]; const uint32_t n = blob_build_v2(t, ++gen, b, sizeof b);
    n48m6_t s; memset(&s, 0, sizeof s); s.latch = 1;
    CHECK(n && n48m6_parse(&s, b, n) == 0);
    int tent = 0; const int p = n48x_plan_inst(&s, sid, 0x6u, &tent);
    CHECK(!tent || p == N48X_PLAN_DP);
    return tent ? 100 : p;                         // 100 = unknown: tentatively the main display
}
int main() {
    // SDR: the main display shows 2 / 7, the 4K 3 / 4 / 24
    for (int i = 0; i < 40; ++i) { learn_surface(t, i & 1 ? 2u : 7u, kInstDp, true); learn_surface(t, i % 3 == 0 ? 3u : i % 3 == 1 ? 4u : 24u, kInstMonA, true); }
    CHECK(plan(3u) == N48X_PLAN_MONA && plan(24u) == N48X_PLAN_MONA && plan(2u) == N48X_PLAN_DP);
    CHECK(retire_idle(t, kInstMonA) == 0u);        // a live cycle of three is never touched
    // HDR: only 234 / 235 are submitted; 3 is the working surface
    uint32_t retired = 0u, at = 0u;
    for (uint32_t i = 1; i <= 60u; ++i) {
        learn_surface(t, i & 1u ? 234u : 235u, kInstMonA, true); learn_surface(t, i & 1u ? 2u : 7u, kInstDp, true);
        const uint32_t c = retire_idle(t, kInstMonA); retired += c; if (c && !at) at = i;
    }
    CHECK(retired == 3u && at >= kRetireSubmits - 3u && at <= kRetireSubmits);
    CHECK(plan(3u) == N48X_PLAN_SKIP && plan(4u) == N48X_PLAN_SKIP && plan(24u) == N48X_PLAN_SKIP);      // no slot, and never tentatively on the main display
    CHECK(plan(234u) == N48X_PLAN_MONA && plan(235u) == N48X_PLAN_MONA && plan(2u) == N48X_PLAN_DP && plan(7u) == N48X_PLAN_DP);
    // an ID that is submitted again is that pipe's again, at once: on this display, or reused on the main one
    CHECK(learn_surface(t, 4u, kInstMonA, true) == kLReplaced && plan(4u) == N48X_PLAN_MONA);
    CHECK(learn_surface(t, 24u, kInstDp, true) == kLReplaced && plan(24u) == N48X_PLAN_DP);
    // HDR off: what is still retired comes back; nothing else changes
    CHECK(unretire(t, kInstMonA) == 1u && plan(3u) == N48X_PLAN_MONA && plan(24u) == N48X_PLAN_DP && plan(234u) == N48X_PLAN_MONA);
    CHECK(unretire(t, kInstMonA) == 0u);
    // a genuinely two-pipe ID is not a retired one: HDR off must not clear it
    CHECK(learn_surface(t, 3u, kInstMonA, true) == kLSame && learn_surface(t, 3u, kInstDp, true) == kLBecameAmbiguous);
    CHECK(unretire(t, kInstMonA) == 0u && plan(3u) == N48X_PLAN_SKIP);
    CHECK(retire_idle(t, kInstNone) == 0u && t.busy == 0u);
    if (!bad) puts("hdr2_retire_test: ok");
    return bad != 0;
}
