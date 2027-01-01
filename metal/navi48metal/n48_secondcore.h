// n48_secondcore.h: the queue between X-Plane's drawing thread and the driver's own thread, as plain C (host test: test-secondcore.c).
//
// X-Plane does all of its drawing on one thread, and about 40 % of that thread's time was this driver. With this, a call on an encoder or a command buffer is
// only noted here, with its arguments; a second thread carries the notes out, in the same order, on the real encoders. Nothing is left out and nothing
// is reordered. The rules, all of them in n48_secondcore.inc:
//   * one thread writes (the one that hands in the frames), one reads; a note holds everything it needs, and every object in it is held until its command buffer is committed;
//   * whatever has an answer, or is not known here, waits until every note is carried out, and is then done as before by the thread that asked;
//   * a command buffer that is not noted down (another queue, another thread) waits for the notes before it, when its encoders begin and at its commit;
//   * the thread that hands in a frame waits at the frame's end until it is carried out, as -commit made it wait before.
//
// A note is a head and its arguments, in one piece; where the end of the memory is too near, a head without a function fills the gap.
#ifndef N48_SECONDCORE_H
#define N48_SECONDCORE_H
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#define N48SC2_LINE 128   // bytes that two cores must not write at the same time (two cache lines are fetched together)
typedef struct { const void *fn; uint32_t size, pad; } n48sc2_head;   // size: with the head, a multiple of 16
typedef struct {
    uint8_t *mem; uint64_t cap;                                          // a power of two
    _Alignas(N48SC2_LINE) _Atomic uint64_t given;                        // the reader may go up to here
    _Alignas(N48SC2_LINE) uint64_t w, told, seen; uint32_t open;         // the writer's: the end of the last note, what it gave, how far it knows the reader is; the size of the note being written
    _Alignas(N48SC2_LINE) _Atomic uint64_t done; uint64_t r;             // the reader's: everything before this is carried out
    _Alignas(N48SC2_LINE) char end[N48SC2_LINE];
} n48sc2_queue;
static inline void n48sc2_init(n48sc2_queue *q, void *mem, uint64_t cap) { memset(q, 0, sizeof *q); q->mem = (uint8_t *)mem; q->cap = cap; }
#define N48SC2_MOST(q) ((q)->cap / 4)   // a larger note is refused
static inline uint32_t n48sc2_size(uint64_t args) { return (uint32_t)((sizeof(n48sc2_head) + args + 15u) & ~(uint64_t)15u); }
// ---- the writer ----
// Room for a note: where its arguments go. NULL: the reader has to get on first (to `*until`), or it is larger than N48SC2_MOST (until 0). n48sc2_wrote ends it.
static inline void *n48sc2_write(n48sc2_queue *q, const void *fn, uint64_t args, uint64_t *until) {
    if (args > N48SC2_MOST(q)) { *until = 0; return NULL; }
    const uint32_t n = n48sc2_size(args); const uint64_t at = q->w & (q->cap - 1u), left = q->cap - at, need = left < n ? left + n : n;
    if (q->w + need - q->seen > q->cap) {
        q->seen = atomic_load_explicit(&q->done, memory_order_acquire);
        if (q->w + need - q->seen > q->cap) { *until = q->w + need - q->cap; return NULL; }
    }
    n48sc2_head *h = (n48sc2_head *)(void *)(q->mem + at);
    if (left < n) { h->fn = NULL; h->size = (uint32_t)left; q->w += left; h = (n48sc2_head *)(void *)q->mem; }
    h->fn = fn; h->size = n; q->open = n; return h + 1;
}
static inline void n48sc2_wrote(n48sc2_queue *q) { q->w += q->open; q->open = 0; }
static inline uint64_t n48sc2_untold(const n48sc2_queue *q) { return q->w - q->told; }
static inline uint64_t n48sc2_tell(n48sc2_queue *q) { q->told = q->w; atomic_store_explicit(&q->given, q->w, memory_order_release); return q->w; }
// ---- the reader ----
// The next note before `end` (of n48sc2_given), or NULL. Its arguments stay until n48sc2_done
static inline uint64_t n48sc2_given(const n48sc2_queue *q) { return atomic_load_explicit(&q->given, memory_order_acquire); }
static inline const n48sc2_head *n48sc2_read(n48sc2_queue *q, uint64_t end) {
    while (q->r != end) { const n48sc2_head *h = (const n48sc2_head *)(const void *)(q->mem + (q->r & (q->cap - 1u))); q->r += h->size; if (h->fn) return h; }
    return NULL;
}
static inline void n48sc2_done(n48sc2_queue *q) { atomic_store_explicit(&q->done, q->r, memory_order_release); }
// ---- the objects of a command buffer's notes: each is held once ----
typedef struct { uintptr_t *t; uint32_t cap, n; } n48sc2_held;   // cap: 0 or a power of two
static inline uint32_t n48sc2_hash(uintptr_t k, uint32_t cap) { return (uint32_t)(((uint64_t)k * 0x9E3779B97F4A7C15ull) >> 32) & (cap - 1u); }
// 1: new, the caller holds it; 0: it is there already; -1: no memory, the caller waits for the notes instead of holding it. grow(cap): a cleared table, drop: the old one
static inline int n48sc2_hold(n48sc2_held *h, uintptr_t k, uintptr_t *(*grow)(uint32_t), void (*drop)(uintptr_t *, uint32_t)) {
    uint32_t i = 0;
    if (h->cap) for (i = n48sc2_hash(k, h->cap); h->t[i]; i = (i + 1u) & (h->cap - 1u)) if (h->t[i] == k) return 0;
    if (h->n * 2u >= h->cap) {
        const uint32_t c = h->cap ? h->cap * 2u : 512u; uintptr_t *t = grow(c); if (!t) return -1;
        for (uint32_t j = 0; j < h->cap; j++) if (h->t[j]) { uint32_t m = n48sc2_hash(h->t[j], c); while (t[m]) m = (m + 1u) & (c - 1u); t[m] = h->t[j]; }
        if (h->cap) drop(h->t, h->cap);
        h->t = t; h->cap = c; for (i = n48sc2_hash(k, c); t[i]; ) i = (i + 1u) & (c - 1u);
    }
    h->t[i] = k; h->n++; return 1;
}
#endif
