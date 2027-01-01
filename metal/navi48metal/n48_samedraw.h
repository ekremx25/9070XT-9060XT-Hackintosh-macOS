// n48_samedraw.h: which steps of a draw can be left out because nothing they read has changed, as plain C (host test: test-samedraw.c).
//
// Before a draw the encoder visits every texture its pipeline samples and compares every slot its pipeline reads with the bound set. Most
// draws change one or two slots. The setters note WHICH slots they change; a stage whose own slots are all unchanged since the last draw
// that looked at them needs neither step. Three things are still looked at in every draw, because they can change without a setter:
// the pipeline (its slot list), whether the set is still the bound one, and the layout each texture has at that moment.
//
// Every writer of a slot must note it: n48sd_buf / n48sd_off / n48sd_tex / n48sd_smp, or n48sd_all when it does not know which.
#ifndef N48_SAMEDRAW_H
#define N48_SAMEDRAW_H
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t obj, off, smp; uint64_t tex[2]; } n48sd_chg;   // one bit a slot: another buffer, another offset, another sampler, another texture
static inline void n48sd_buf(n48sd_chg *c, uint32_t i) { c->obj |= 1u << i; c->off |= 1u << i; }
static inline void n48sd_off(n48sd_chg *c, uint32_t i) { c->off |= 1u << i; }
static inline void n48sd_smp(n48sd_chg *c, uint32_t i) { c->smp |= 1u << i; }
static inline void n48sd_tex(n48sd_chg *c, uint32_t i) { c->tex[i >> 6] |= 1ull << (i & 63); }
static inline void n48sd_all(n48sd_chg *c) { memset(c, 0xff, sizeof *c); }
static inline void n48sd_none(n48sd_chg *c) { memset(c, 0, sizeof *c); }

// What one stage of a pipeline reads. simple: only buffers 0..30, sampled textures 0..127 and samplers 0..15, nothing embedded.
#define N48SD_MOVES 8u    // moving slots of a stage (n48_setcache.h)
#define N48SD_TEX   64u   // textures of a stage
typedef struct { uint32_t buf, moving, smp, tail[N48SD_MOVES]; uint64_t tex[2]; uint32_t ntex; uint8_t simple, nmov, mov[N48SD_MOVES]; } n48sd_use;   // tail: the bytes that must follow the offset of mov[i]
static inline void n48sd_use_begin(n48sd_use *u) { memset(u, 0, sizeof *u); u->simple = 1; }
static inline void n48sd_use_buf(n48sd_use *u, uint32_t first, uint32_t n, int moving) {
    if (n > 31u || first > 31u - n || (moving && (n != 1 || u->nmov >= N48SD_MOVES))) { u->simple = 0; return; }
    for (uint32_t i = first; i < first + n; i++) u->buf |= 1u << i;
    if (moving) { u->moving |= 1u << first; u->mov[u->nmov++] = (uint8_t)first; }
}
static inline void n48sd_use_move(n48sd_use *u, uint32_t slot, uint32_t n, uint32_t tail) { n48sd_use_buf(u, slot, n, 1); if (u->simple) u->tail[u->nmov - 1] = tail; }
static inline void n48sd_use_tex(n48sd_use *u, uint32_t first, uint32_t n) {
    if (n > 128u || first > 128u - n || u->ntex + n > N48SD_TEX) { u->simple = 0; return; }
    for (uint32_t i = first; i < first + n; i++) u->tex[i >> 6] |= 1ull << (i & 63);
    u->ntex += n;
}
static inline void n48sd_use_smp(n48sd_use *u, uint32_t first, uint32_t n) {
    if (n > 16u || first > 16u - n) { u->simple = 0; return; }
    for (uint32_t i = first; i < first + n; i++) u->smp |= 1u << i;
}

// The slots this stage reads are the ones it read last time; the offsets of the slots in `free` may differ: those whose offset went with the
// bind then. A moving slot whose offset is in the set counts like any other.
static inline int n48sd_same(const n48sd_chg *c, const n48sd_use *u, uint32_t free) {
    return !((c->obj & u->buf) | (c->off & u->buf & ~free) | (c->smp & u->smp)) && !((c->tex[0] & u->tex[0]) | (c->tex[1] & u->tex[1]));
}
static inline int n48sd_same_tex(const n48sd_chg *c, const n48sd_use *u) { return !((c->tex[0] & u->tex[0]) | (c->tex[1] & u->tex[1])); }

// The textures of a stage after a visit that left every one of them in the layout it needs. live: where the layout is kept (n48_texmemo.h).
// Every texture in a slot is held by the command buffer, so `live` can be read while the slot is unchanged.
// epoch: 0, or a texture of the stage is placed in a heap: then only as long as n48_heap_epoch has this value (n48_heap_memory.inc).
typedef struct { const void *pb; uint32_t n; n48sd_chg chg; uint64_t epoch; struct { const unsigned *live; unsigned want; } t[N48SD_TEX]; } n48sd_texs;
static inline int n48sd_texs_ok(const n48sd_texs *m, const void *pb, const n48sd_use *u) {
    if (!pb || m->pb != pb || !n48sd_same_tex(&m->chg, u)) return 0;
    for (uint32_t i = 0; i < m->n; i++) if (*m->t[i].live != m->t[i].want) return 0;
    return 1;
}
// The set of a stage after a comparison that ended with `set` bound. free: the slots whose offset went with the bind; len: the length of the
// buffer in each moving slot.
typedef struct { const void *pb; uint64_t set; n48sd_chg chg; uint32_t free; uint64_t len[N48SD_MOVES]; } n48sd_sets;
#endif
