// Host test of n48_samedraw.h: random setters and draws against a full comparison of every slot.
#include "n48_samedraw.h"
#include <stdio.h>
#include <stdlib.h>
static uint32_t rs = 7; static uint32_t rnd(uint32_t n) { rs = rs * 1664525u + 1013904223u; return (rs >> 8) % n; }
typedef struct { uint32_t b[31], o[31], s[16], t[128]; } St;
typedef struct { n48sd_use u; uint32_t bf, bn, m[3], nm, tf, tn, sf, sn; } Pipe;   // m: moving slots
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static int same(const Pipe *p, const St *a, const St *b, uint32_t free) {   // free: the slots whose offset does not matter
    for (uint32_t i = p->bf; i < p->bf + p->bn; i++) if (a->b[i] != b->b[i] || a->o[i] != b->o[i]) return 0;
    for (uint32_t k = 0; k < p->nm; k++) if (a->b[p->m[k]] != b->b[p->m[k]] || (!(free >> p->m[k] & 1) && a->o[p->m[k]] != b->o[p->m[k]])) return 0;
    for (uint32_t i = p->tf; i < p->tf + p->tn; i++) if (a->t[i] != b->t[i]) return 0;
    for (uint32_t i = p->sf; i < p->sf + p->sn; i++) if (a->s[i] != b->s[i]) return 0;
    return 1;
}
int main(void) {
    n48sd_use u; n48sd_use_begin(&u); n48sd_use_buf(&u, 30, 1, 0); n48sd_use_tex(&u, 127, 1); n48sd_use_smp(&u, 15, 1); CHECK(u.simple && u.buf == 1u << 30 && u.tex[1] == 1ull << 63 && u.smp == 1u << 15);
    n48sd_use_begin(&u); n48sd_use_buf(&u, 30, 2, 0); CHECK(!u.simple); n48sd_use_begin(&u); n48sd_use_buf(&u, 640, 1, 0); CHECK(!u.simple); n48sd_use_begin(&u); n48sd_use_tex(&u, 100, 29); CHECK(!u.simple);
    n48sd_use_begin(&u); n48sd_use_tex(&u, 0xfffffff0u, 1); CHECK(!u.simple); n48sd_use_begin(&u); n48sd_use_smp(&u, 16, 1); CHECK(!u.simple); n48sd_use_begin(&u); n48sd_use_tex(&u, 0, 65); CHECK(!u.simple);
    n48sd_use_begin(&u); for (uint32_t i = 0; i < 9; i++) n48sd_use_buf(&u, i, 1, 1); CHECK(!u.simple);
    n48sd_use_begin(&u); n48sd_use_move(&u, 8, 1, 256); n48sd_use_move(&u, 3, 1, 65536); CHECK(u.simple && u.moving == (1u << 8 | 1u << 3) && u.nmov == 2 && u.mov[0] == 8 && u.tail[0] == 256 && u.mov[1] == 3 && u.tail[1] == 65536);
    n48sd_use_move(&u, 9, 2, 1); CHECK(!u.simple && u.nmov == 2); n48sd_use_begin(&u); for (uint32_t i = 0; i < 9; i++) n48sd_use_move(&u, i, 1, i); CHECK(!u.simple && u.nmov == 8 && u.tail[7] == 7);
    unsigned lay[2] = { 5, 5 }; n48sd_texs m; memset(&m, 0, sizeof m); int x = 0; n48sd_use_begin(&u); n48sd_use_tex(&u, 3, 2); CHECK(!n48sd_texs_ok(&m, NULL, &u)); CHECK(!n48sd_texs_ok(&m, &x, &u));
    m.pb = &x; m.n = 2; for (int i = 0; i < 2; i++) { m.t[i].live = &lay[i]; m.t[i].want = 5; } CHECK(n48sd_texs_ok(&m, &x, &u)); lay[1] = 7; CHECK(!n48sd_texs_ok(&m, &x, &u)); lay[1] = 5;
    n48sd_tex(&m.chg, 5); CHECK(n48sd_texs_ok(&m, &x, &u)); n48sd_tex(&m.chg, 4); CHECK(!n48sd_texs_ok(&m, &x, &u)); n48sd_none(&m.chg); n48sd_all(&m.chg); CHECK(!n48sd_texs_ok(&m, &x, &u));
    Pipe P[12]; for (int i = 0; i < 12; i++) { Pipe *p = &P[i]; memset(p, 0, sizeof *p); p->bf = 5 + rnd(20); p->bn = rnd(5); p->tf = rnd(100); p->tn = rnd(20); p->sf = rnd(12); p->sn = rnd(4); p->nm = rnd(4); n48sd_use_begin(&p->u);
        for (uint32_t k = 0; k < p->nm; k++) { p->m[k] = 2 + k; n48sd_use_buf(&p->u, 2 + k, 1, 1); } n48sd_use_buf(&p->u, p->bf, p->bn, 0); n48sd_use_tex(&p->u, p->tf, p->tn); n48sd_use_smp(&p->u, p->sf, p->sn); CHECK(p->u.simple); }
    St now, was; memset(&now, 0, sizeof now); was = now; n48sd_chg c; n48sd_none(&c); uint32_t fr = 0; int cur = -1; long hit = 0, full = 0, equal = 0;
    for (long i = 0; i < 4000000; i++) {
        const uint32_t k = rnd(100);
        if (k < 20) { const uint32_t s = rnd(31), v = rnd(4), o = rnd(3); if (now.b[s] != v) n48sd_buf(&c, s); else if (now.o[s] != o) n48sd_off(&c, s); now.b[s] = v; now.o[s] = o; }
        else if (k < 40) { const uint32_t s = rnd(8), o = rnd(5); if (now.o[s] != o) n48sd_off(&c, s); now.o[s] = o; }
        else if (k < 55) { const uint32_t s = rnd(128), v = rnd(3); if (now.t[s] != v) n48sd_tex(&c, s); now.t[s] = v; }
        else if (k < 60) { const uint32_t s = rnd(16), v = rnd(3); if (now.s[s] != v) n48sd_smp(&c, s); now.s[s] = v; }
        else if (k == 60) { now.b[rnd(31)] = rnd(4); n48sd_all(&c); }
        else { const int p = rnd(4) ? (cur < 0 ? 0 : cur) : (int)rnd(12);
            if (p == cur && n48sd_same(&c, &P[p].u, fr)) { hit++; CHECK(same(&P[p], &now, &was, fr)); if (!(c.off & fr)) CHECK(same(&P[p], &now, &was, 0)); }
            else { full++; if (p == cur && same(&P[p], &now, &was, fr)) equal++; was = now; n48sd_none(&c); cur = p; fr = P[p].u.moving & rnd(256); } }
    }
    printf("samedraw: OK (%ld left out, %ld compared, %ld of those would have been equal)\n", hit, full, equal); CHECK(hit > 100000 && full > 100000); return 0;
}
