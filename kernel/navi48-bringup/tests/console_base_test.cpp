// 0.1.194: the bring-up region starts above the console AND its 64 KiB cursor.
// Issue report of 23 Dec 2026 (XFX RX 9070 XT, kernel 0.1.192): one start of six came up with a 1280x1024 console (5 MiB exactly), the region was put at 5 MiB, on the cursor;
// "aperture check: ... overlaps the console [0, +0x500000) or its 64 KiB cursor; refusing", no acceleration in that boot.
//   1. that console and every other one gets a layout layout_ok accepts;
//   2. a console the old rule served gets the SAME start as before, so no start that worked changes.
#include <cstdio>
#include "rebar_pure.h"
#include "navi48_dp4k_pure.h"
static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; if (bad < 40) std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace n48rebar;
static uint64_t oldBase(uint64_t off, uint64_t len) { return (off + len + kMiB - 1) & ~(kMiB - 1); }   // up to 0.1.193
static bool ok(uint64_t off, uint64_t len, uint64_t base, uint64_t bar) {
    uint64_t pt[3] = {};
    return aperture_points(base, bar, bar, pt) && layout_ok(off, len, base, pt, base + kVisAllocOffset, bar);
}
int main() {
    static_assert(kCursorBytes == n48dp4k::kCursorBytes, "one cursor size");
    const uint64_t bar = 1024 * kMiB;                     // the report's BAR0
    CHECK(!ok(0, 1280ull * 1024 * 4, oldBase(0, 1280ull * 1024 * 4), bar));      // the refusal in the report
    CHECK(base_above_console(0, 1280ull * 1024 * 4) == 6 * kMiB);
    CHECK(!ok(0, 1024ull * 768 * 4, oldBase(0, 1024ull * 768 * 4), bar));
    CHECK(base_above_console(0, 1024ull * 768 * 4) == 4 * kMiB);
    CHECK(base_above_console(0, 2560ull * 1080 * 4) == 11 * kMiB);               // the same report's good starts: vram+0xb00000
    CHECK(base_above_console(0, 3840ull * 2160 * 4) == 32 * kMiB);
    unsigned fixed = 0, same = 0;
    const uint64_t bars[] = { 256 * kMiB, 512 * kMiB, 1024 * kMiB, 16384 * kMiB };
    for (uint64_t b : bars) for (uint64_t off = 0; off <= 32 * kMiB; off += 4 * kMiB + 0x1000 * (off / kMiB & 1)) for (uint64_t w = 640; w <= 5120; w += 64) for (uint64_t h = 400; h <= 2880; h += 8) {
        const uint64_t len = w * h * 4, o = oldBase(off, len), n = base_above_console(off, len);
        CHECK(!(n & (kMiB - 1)) && n >= off + len + kCursorBytes && n - (off + len + kCursorBytes) < kMiB);
        if (n + 32 * kMiB > b) continue;                  // chooseVramBase falls back or refuses there, as before
        CHECK(ok(off, len, n, b));
        if (ok(off, len, o, b)) { ++same; CHECK(n == o); } else { ++fixed; CHECK(n == o + kMiB); }
    }
    CHECK(fixed > 0 && same > 100 * 1000);
    std::printf("console base: %d checks, %d failed (%u consoles as before, %u that were refused now start)\n", checks, bad, same, fixed);
    return bad ? 1 : 0;
}
