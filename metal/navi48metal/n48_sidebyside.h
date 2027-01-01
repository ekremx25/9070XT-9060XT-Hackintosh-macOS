// n48_sidebyside.h: which waits a compute encoder needs between its dispatches, as plain C (no Vulkan, no Foundation; host test: test-sidebyside.c).
//
// Metal has two kinds of compute encoders. In a serial one every dispatch sees what the dispatches before it wrote: n48_computehazard.h finds out
// where that takes a barrier. In a concurrent one (MTLDispatchTypeConcurrent) the dispatches may run side by side, and the application says with
// -memoryBarrierWithScope: and -memoryBarrierWithResources:count: where one has to wait for those before it. Treated as serial, hundreds of
// small dispatches that write different places of one buffer run one after the other.
//
// In a concurrent encoder, while it is on:
//   before a dispatch            nothing, whatever the tracker found
//   the application's barrier    a compute barrier, or nothing when no dispatch was recorded since the last one
// The driver's own copies, changes of layout, dispatches it cannot track and the end of the encoder keep the full barriers they have.
#ifndef N48_SIDEBYSIDE_H
#define N48_SIDEBYSIDE_H
#include <stdbool.h>
#include <stdint.h>
typedef enum { N48SB_NOTHING = 0, N48SB_COMPUTE = 1, N48SB_FULL = 2 } n48sb_wait;
typedef struct {
    bool on;      // a concurrent encoder, and the switch is on
    bool since;   // a dispatch was recorded since the last barrier
    uint32_t dispatches, waits, left, asked, idle;   // barriers before a dispatch: recorded, left out; the application's: all, those with nothing to wait for
} n48sb_state;
static inline void n48sb_begin(n48sb_state *s, bool concurrent, bool enabled) { *s = (n48sb_state){ .on = concurrent && enabled }; }
// A dispatch follows; hazard: the tracker wants a barrier before it
static inline n48sb_wait n48sb_dispatch(n48sb_state *s, bool hazard) {
    s->dispatches++; s->since = true;
    if (!hazard) return N48SB_NOTHING;
    if (s->on) { s->left++; return N48SB_NOTHING; }
    s->waits++; return N48SB_COMPUTE;
}
// The application's own barrier
static inline n48sb_wait n48sb_ask(n48sb_state *s) {
    s->asked++; if (!s->on) { s->since = false; return N48SB_FULL; }
    if (!s->since) { s->idle++; return N48SB_NOTHING; }
    s->since = false; return N48SB_COMPUTE;
}
static inline void n48sb_flushed(n48sb_state *s) { s->since = false; }   // a full barrier was recorded for another reason
#endif
