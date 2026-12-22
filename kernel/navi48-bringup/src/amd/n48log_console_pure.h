// n48log_console_pure.h - d33: does a log line go to the boot console? Pure (host test: tests/log_console_test.cpp).
// With -v every IOLog line is drawn on the firmware framebuffer before the call returns. One word of state: bits 0..15 = the score
// (lines of kSlowNs or more, one off for each quicker one), bits 16..31 = lines left out since the last printed one. At kSlowLines the
// console counts as slow: one line in kProbe is still printed and timed; a quick one (the desktop is up) ends it. A lost update between
// two CPUs costs one count.
#ifndef N48LOG_CONSOLE_PURE_H
#define N48LOG_CONSOLE_PURE_H
#include <stdint.h>
namespace n48console {
constexpr uint64_t kSlowNs = 10000000ull;
constexpr uint32_t kSlowLines = 64u, kProbe = 256u;
constexpr uint32_t score(uint32_t s) { return s & 0xffffu; }
constexpr bool slow(uint32_t s) { return score(s) >= kSlowLines; }
constexpr bool print(uint32_t s) { return !slow(s) || (s >> 16) + 1u >= kProbe; }
constexpr uint32_t skipped(uint32_t s) { return s + 0x10000u; }
constexpr uint32_t next(uint32_t s, uint64_t ns) {
    return ns >= kSlowNs ? (slow(s) ? kSlowLines : score(s) + 1u) : (slow(s) || score(s) == 0u ? 0u : score(s) - 1u);
}
}
#endif
