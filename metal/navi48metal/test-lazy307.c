// Metal 307: the list of names and the table of write-backs.
#include "n48_lazy307.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    n48lz307_list l; const char *s = "CA One\n\nCA Two\r\nlast without newline";
    n48lz307_parse(&l, s, strlen(s));
    assert(l.n == 3 && n48lz307_has(&l, "CA One") && n48lz307_has(&l, "CA Two") && n48lz307_has(&l, "last without newline"));
    assert(!n48lz307_has(&l, "CA") && !n48lz307_has(&l, "CA One ") && !n48lz307_has(&l, "") && !n48lz307_has(&l, NULL));   // whole names only, and never a surface without one
    char big[1000]; memset(big, 'x', sizeof big); big[500] = '\n'; big[501] = 'a'; big[502] = '\n';
    n48lz307_parse(&l, big, sizeof big); assert(l.n == 1 && n48lz307_has(&l, "a"));                                        // overlong lines are not cut to another name
    n48lz307_parse(&l, "1\n2\n3\n4\n5\n6\n7\n8\n9\n", 18); assert(l.n == N48LZ307_NAMES && !n48lz307_has(&l, "9"));
    n48lz307_parse(&l, "", 0); assert(l.n == 0);
    n48lz307_ent t[N48LZ307_N]; memset(t, 0, sizeof t); assert(n48lz307_top(t) == -1);
    for (int i = 0; i < 10; i++) n48lz307_note(t, "space", 5120, 2880, 100);
    n48lz307_note(t, "space", 3840, 2160, 50); n48lz307_note(t, "", 10, 10, 1);
    assert(t[n48lz307_top(t)].n == 10 && t[n48lz307_top(t)].bytes == 1000 && t[n48lz307_top(t)].w == 5120);
    char nm[16]; for (int i = 0; i < 50; i++) { snprintf(nm, sizeof nm, "n%d", i); n48lz307_note(t, nm, 1, 1, 2); }
    assert(!strcmp(t[n48lz307_top(t)].name, "space") && t[n48lz307_top(t)].n == 10);
    puts("test-lazy307: PASS"); return 0;
}
