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
}
