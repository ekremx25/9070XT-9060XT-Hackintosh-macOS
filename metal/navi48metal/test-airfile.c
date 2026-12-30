// Host test of n48air_pack / n48air_unpack (n48_airrefl.h): what is written comes back, and a damaged file is no answer.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#pragma clang diagnostic ignored "-Wunused-function"
#include "n48_airrefl.h"
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static n48air_fn a, b;
static int again(unsigned char *p, size_t n) { n48air_file h; memcpy(&h, p, sizeof h); h.sum = n48air_sum(&h, p + sizeof h, n - sizeof h); memcpy(p, &h, sizeof h); return n48air_unpack(p, n, &b); }
int main(void) {
    a.stage = 2; a.narg = 2; a.nmem = 3; a.nst = 2;
    strcpy(a.arg[0].name, "cb0"); strcpy(a.arg[0].tname, "C"); a.arg[0].index = 17; a.arg[0].size = 1024; a.arg[0].st = 0; strcpy(a.arg[1].name, "tex"); a.arg[1].st = -1;
    strcpy(a.mem[0].name, "m"); a.mem[0].st = -1; a.mem[1].st = 1; a.mem[1].count = 4; a.mem[2].st = -1; a.st[0].n = 2; a.st[1].first = 2; a.st[1].n = 1;
    size_t n = 0; unsigned char *p = n48air_pack(&a, &n); CHECK(p && n == sizeof(n48air_file) + 2 * sizeof a.arg[0] + 3 * sizeof a.mem[0] + 2 * sizeof a.st[0]);
    memset(&b, 0xaa, sizeof b); CHECK(n48air_unpack(p, n, &b) && !memcmp(&a, &b, sizeof a));                       // the same, and nothing left of what was there
    for (size_t i = 0; i < n; i++) { p[i] ^= 1; CHECK(!n48air_unpack(p, n, &b)); p[i] ^= 1; }                       // any byte
    for (size_t i = 0; i < n; i++) CHECK(!n48air_unpack(p, i, &b));                                                  // cut short
    CHECK(!n48air_unpack(NULL, 0, &b) && again(p, n));
    n48air_file h, g; memcpy(&h, p, sizeof h);                                                                       // a right sum does not excuse a wrong value
#define BAD(x) do { g = h; g.x; memcpy(p, &g, sizeof g); CHECK(!again(p, n)); memcpy(p, &h, sizeof h); } while (0)
    BAD(version++); BAD(argsz--); BAD(memsz++); BAD(stsz = 0); BAD(narg = -1); BAD(narg = N48AIR_MAXARG + 1); BAD(nmem = 1 << 30); BAD(nst = -5); BAD(stage = 0); BAD(stage = 4); BAD(narg = 1);
    free(p);
#define WRONG(set, undo) do { set; p = n48air_pack(&a, &n); undo; CHECK(p && !n48air_unpack(p, n, &b)); free(p); } while (0)
    WRONG(a.arg[0].st = 2, a.arg[0].st = 0); WRONG(a.arg[0].st = -2, a.arg[0].st = 0); WRONG(a.mem[1].st = 9, a.mem[1].st = 1); WRONG(a.st[1].first = 3, a.st[1].first = 2);
    WRONG(a.st[1].n = 0x7fffffff, a.st[1].n = 1); WRONG(a.st[0].first = -1, a.st[0].first = 0);
    memset(a.arg[0].name, 'x', sizeof a.arg[0].name); p = n48air_pack(&a, &n); CHECK(p && n48air_unpack(p, n, &b) && strlen(b.arg[0].name) == sizeof b.arg[0].name - 1); free(p);   // no end of string
    puts("test-airfile: PASS"); return 0;
}
