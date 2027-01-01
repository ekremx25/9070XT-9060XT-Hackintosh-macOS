// n48_cbroom.h: finished Vulkan command buffers and the room they have, as plain C (no Vulkan, no Foundation; host test: test-cbroom.c).
// For the applications of n48_lateframes.h only.
//
// RADV gives a command buffer larger memory when its commands or its uploads outgrow it: twice the size, and the largest piece stays for the
// next use. The smaller ones are freed when the command buffer is reset, and freeing GPU memory waits for ALL queued work of the process while
// nothing of it can be submitted. Growing waits too, in the middle of a draw. A command buffer that did not grow is reset in no time.
//
// Nothing tells whether one has grown, so none may grow unnoticed:
//   has    what a command buffer is sure to hold: what a new one starts with, or what n48cr_make (Navi48CommandBuffer.m) has made room for
//   need   the most this use can have taken, counted from what RADV does for a draw, a dispatch and a copy
// need <= has: it did not grow, and is reset at once. Else it is held, and at a moment when the GPU has nothing of this process it is reset and
// room is made for half as much again as the largest use so far. The roomiest one is handed out first, so the ones in use have room.
//
// The count is generous, several times what a draw really takes, so a large frame counts as more than there can be room for although it fits.
// Those are reset at once, until some are seen to have outgrown all the room there is: two within N48CR_AGAIN. From then on uses at least as
// large as the smaller one of these are held, and only those. One alone, while an application loads something, says nothing about its usual
// frames; holding every large one after it had a busy GPU emptied two or three times a second for good.
//
// While the application is ahead of the GPU there is no such moment. n48cr_cap makes one: when some have waited for N48CR_LATE, or there are
// N48CR_MANY, the backlog limit of -commit goes down to nothing over N48CR_DOWN, a little a frame, and is back as soon as none is held.
// The caller holds a lock around every call.
#ifndef N48_CBROOM_H
#define N48_CBROOM_H
#include <stdint.h>
#define N48CR_KEPT 256
#ifndef N48CR_HELD
#define N48CR_HELD 64            // More than these: the next one is reset at once, as before
#endif
#define N48CR_MANY 12
#define N48CR_LATE  1000000000ull
#define N48CR_DOWN   250000000ull
#define N48CR_FLOOR  150000000ull
#define N48CR_REST  3000000000ull // No moment came: the next try is not sooner than this
#define N48CR_APART    6000000ull // Making room takes a millisecond or two with submissions held up: not more often than this
#define N48CR_AGAIN 5000000000ull // A use that outgrew all the room there is counts when another one did so less than this ago
#define N48CR_ROOMY 32            // So many are given room before they are needed, at moments when the GPU is idle anyway
// RADV (Mesa f5cb8ee032a): 16 KiB of uploads, 80 KiB of commands to begin with, and a draw wants 4096 words free. [0] bytes of uploads, [1] words of commands
#define N48CR_RESERVE 4096u
#define N48CR_BYTES0 16384u
#define N48CR_WORDS0 (20480u - 4u - N48CR_RESERVE)
#define N48CR_BYTES1 (4u << 20)                      // the most room that is made
#define N48CR_WORDS1 (262144u - 64u - N48CR_RESERVE) // one piece of commands is never larger than 1 MiB
// What a use can take at most. An upload starts on the next 64 bytes when it would touch fewer lines there.
static inline uint32_t n48cr_upload(uint32_t n) { return n + (n % 64u ? n % 64u - 4u : 0); }
#define N48CR_DRAWBYTES 40u      // the addresses of the sets and the offsets, when they do not fit in registers
#define N48CR_DRAW 96u           // words: descriptor and buffer addresses, dynamic state, the draw itself
#define N48CR_PIPE 700u          // words: another pipeline
#define N48CR_PASS 1500u         // words: a render pass or another encoder with its clears and barriers
#define N48CR_PASSBYTES 1024u
typedef struct { uint64_t cb; uint32_t has[2]; } n48cr_cb;
typedef struct { n48cr_cb ready[N48CR_KEPT], held[N48CR_HELD]; int nr, nh; uint32_t most[2], more, over[2], one[2]; uint64_t when[2]; int wide; } n48cr;   // most: the largest use so far; more: sixteenths added to what is counted, after one has grown unnoticed all the same; over: uses at least this large are held although they had all the room there is, 0: none; one, when: the last use that outgrew all of it; wide: hold every one that counts as larger, as before (n48m-widehold)
static inline n48cr_cb n48cr_new(uint64_t cb) { return (n48cr_cb){ cb, { N48CR_BYTES0, N48CR_WORDS0 } }; }
static inline int n48cr_fits(const n48cr_cb *c, const uint32_t need[2]) { return need[0] <= c->has[0] && need[1] <= c->has[1]; }
static inline int n48cr_used(n48cr *r, const n48cr_cb *c, const uint32_t work[2]) {   // After a use. 1: it may have outgrown some of its memory
    static const uint32_t top[2] = { N48CR_BYTES1, N48CR_WORDS1 }; uint32_t need[2]; int over = 0;
    for (int i = 0; i < 2; i++) {
        const uint64_t w = (uint64_t)work[i] * (16u + r->more) / 16u; need[i] = w < top[i] ? (uint32_t)w : top[i];   // More than there can be room for: the count is generous, so it counts as fitting when it has all there is, until one is missed
        if (w > top[i] && (r->wide || (r->over[i] && work[i] >= r->over[i]))) over = 1;
        if (need[i] > r->most[i]) r->most[i] = need[i];
    }
    return over || !n48cr_fits(c, need);
}
static inline void n48cr_missed(n48cr *r, const uint32_t work[2], uint64_t now) {   // It had grown although it could not: count more from now on, at most three times as much. When it had all the room there is and is the second one, hold those as large as the smaller of the two
    int all = 0;
    for (int i = 0; i < 2; i++) if ((uint64_t)work[i] * (16u + r->more) / 16u > (i ? N48CR_WORDS1 : N48CR_BYTES1)) {
        if (r->one[i] && now - r->when[i] < N48CR_AGAIN) { const uint32_t least = work[i] < r->one[i] ? work[i] : r->one[i]; if (!r->over[i] || least < r->over[i]) r->over[i] = least; }
        r->one[i] = work[i]; r->when[i] = now; all = 1;
    }
    if (!all && r->more < 32u) r->more += 8u;
}
static inline void n48cr_goal(const n48cr *r, uint32_t goal[2]) {   // How much room is made
    const uint64_t b = ((uint64_t)r->most[0] * 3u / 2u + 65535u) / 65536u * 65536u, w = (uint64_t)r->most[1] * 3u / 2u;
    goal[0] = b < 65536u ? 65536u : b > N48CR_BYTES1 ? N48CR_BYTES1 : (uint32_t)b; goal[1] = w < 32768u ? 32768u : w > N48CR_WORDS1 ? N48CR_WORDS1 : (uint32_t)w;
}
// How much has to be recorded so that the last piece has that room, whatever there was before: pieces double, so all of them together are less than twice the last one.
static inline uint32_t n48cr_pieces(uint32_t bytes) { return 2u * (bytes / 65536u) + 1u; }                                              // uploads of 64 KiB
static inline uint32_t n48cr_lines(uint32_t words) { return (2u * (words + N48CR_RESERVE + 64u)) / 255u + 8u; }                     // small updates of 255 words
static inline int n48cr_take(n48cr *r, n48cr_cb *o) {   // The roomiest, the newest of equal ones. 0: none
    int b = -1; uint64_t most = 0;
    for (int i = r->nr - 1; i >= 0; i--) { const uint64_t m = (uint64_t)r->ready[i].has[0] + (uint64_t)r->ready[i].has[1] * 4u; if (m > most) { most = m; b = i; } }
    if (b < 0) return 0;
    *o = r->ready[b]; r->nr--; for (int i = b; i < r->nr; i++) r->ready[i] = r->ready[i + 1];
    return 1;
}
static inline int n48cr_tight(n48cr *r, n48cr_cb *o) {   // One that could not hold the largest use, while fewer than N48CR_ROOMY can. 0: none, or enough of the others
    int k = -1, roomy = 0; for (int i = 0; i < r->nr; i++) if (n48cr_fits(&r->ready[i], r->most)) roomy++; else k = i;
    if (k < 0 || roomy >= N48CR_ROOMY) return 0;
    *o = r->ready[k]; r->nr--; for (int i = k; i < r->nr; i++) r->ready[i] = r->ready[i + 1];
    return 1;
}
static inline int n48cr_give(n48cr *r, n48cr_cb c) { if (r->nr >= N48CR_KEPT) return 0; r->ready[r->nr++] = c; return 1; }   // 0: no room, the caller frees it
static inline int n48cr_hold(n48cr *r, n48cr_cb c) { if (r->nh >= N48CR_HELD) return 0; r->held[r->nh++] = c; return 1; }
static inline int n48cr_oldest(n48cr *r, n48cr_cb *o, int roomy) {   // The held one that waits longest. roomy: only one that needs no more room, which is reset in no time
    int k = 0; if (roomy) while (k < r->nh && !n48cr_fits(&r->held[k], r->most)) k++;
    if (k >= r->nh) return 0;
    *o = r->held[k]; r->nh--; for (int i = k; i < r->nh; i++) r->held[i] = r->held[i + 1];
    return 1;
}
typedef struct { uint64_t begun, rest, tried; } n48cr_pause;
static inline uint64_t n48cr_cap(n48cr_pause *p, uint64_t cap, int held, uint64_t since, uint64_t now, uint32_t *least) {   // The limit just now, and how many buffers may always be queued + 1
    *least = 2;
    if (held <= 0) { p->begun = 0; return cap; }
    if (!p->begun) { if (now < p->rest || (held < N48CR_MANY && (now < since || now - since < N48CR_LATE))) return cap; p->begun = now; p->tried++; }
    const uint64_t e = now > p->begun ? now - p->begun : 0;
    if (e >= N48CR_DOWN + N48CR_FLOOR) { p->begun = 0; p->rest = now + N48CR_REST; return cap; }
    if (e >= N48CR_DOWN) { *least = 1; return 0; }
    return cap - cap / 1000u * (e / (N48CR_DOWN / 1000u));
}
#endif
