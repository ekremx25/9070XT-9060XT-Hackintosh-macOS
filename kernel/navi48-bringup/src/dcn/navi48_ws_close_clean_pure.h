#pragma once
#include <stdint.h>
// When WindowServer goes away every plane is flipped back to its console surface (the boot console of the main display, surface A of the
// others). Those surfaces hold whatever was drawn there last, so a shutdown showed old, wrongly coloured pictures for several seconds
// until the power-off notice blanked the displays. They are now made black BEFORE the flip and a few times after it.
namespace n48wsclean {
constexpr uint32_t kRepeatAtMs[] = { 150u, 400u, 800u, 1500u, 3000u };   // measured from the close
constexpr uint32_t kRepeats = sizeof(kRepeatAtMs) / sizeof(kRepeatAtMs[0]);
constexpr uint64_t kChunk = 1ull << 20;                                  // the stop conditions are read again before every chunk
struct Range { uint64_t off, bytes; };
// A surface inside the CPU-visible window, as an offset; false = it is not (nothing is written).
constexpr bool range_ok(uint64_t mc, uint64_t bytes, uint64_t base, uint64_t window) {
    return mc != 0ull && bytes != 0ull && mc >= base && mc - base <= window && bytes <= window - (mc - base);
}
// A repeat runs only while nobody owns the screens: not once a new WindowServer session is open, not after the shutdown notice
// (the displays are being switched off and the card reset), not while the registers are fenced.
constexpr bool repeat_ok(bool wsActive, bool shuttingDown, bool fenced) { return !wsActive && !shuttingDown && !fenced; }
}
