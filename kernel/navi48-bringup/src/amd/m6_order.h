#pragma once
#include <stdint.h>

// Issue #29, haxnz-commits. Only the two auxiliary displays may arrive out of order.
namespace n48order {
inline bool eligible(bool n44, uint32_t device, uint32_t vendor, uint32_t board, bool manual) {
    return n44 && device == 0x7590 && (manual || (vendor == 0x1849 && board == 0x5407));
}
inline bool reversed(uint32_t first, uint32_t count, const uint32_t *ids) {
    return first == 2 && count == 3 && ids[0] == 0 && ids[1] == 1 && ids[2] == 2;
}
inline uint32_t route(bool reverse, uint32_t id) {
    return reverse && (id == 1 || id == 2) ? 3u-id : id;
}
// Three displays: the endpoint list macOS is given (AGDC 0x980) names the displays by position, and macOS takes a display's position as the index of its
// display pipe (IOAccelIndex). With two displays the fixed list (main, B, A) and the pipes always agree; with three they do not when A's framebuffer came first,
// and the two auxiliary desktops cross (RX 9070 XT, 22 Dec 2026: pipes 0,1,2, list 0,2,1). NVRAM navi48-m6order chooses what is done about it:
enum Mode : uint32_t { kPipes = 0, kFixed = 1, kCross = 2 };      // the list follows the pipes (default) / the old fixed list / the fixed list with the two auxiliary pipes exchanged
constexpr uint32_t mode(uint32_t nvram) { return nvram == 1u ? kFixed : nvram == 2u ? kCross : kPipes; }
// pipes[i] = the instance of display pipe i. Anything but the main display first and then both auxiliary ones once is not an order to follow.
constexpr bool valid(const uint32_t *pipes, uint32_t n) { return n == 3u && pipes[0] == 0u && ((pipes[1] == 1u && pipes[2] == 2u) || (pipes[1] == 2u && pipes[2] == 1u)); }
// list[0..count) = the fixed list on entry. true = it now follows the pipes. Two displays or an unreadable order: untouched.
inline bool follow(uint32_t m, const uint32_t *pipes, uint32_t n, uint32_t *list, uint32_t count) {
    if (m != kPipes || count != 3u || !valid(pipes, n)) return false;
    for (uint32_t i = 0; i < 3u; ++i) list[i] = pipes[i];
    return true;
}
// kCross: exchanged only where the fixed list (0,2,1) and the pipes disagree.
constexpr bool crossed(uint32_t m, const uint32_t *pipes, uint32_t n) { return m == kCross && valid(pipes, n) && pipes[1] == 1u; }
}
