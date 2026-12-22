/* n48_newsurf.h (Metal 300): the frames drawn into a display surface BEFORE the kernel knows which display it belongs to. Pure: no Objective-C, no Vulkan; host test test-newsurf.c.
 *
 * The kernel learns a surface's display when WindowServer submits its first display transaction, which is after the frame was encoded. A frame of the main monitor may go to its slot tentatively and is decided at its
 * completion; a frame that has another monitor's size takes no slot at all, and nothing showed it afterwards. That did not matter while a display kept drawing, but a still desktop draws each new surface once: after macOS made
 * its surfaces again the monitor would keep an old picture. So such a frame is remembered here (its surface, its place in the frame order) and handed to the catch-up (n48_catchup.h) as soon as the table names its display.
 *   - one entry per surface, the newest frame wins; a full list gives up its oldest;
 *   - a frame is dropped when its display has taken a newer one since, or after two seconds (a surface that is never put on a display, e.g. a working surface).
 * The caller serializes access. */
#ifndef N48_NEWSURF_H
#define N48_NEWSURF_H
#include <stdint.h>
#define N48NS_MAX      8
#define N48NS_STALE_NS 2000000000ull
#define N48NS_FIRST_NS 4000000ull      /* the first look at the table after a frame */
#define N48NS_LAST_NS  64000000ull     /* the pause between two looks doubles up to this */
typedef struct { int valid; uint32_t sid, mask; uint64_t seq, t; } n48ns_ent;
typedef struct { n48ns_ent e[N48NS_MAX]; uint64_t noted, shown, superseded, expired, evicted; } n48ns;
/* Returns the entry the frame went into (the caller keeps its texture there), or -1. */
static inline int n48ns_note(n48ns *l, uint32_t sid, uint32_t mask, uint64_t seq, uint64_t now) {
    if (!l || !sid || !seq) return -1;
    int k = -1;
    for (int i = 0; i < N48NS_MAX; i++) if (l->e[i].valid && l->e[i].sid == sid) { if (l->e[i].seq >= seq) return -1; k = i; break; }
    if (k < 0) for (int i = 0; i < N48NS_MAX; i++) if (!l->e[i].valid) { k = i; break; }
    if (k < 0) { k = 0; for (int i = 1; i < N48NS_MAX; i++) if (l->e[i].seq < l->e[k].seq) k = i; l->evicted++; }
    l->e[k] = (n48ns_ent){ 1, sid, mask, seq, now };
    l->noted++;
    return k;
}
/* The oldest remembered frame that comes after `after` in the frame order, or -1: walked in this order, the newest frame of a display is handed on last. */
static inline int n48ns_next(const n48ns *l, uint64_t after) {
    int k = -1;
    for (int i = 0; i < N48NS_MAX; i++) if (l->e[i].valid && l->e[i].seq > after && (k < 0 || l->e[i].seq < l->e[k].seq)) k = i;
    return k;
}
enum { N48NS_WAIT = 0, N48NS_SHOW = 1, N48NS_DROP = 2 };
/* inst: the display the table names for the surface (-1 = none yet, or ambiguous). taken: the place in the frame order at which that display last took a frame of its own. SHOW and DROP free the entry. */
static inline int n48ns_decide(n48ns *l, int k, int inst, uint64_t taken, uint64_t now) {
    n48ns_ent *e = &l->e[k];
    if (inst >= 0) {
        e->valid = 0;
        if (taken > e->seq) { l->superseded++; return N48NS_DROP; }
        l->shown++;
        return N48NS_SHOW;
    }
    if (now > e->t && now - e->t > N48NS_STALE_NS) { e->valid = 0; l->expired++; return N48NS_DROP; }
    return N48NS_WAIT;
}
static inline uint64_t n48ns_pause(uint64_t last) { return !last ? N48NS_FIRST_NS : last >= N48NS_LAST_NS / 2 ? N48NS_LAST_NS : last * 2; }
#endif
