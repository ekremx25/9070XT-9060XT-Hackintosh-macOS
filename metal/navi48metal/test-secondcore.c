// test-secondcore.c: host test of n48_secondcore.h. One thread writes notes of random sizes, one reads them: every note arrives once, in order and whole, also where
// the memory wraps and while it is full; a note that is too large is refused; nothing that was not told of is read. The table of held objects holds each one once.
#include "n48_secondcore.h"
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
static uint32_t rnd(uint32_t *s, uint32_t n) { *s = *s * 1103515245u + 12345u; return (*s >> 8) % n; }
static const int A, B; typedef struct { uint64_t cap, count; uint32_t seed; n48sc2_queue q; } Run;
static uint32_t length(uint32_t *s, uint64_t cap) { return rnd(s, 12) ? rnd(s, 96) : rnd(s, (uint32_t)(cap / 4) + 1u); }
static void *reader(void *x) {
    Run *r = x; uint32_t s = r->seed; uint64_t i = 0;
    while (i < r->count) {
        const uint64_t end = n48sc2_given(&r->q); const n48sc2_head *h; if (end == r->q.r) { sched_yield(); continue; }
        while ((h = n48sc2_read(&r->q, end))) {
            const uint32_t n = length(&s, r->cap); assert(h->fn == (i & 1 ? (const void *)&A : (const void *)&B)); assert(h->size == n48sc2_size(n)); assert(((uintptr_t)(h + 1) & 15) == 0);
            const uint8_t *p = (const uint8_t *)(h + 1); for (uint32_t k = 0; k < n; k++) assert(p[k] == (uint8_t)(i * 7 + k)); i++;
        }
        assert(r->q.r == end); n48sc2_done(&r->q);
    }
    return NULL;
}
static uintptr_t *grow(uint32_t c) { return calloc(c, sizeof(uintptr_t)); }
static uintptr_t *fail(uint32_t c) { (void)c; return NULL; }
static void drop(uintptr_t *t, uint32_t c) { (void)c; free(t); }
int main(void) {
    uint64_t waits = 0, total = 0;
    for (int run = 0; run < 24; run++) {
        static Run r; r.cap = run % 3 == 0 ? 4096 : run % 3 == 1 ? 1024 : 65536; r.count = 60000; r.seed = (uint32_t)run + 1; void *mem = NULL; assert(!posix_memalign(&mem, 64, r.cap)); n48sc2_init(&r.q, mem, r.cap);
        uint32_t s = r.seed, t = r.seed + 99; pthread_t th; assert(!pthread_create(&th, NULL, reader, &r));
        for (uint64_t i = 0; i < r.count; i++) {
            const uint32_t n = length(&s, r.cap); uint64_t until = 0; uint8_t *p;
            while (!(p = n48sc2_write(&r.q, i & 1 ? (const void *)&A : (const void *)&B, n, &until))) { assert(until); assert(until <= r.q.w); n48sc2_tell(&r.q); waits++; while (atomic_load(&r.q.done) < until) sched_yield(); }
            for (uint32_t k = 0; k < n; k++) p[k] = (uint8_t)(i * 7 + k);
            n48sc2_wrote(&r.q); if (!rnd(&t, 9)) n48sc2_tell(&r.q);
        }
        n48sc2_tell(&r.q); pthread_join(th, NULL); assert(atomic_load(&r.q.done) == r.q.w); assert(!n48sc2_untold(&r.q)); total += r.count;
        uint64_t until = 7; assert(!n48sc2_write(&r.q, &A, r.cap / 4 + 1, &until) && until == 0); free(mem);
    }
    {   // not told of: not read
        static n48sc2_queue q; static _Alignas(16) uint8_t m[1024]; uint64_t u; n48sc2_init(&q, m, sizeof m); assert(n48sc2_write(&q, &A, 8, &u)); n48sc2_wrote(&q);
        assert(n48sc2_given(&q) == 0 && !n48sc2_read(&q, n48sc2_given(&q))); n48sc2_tell(&q); assert(n48sc2_read(&q, n48sc2_given(&q))); assert(atomic_load(&q.done) == 0); n48sc2_done(&q); assert(atomic_load(&q.done) == q.w);
    }
    for (int run = 0; run < 40; run++) {   // the table against a plain list
        n48sc2_held h = { 0 }; static uint8_t in[20000]; memset(in, 0, sizeof in); uint32_t s = (uint32_t)run, n = 0; const uint32_t kinds = run < 20 ? 300 : 20000;
        for (int i = 0; i < 30000; i++) { const uint32_t k = rnd(&s, kinds); const int w = n48sc2_hold(&h, 0x100000000ull + k * 16ull, grow, drop); assert(w == !in[k]); n += !in[k]; in[k] = 1; }
        assert(h.n == n && h.n * 2 <= h.cap); uint32_t f = 0; for (uint32_t i = 0; i < h.cap; i++) if (h.t[i]) { assert(in[(h.t[i] - 0x100000000ull) / 16]); f++; } assert(f == n); free(h.t);
    }
    { n48sc2_held h = { 0 }; assert(n48sc2_hold(&h, 16, fail, drop) == -1 && !h.n && !h.cap); }
    printf("test-secondcore: ok (%llu notes, %llu waits for room)\n", (unsigned long long)total, (unsigned long long)waits); return 0;
}
