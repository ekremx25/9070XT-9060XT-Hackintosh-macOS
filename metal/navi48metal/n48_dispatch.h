#ifndef N48_DISPATCH_H
#define N48_DISPATCH_H
#include <stdint.h>

// All counts come from a Metal setBytes snapshot, never from a CPU read of a
// GPU-written buffer. The packed 16-bit path handles two triangles per unit.
static inline uint32_t n48_index_units(uint32_t count, uint32_t threads, uint32_t width,
                                       uint64_t srcRemaining, uint64_t dstRemaining) {
    if ((width != 2 && width != 4) || !count || count % (12 / width) || threads != count / 3) return 0;
    uint64_t bytes = (uint64_t)count * width;
    return bytes <= srcRemaining && bytes <= dstRemaining ? (uint32_t)(bytes / 12) : 0;
}

// Only for the guarded 64x1x1 kernel. Zero sends the dispatch to the general planner.
static inline uint32_t n48_index_groups(uint64_t threads, uint32_t limit) {
    if (!threads || threads > UINT32_MAX) return 0;
    uint32_t n = (uint32_t)((threads + 63) / 64);
    return n <= limit ? n : 0;
}
// VK_WHOLE_SIZE covers exactly [offset, length). Vulkan alignments are powers of two.
static inline int n48_index_span(uint64_t offset, uint64_t length, uint64_t align, uint64_t limit) {
    return offset < length && length - offset <= limit && !(offset & (align - 1));
}

typedef struct { uint32_t local[3], groups[3], tbase[3], gbase[3]; } N48Region;
// KernelDispatchPlan::new (metal2vulkan src/reflect/mod.rs): a dispatchThreads grid becomes <= 8 rectangular regions (full groups + boundary tails).
static inline int n48_plan(const uint32_t threads[3], const uint32_t nom[3], N48Region *out) {
    int n = 0;
    // GLD's fixIndexBuffer dispatches are 1-D. A single division gives both regions,
    // ordered exactly like masks 0 and 1 in the general plan, including partial groups.
    if (threads[1] == 1 && threads[2] == 1 && nom[1] == 1 && nom[2] == 1) {
        const uint32_t full = threads[0] / nom[0], tail = threads[0] % nom[0];
        if (full) out[n++] = (N48Region){ {nom[0],1,1}, {full,1,1}, {0}, {0} };
        if (tail) out[n++] = (N48Region){ {tail,1,1}, {1,1,1}, {threads[0] - tail,0,0}, {full,0,0} };
        return n;
    }
    for (int mask = 0; mask < 8; mask++) {
        N48Region r = { { nom[0], nom[1], nom[2] }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } }; int nonempty = 1;
        for (int d = 0; d < 3; d++) {
            uint32_t full = threads[d] / nom[d], tail = threads[d] % nom[d];
            if (!(mask & (1 << d))) r.groups[d] = full;
            else if (tail == 0) nonempty = 0;
            else { r.local[d] = tail; r.groups[d] = 1; r.tbase[d] = full * nom[d]; r.gbase[d] = full; }
            nonempty = nonempty && r.groups[d] != 0;
        }
        if (nonempty) out[n++] = r;
    }
    return n;
}

#endif
