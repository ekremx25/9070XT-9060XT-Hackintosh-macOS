// n48_even.h: when an application that runs ahead of the GPU waits, as plain C (host test: test-even.c). For the applications of n48_lateframes.h only.
//
// The backlog limit of -commit counts command buffers. A frame of X-Plane is six or seven of them, one long and the others short, so the limit
// is reached at another place in every frame, often not at all in three or four frames and then twice in one. X-Plane moves its world by the time
// since the frame before: 13, 13, 13, 43 ms. The picture jerks although the GPU finishes a frame every 16.6 ms.
//
// Here it waits once a frame and always at the same place: after the command buffer that ends the frame, until the frame before it has left the
// GPU. Its frames then follow the GPU's, which are even, and at most one of them is queued. (Two queued frames were as even in X-Plane and no
// faster, and the picture was a frame older.) An application that is slower than the GPU never waits here.
// An instrument in a window of its own ends with the same pass: only the largest window ends a frame.
// The caller holds a lock around every call.
#ifndef N48_EVEN_H
#define N48_EVEN_H
#include <stdint.h>
#define N48EV_STALE 250000000ull   // no frame has ended for this long (menus, loading): the limit counts command buffers as before
typedef struct { uint64_t made, done, last; uint32_t area; } n48ev;   // frames handed over, the newest one that is finished, when the last one was handed over, the pixels of the window that ends a frame
static inline void n48ev_done(n48ev *e, uint64_t frame) { if (frame > e->done) e->done = frame; }   // also when it failed: nothing may wait for it
static inline int n48ev_steady(const n48ev *e, uint64_t now) { return e->made && (now <= e->last || now - e->last < N48EV_STALE); }
static inline uint64_t n48ev_made(n48ev *e, uint64_t now, uint32_t area) {   // -> its number, for n48ev_done; 0: a smaller window, it ends nothing
    if (area < e->area && n48ev_steady(e, now)) return 0;   // a window made smaller counts again as soon as no larger one has ended a frame for a while
    e->area = area; e->last = now; return ++e->made;
}
static inline int n48ev_early(const n48ev *e, uint64_t frame) { return frame > 1 && e->done < frame - 1; }   // 1: wait
#endif
