// Host test of n48_cbroom.h: every command buffer is in one place, the roomiest goes first, room is made a few times and not more, and none grows unnoticed.
#include "n48_cbroom.h"
#include <stdio.h>
#include <string.h>
static int fails;
#define CK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint64_t R = 88172645463325252ull; static uint32_t rnd(uint32_t n) { R ^= R << 13; R ^= R >> 7; R ^= R << 17; return (uint32_t)(R >> 20) % n; }
// The memory of a command buffer in RADV: radv_cmd_buffer_upload_alloc_aligned and _resize_upload_buf, radeon_check_space and radv_amdgpu_cs_grow
typedef struct { uint64_t size, off; int old; } mem;
typedef struct { mem up, ib; } gpu;
static void up(gpu *g, uint64_t n) { mem *m = &g->up; if (!n) return; uint64_t o = m->off; const uint64_t gap = (64 - o % 64) % 64; if (n % 64 > gap) o += gap; if (o + n > m->size) { uint64_t z = 2 * m->size; if (z < 16384) z = 16384; if (z < n) z = n; if (m->size) m->old++; m->size = z; o = 0; } m->off = o + n; }
static void ib(gpu *g, uint64_t need, uint64_t n) { mem *m = &g->ib; if (!m->size) m->size = 81920; const uint64_t max = m->size / 4 - 4; if (max - m->off < need) { uint64_t z = need * 4 + 16; if (z < max * 8) z = max * 8; if (z > 0xfffff) z = 0xfffff; m->size = (z + 255) / 256 * 256; m->old++; m->off = 0; } m->off += n; }
static int freed(gpu *g) { const int n = g->up.old + g->ib.old; g->up.old = g->ib.old = 0; g->up.off = g->ib.off = 0; return n; }
static void make(gpu *g, n48cr_cb *c, const uint32_t goal[2]) {   // as n48cr_make
    if (c->has[0] < goal[0]) for (uint32_t i = n48cr_pieces(goal[0]); i; i--) { up(g, 65536); ib(g, 300, 220); }
    if (c->has[1] < goal[1]) for (uint32_t i = n48cr_lines(goal[1]); i; i--) ib(g, 259, 259);
    (void)freed(g); for (int i = 0; i < 2; i++) if (c->has[i] < goal[i]) c->has[i] = goal[i];
}
static uint64_t room(const gpu *g, int i) { return i ? g->ib.size / 4 - 4 - N48CR_RESERVE : g->up.size; }
static gpu G[4096]; static unsigned char at[4096]; static n48cr C;   // at: 1 ready, 2 held, 3 on the GPU
static const struct { uint32_t dyn, vb, dw; } PASS[7] = { { 2, 1, 34 }, { 3, 2, 40 }, { 5, 3, 52 }, { 7, 5, 66 }, { 6, 2, 58 }, { 8, 7, 74 }, { 2, 2, 38 } };
static uint64_t missed, held, uses, made, full, roomy, tight;
// Seven command buffers a frame, one of them large, 20 on the GPU. Passes change their place, the scene gets heavier twice. idle: a moment without queued work every so many uses, 0: only when many wait
static void fly(int steps, int idle, uint32_t under) {
    memset(&C, 0, sizeof C); memset(G, 0, sizeof G); memset(at, 0, sizeof at); missed = held = uses = made = full = roomy = tight = 0; static n48cr_cb fc[64]; static uint32_t fw[64][2]; int nf = 0;
    for (int step = 0; step < steps; step++) {
        n48cr_cb c; if (!n48cr_take(&C, &c)) { CK(made < 4095, "too many made"); if (made >= 4095) return; c = n48cr_new(++made); } CK(at[c.cb] != 2 && at[c.cb] != 3, "%llu given out in state %d", (unsigned long long)c.cb, at[c.cb]); at[c.cb] = 3; uses++;
        const double scene = step < steps / 3 ? 1.0 : step < steps * 2 / 3 ? 1.4 : 1.8; const int p = step % 7 == 3 ? 3 + (step / 630) % 3 : (step + step / 280) % 7; const uint32_t draws = (uint32_t)((step % 7 == 3 ? 1500 : 40 + rnd(300)) * scene * (0.95 + rnd(100) / 1000.0));
        gpu *g = &G[c.cb]; ib(g, 2000, 900); for (uint32_t d = 0; d < draws; d++) { if (d % 19 == 0) ib(g, 600, 260); up(g, 16 * PASS[p].dyn); if (rnd(4)) up(g, 16 * PASS[p].vb); ib(g, 4096, PASS[p].dw); }
        fc[nf] = c; fw[nf][0] = (N48CR_PASSBYTES + draws * (n48cr_upload(16 * PASS[p].dyn) + n48cr_upload(16 * PASS[p].vb) + N48CR_DRAWBYTES)) / under; fw[nf][1] = (N48CR_PASS + draws * N48CR_DRAW + (draws / 19 + 1) * N48CR_PIPE) / under; nf++;
        if (nf >= 20) { n48cr_cb f = fc[0]; const uint32_t w[2] = { fw[0][0], fw[0][1] }; nf--; memmove(fc, fc + 1, sizeof fc[0] * (size_t)nf); memmove(fw, fw + 1, sizeof fw[0] * (size_t)nf);
            const int late = n48cr_used(&C, &f, w); if (late && n48cr_hold(&C, f)) { held++; at[f.cb] = 2; }
            else { const int n = freed(&G[f.cb]); if (n && late) full++; else if (n) { missed++; n48cr_missed(&C, w, (uint64_t)step * 2500000u); } CK(n48cr_give(&C, f), "give"); at[f.cb] = 1; } }
        if (idle ? step % idle == 0 : C.nh >= N48CR_MANY) { n48cr_cb f; uint32_t goal[2]; int n = idle ? 1 : N48CR_HELD;
            while (n-- && n48cr_oldest(&C, &f, 0)) { n48cr_goal(&C, goal); (void)freed(&G[f.cb]); make(&G[f.cb], &f, goal); roomy++; for (int i = 0; i < 2; i++) CK(room(&G[f.cb], i) >= f.has[i], "room %d: %llu of %u", i, (unsigned long long)room(&G[f.cb], i), f.has[i]); at[f.cb] = 1; CK(n48cr_give(&C, f), "give back"); }
            if (idle && n >= 0 && n48cr_tight(&C, &f)) { n48cr_goal(&C, goal); make(&G[f.cb], &f, goal); tight++; CK(n48cr_give(&C, f), "give back"); } }
    }
    printf("uses %llu, made %llu, held %llu, given room %llu and before it was needed %llu, no place to hold it %llu, grown unnoticed %llu\n", (unsigned long long)uses, (unsigned long long)made, (unsigned long long)held, (unsigned long long)roomy, (unsigned long long)tight, (unsigned long long)full, (unsigned long long)missed);
}
// Frames whose largest command buffer counts as more than there can be room for, 52 a second. draws: those that fit all the same; every so many frames one with heavy draws, that really outgrows it. -> how many of the light ones were held
typedef struct { uint64_t light, heavy, heldLight, heldHeavy, missed; } seen;
static seen large(int frames, uint32_t draws, uint32_t heavy, int every, int from, int upto, int wide) {
    memset(&C, 0, sizeof C); memset(G, 0, sizeof G); memset(at, 0, sizeof at); C.wide = wide; seen s = { 0 }; uint64_t n = 0;
    for (int f = 0; f < frames; f++) {
        n48cr_cb c; if (!n48cr_take(&C, &c)) { c = n48cr_new(++n); c.has[0] = N48CR_BYTES1; c.has[1] = N48CR_WORDS1; G[n].ib.size = 0xfffff / 256 * 256 + 256; G[n].up.size = N48CR_BYTES1; }   // room was made before
        CK(n < 4095, "too many made"); const int hv = f >= from && f < upto && every && (f - from) % every == 0; const uint32_t d = (hv ? heavy : draws) + rnd(200); gpu *g = &G[c.cb]; ib(g, 2000, 900); for (uint32_t i = 0; i < d; i++) { if (i % 19 == 0) ib(g, 600, 260); ib(g, 4096, 50); }
        const uint32_t w[2] = { 100 * d, N48CR_PASS + d * N48CR_DRAW + (d / 19 + 1) * N48CR_PIPE }; CK(w[1] > N48CR_WORDS1, "it counts as too large: %u", w[1]); if (hv) s.heavy++; else s.light++;
        const int late = n48cr_used(&C, &c, w), old = freed(g); CK(hv ? old : !old, "%s one of %u draws %s", hv ? "a heavy" : "a light", d, old ? "outgrew it" : "fitted");
        if (late) { if (hv) s.heldHeavy++; else s.heldLight++; } else if (old) { s.missed++; n48cr_missed(&C, w, (uint64_t)f * 19230769u); }
        CK(n48cr_give(&C, c), "give");
    }
    printf("large: light %llu, held %llu | heavy %llu, held %llu, missed %llu%s\n", (unsigned long long)s.light, (unsigned long long)s.heldLight, (unsigned long long)s.heavy, (unsigned long long)s.heldHeavy, (unsigned long long)s.missed, wide ? " (as before)" : ""); return s;
}
int main(void) {
    { n48cr r; memset(&r, 0, sizeof r); n48cr_cb c = n48cr_new(7); uint32_t w[2] = { N48CR_BYTES0, N48CR_WORDS0 }, goal[2]; CK(!n48cr_used(&r, &c, w), "what a new one holds"); w[0]++; CK(n48cr_used(&r, &c, w), "one byte more"); w[0]--; w[1]++; CK(n48cr_used(&r, &c, w), "one word more");
      w[0] = 200000; n48cr_used(&r, &c, w); n48cr_goal(&r, goal); CK(goal[0] == 327680 && goal[1] >= r.most[1], "goal %u %u", goal[0], goal[1]); w[0] = w[1] = 4000000000u; CK(n48cr_used(&r, &c, w), "huge"); n48cr_goal(&r, goal); CK(goal[0] == N48CR_BYTES1 && goal[1] == N48CR_WORDS1, "the most there is"); c.has[0] = goal[0]; c.has[1] = goal[1]; CK(!n48cr_used(&r, &c, w), "huge ones are not held for ever");
      memset(&r, 0, sizeof r); c = n48cr_new(7); w[0] = N48CR_BYTES0; w[1] = 100; n48cr_missed(&r, w, 1); CK(n48cr_used(&r, &c, w), "counts more after a miss"); for (int i = 0; i < 9; i++) n48cr_missed(&r, w, 1); CK(r.more == 32 && !r.over[0] && !r.over[1], "at most three times");
      memset(&r, 0, sizeof r); c.has[0] = N48CR_BYTES1; c.has[1] = N48CR_WORDS1; w[0] = 100; w[1] = N48CR_WORDS1 + 1; CK(!n48cr_used(&r, &c, w), "all there is"); const uint64_t t = 9000000000ull; const uint32_t top = N48CR_WORDS1; w[1] = top + 900; n48cr_missed(&r, w, t); CK(!r.over[1] && !r.more && !n48cr_used(&r, &c, w), "one alone changes nothing");
      n48cr_missed(&r, w, t + N48CR_AGAIN); CK(!r.over[1] && !n48cr_used(&r, &c, w), "nor two far apart"); w[1] = top + 500; n48cr_missed(&r, w, t + 2 * N48CR_AGAIN - 1); CK(r.over[1] == top + 500 && !r.over[0] && !r.more && n48cr_used(&r, &c, w), "two close together: held from the smaller one on, %u", r.over[1]);
      w[1]--; CK(!n48cr_used(&r, &c, w), "smaller ones are not"); w[1] = top + 700; CK(n48cr_used(&r, &c, w), "larger ones are"); w[1] = top + 100; n48cr_missed(&r, w, t + 9 * N48CR_AGAIN); CK(r.over[1] == top + 500, "again one alone"); w[1] = top + 200; n48cr_missed(&r, w, t + 9 * N48CR_AGAIN + 5); CK(r.over[1] == top + 100, "it goes down, %u", r.over[1]);
      w[1] = top + 1; CK(!n48cr_used(&r, &c, w), "below it"); r.wide = 1; CK(n48cr_used(&r, &c, w), "as before: every one that counts as larger"); w[1]--; CK(!n48cr_used(&r, &c, w), "that still fits"); }
    for (uint32_t n = 4; n <= 1024; n += 4) for (uint32_t o = 0; o < 256; o += 4) { gpu g = { { 1 << 20, o, 0 }, { 0, 0, 0 } }; up(&g, n); CK(g.up.off - o <= n48cr_upload(n), "%u bytes at %u take %llu", n, o, (unsigned long long)(g.up.off - o)); }
    // Room is made whatever there was before
    for (int i = 0; i < 4000; i++) { gpu g = { { 0 }, { 0 } }; for (int k = (int)rnd(4); k; k--) { for (uint32_t d = rnd(3000); d; d--) { up(&g, 16 + 16 * rnd(8)); ib(&g, 4096, 30 + rnd(70)); } if (!rnd(3)) up(&g, 4 * (1 + rnd(16384))); (void)freed(&g); }
      n48cr_cb c = n48cr_new(1); const uint32_t goal[2] = { 65536u * (1 + rnd(N48CR_BYTES1 / 65536u)), 32768u + rnd(N48CR_WORDS1 - 32768u + 1) }; make(&g, &c, goal); for (int k = 0; k < 2; k++) CK(room(&g, k) >= goal[k], "room %d: %llu of %u", k, (unsigned long long)room(&g, k), goal[k]);
      for (uint32_t b = 0; b + 256 <= goal[0]; b += 256) up(&g, 256); for (uint32_t b = 0; b + 90 <= goal[1]; b += 90) ib(&g, 4096, 90); CK(!freed(&g), "it holds what it has"); if (fails > 5) break; }
    { memset(&C, 0, sizeof C); n48cr_cb o; CK(!n48cr_take(&C, &o) && !n48cr_oldest(&C, &o, 0) && !n48cr_tight(&C, &o), "empty"); for (uint64_t i = 1; i <= N48CR_KEPT; i++) { n48cr_cb c = n48cr_new(i); if (i == 9) c.has[0] = 90000; CK(n48cr_give(&C, c), "give"); } CK(!n48cr_give(&C, n48cr_new(1)), "full");
      CK(n48cr_take(&C, &o) && o.cb == 9, "the roomiest, not %llu", (unsigned long long)o.cb); CK(n48cr_take(&C, &o) && o.cb == N48CR_KEPT, "the newest of equals, not %llu", (unsigned long long)o.cb); CK(!n48cr_tight(&C, &o), "nothing larger was used"); C.most[0] = 50000; CK(n48cr_tight(&C, &o) && C.nr == N48CR_KEPT - 3, "one without room");
      for (int i = 0; i < N48CR_ROOMY; i++) C.ready[i * 3].has[0] = 60000; CK(!n48cr_tight(&C, &o), "enough of them"); C.ready[0].has[0] = 100; CK(n48cr_tight(&C, &o), "one short");
      for (uint64_t i = 1; i <= N48CR_HELD; i++) CK(n48cr_hold(&C, n48cr_new(i)), "hold"); CK(!n48cr_hold(&C, n48cr_new(1)), "held is full"); CK(!n48cr_oldest(&C, &o, 1), "none has the room"); C.held[5].has[0] = 60000; CK(n48cr_oldest(&C, &o, 1) && o.cb == 6 && C.nh == N48CR_HELD - 1 && C.held[5].cb == 7, "the one that has it"); for (int i = C.nh++; i > 5; i--) C.held[i] = C.held[i - 1]; C.held[5] = n48cr_new(6); for (uint64_t i = 1; i <= N48CR_HELD; i++) CK(n48cr_oldest(&C, &o, 0) && o.cb == i, "oldest first"); }
    fly(60000, 0, 1); CK(!missed && !full, "missed %llu, no place %llu", (unsigned long long)missed, (unsigned long long)full); CK(held < 200 && made < 80, "held %llu, made %llu", (unsigned long long)held, (unsigned long long)made);
    fly(60000, 4, 1); CK(!missed && !full, "missed %llu, no place %llu", (unsigned long long)missed, (unsigned long long)full); CK(held < 200 && tight <= 200 && made < 80, "held %llu, before %llu, made %llu", (unsigned long long)held, (unsigned long long)tight, (unsigned long long)made);
    fly(60000, 0, 4); CK(missed && missed < 60, "counted much too little: it is noticed, and stops: %llu", (unsigned long long)missed);
    { seen s = large(6000, 3300, 6000, 1, 100, 101, 0); CK(!s.heldLight && s.missed == 1, "one while loading"); s = large(6000, 3300, 6000, 1, 100, 101, 1); CK(s.heldLight == s.light, "as before: all of them");
      s = large(6000, 3300, 6000, 1, 100, 160, 0); CK(!s.heldLight && s.missed >= 2 && s.missed < 12 && s.heldHeavy + s.missed == s.heavy, "a second of them"); s = large(6000, 3300, 6000, 400, 0, 6000, 0); CK(!s.heldLight && !s.heldHeavy && s.missed == s.heavy, "one in eight seconds");
      s = large(6000, 3300, 5000, 1, 0, 6000, 0); CK(s.missed < 25 && s.heldHeavy + s.missed == s.heavy, "every frame: it is noticed, and stops: %llu", (unsigned long long)s.missed); s = large(6000, 3300, 5000, 7, 0, 6000, 0); CK(!s.heldLight && s.missed < 25, "one in seven: %llu", (unsigned long long)s.missed); }
    // The limit: whole without held ones, down to nothing in a quarter of a second, back at once, and no second try within N48CR_REST when it did not help
    { n48cr_pause p = { 0 }; uint32_t l; const uint64_t cap = 30000000, s = 5000000000ull; CK(n48cr_cap(&p, cap, 0, s, s, &l) == cap && l == 2, "nothing held"); CK(n48cr_cap(&p, cap, 3, s, s + N48CR_LATE - 1, &l) == cap, "not yet");
      const uint64_t b = s + N48CR_LATE; uint64_t was = cap + 1; for (uint64_t t = 0; t < N48CR_DOWN; t += 1000000) { const uint64_t c = n48cr_cap(&p, cap, 3, s, b + t, &l); CK(c <= was && l == 2 && was - c <= 200000 + (t == 0), "a step of %llu", (unsigned long long)(was - c)); was = c; }
      CK(n48cr_cap(&p, cap, 3, s, b + N48CR_DOWN, &l) == 0 && l == 1, "the floor"); CK(n48cr_cap(&p, cap, 0, s, b + N48CR_DOWN + 1, &l) == cap && l == 2, "none left");
      CK(n48cr_cap(&p, cap, N48CR_MANY, b, b + 1, &l) == cap && p.begun, "many: at once"); CK(n48cr_cap(&p, cap, 3, s, b + 1 + N48CR_DOWN + N48CR_FLOOR, &l) == cap && !p.begun, "given up"); CK(n48cr_cap(&p, cap, 40, s, b + N48CR_REST, &l) == cap && !p.begun, "rest"); CK(n48cr_cap(&p, cap, 3, s, b + 1 + N48CR_DOWN + N48CR_FLOOR + N48CR_REST, &l) == cap && p.begun, "the next try"); }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails); return fails != 0;
}
