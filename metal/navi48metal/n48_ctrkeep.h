// n48_ctrkeep.h: the reserve of timestamp query pools, as plain C (no Vulkan, no Foundation; host test: test-ctrkeep.c).
//
// Every command buffer uses one pool while an application samples counters. A pool that comes back is kept for the next one. With a limit of
// N48CK_PLAIN the reserve is too small once more command buffers than that are on their way: when they finish, the rest is destroyed, and that
// waits for ALL queued work of the process while nothing can be submitted; when the queue grows again, new pools are made, and mapping one
// waits for the calls of the process that wait for the GPU just then (IOUserClient's default locking: a mapping needs every call to be over).
//
// With keep set, pools stay, up to N48CK_MOST. N48CK_STOCK are made ahead, and later so many that N48CK_MORE are left over at the highest number
// ever in use; n48ck_short says whether one is missing, and the caller makes it at a moment when nothing waits for the GPU.
// The caller holds one lock around every call.
#ifndef N48_CTRKEEP_H
#define N48_CTRKEEP_H
#include <stdint.h>
#define N48CK_PLAIN 32
#define N48CK_STOCK 256
#define N48CK_MORE  16
#define N48CK_MOST  512
typedef struct { uint64_t v[N48CK_MOST]; int n, used, top, keep; } n48ck;   // v: n spare ones; used: in use now; top: the most in use at one time
static inline void n48ck_out(n48ck *k) { if (++k->used > k->top) k->top = k->used; }   // one more in use: taken, or made for the caller
static inline uint64_t n48ck_take(n48ck *k) { if (!k->n) return 0; n48ck_out(k); return k->v[--k->n]; }   // 0: none is spare, the caller makes one and calls n48ck_out
static inline int n48ck_add(n48ck *k, uint64_t p) { if (k->n >= (k->keep ? N48CK_MOST : N48CK_PLAIN)) return 0; k->v[k->n++] = p; return 1; }   // 0: no room, the caller destroys it
static inline int n48ck_give(n48ck *k, uint64_t p) { k->used--; return n48ck_add(k, p); }
static inline int n48ck_short(const n48ck *k) {
    int want = k->top + N48CK_MORE; if (want < N48CK_STOCK) want = N48CK_STOCK; if (want > N48CK_MOST) want = N48CK_MOST;
    return k->keep && k->n + k->used < want;
}
#endif
