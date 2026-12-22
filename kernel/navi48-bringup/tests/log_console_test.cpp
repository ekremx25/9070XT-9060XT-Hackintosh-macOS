// d33: n48log_console_pure.h. The report of 21 Dec 2026: about 1300 lines of start() at 47 ms each; the reference machine at 2.3 ms.
#include "../src/amd/n48log_console_pure.h"
#include <cassert>
#include <cstdio>
using namespace n48console;
static double run(uint32_t &s, int lines, double ms, int *printed = nullptr) {
    double t = 0; int p = 0;
    for (int i = 0; i < lines; ++i) if (print(s)) { t += ms; ++p; s = next(s, uint64_t(ms * 1e6)); } else s = skipped(s);
    if (printed) *printed = p;
    return t / 1e3;
}
int main() {
    uint32_t s = 0; int p = 0;
    assert(run(s, 100000, 2.3, &p) > 0 && p == 100000 && !slow(s));      // a quick console: every line, as before
    s = 0; const double a = run(s, 1300, 47, &p); assert(slow(s) && a < 4 && p < 70);
    s = 0; const double b = run(s, 1300, 107, &p); assert(slow(s) && b < 8);
    assert(run(s, 600, 0.01, &p) < 1 && !slow(s));                         // the desktop is up: back to every line
    s = 0; for (int i = 0; i < 5000; ++i) { assert(print(s)); s = next(s, i % 2 ? 50000000ull : 0ull); }   // single slow lines do not count
    printf("log_console_test: PASS (1300 lines: 47 ms -> %.1f s, 107 ms -> %.1f s)\n", a, b);
}
