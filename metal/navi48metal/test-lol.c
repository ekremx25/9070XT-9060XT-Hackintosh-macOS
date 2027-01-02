// Host test of n48_lol.h: only League of Legends reads the switch files, everything is on without one, and each file leaves out its own part.
#include "n48_lol.h"
#include "n48_test_source.h"
#include <stdio.h>
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static const char *on; static int asked;
static int has(const char *p) { asked++; return on && (!strcmp(on, "*") || !strcmp(on, p)); }
int main(int argc, char **argv) {
    on = NULL; CHECK(!n48lol_read("WindowServer", has) && !n48lol_read("X-Plane", has) && !n48lol_read(NULL, has) && !n48lol_read("LeagueofLegend", has) && !n48lol_read("LeagueClient", has) && !asked);
    CHECK(n48lol_read("LeagueofLegends", has) == 7); on = "*"; CHECK(n48lol_read("LeagueofLegends", has) == 0);
    on = "/private/tmp/n48m-nololorder"; CHECK(n48lol_read("LeagueofLegends", has) == (7 & ~N48LOL_ORDER));
    on = "/private/tmp/n48m-nololmem"; CHECK(n48lol_read("LeagueofLegends", has) == (7 & ~N48LOL_MEM));
    on = "/private/tmp/n48m-nololpipes"; CHECK(n48lol_read("LeagueofLegends", has) == (7 & ~N48LOL_PIPES));
    char *s = n48_bundle_source(argc > 1 ? argv[1] : "."); CHECK(s);
    CHECK(strstr(s, "v = n48_is_ws() ? 0 : n48lol_read(getprogname(), n48lol_has)"));
    CHECK(strstr(s, "strictPosition || lolOrder ? 2 : 0"));
    CHECK(strstr(s, "NSData *bc = (!known && fn") && strstr(s, "NSString *sha = known ? known : n48_rsc_key(n48_sha256hex(bc), bc);"));   // off, or not remembered: as before
    CHECK(strstr(s, "const BOOL look = keep && !n48x_dir_is_mem(dir) && n48lolmem_look("));
    CHECK(strstr(s, "static void n48_pc_atexit(void) { n48lol_pipes_end(); n48_pc_save("));   // no compile runs into RADV's exit handlers
    CHECK(strstr(s, "retrying without them"));                                        // never at the cost of the device
    // Kept descriptor sets: the reach is known before a slot is chosen, X-Plane keeps its own choice, and the latch leaves before X-Plane's shortcuts
    const char *reach = strstr(s, "if (N48KS.sizes || N48KS.lol) { n48s_reach(&mv,"), *pick = strstr(s, "if (N48KS.lol) n48s_moving_slots_lol(rv, rf, most, N48SC_TAIL); else n48s_moving_slots(rv, rf, most, N48KS.more);");
    CHECK(reach && pick && reach < pick);
    const char *own = strstr(s, "N48KS.lol = N48KS.on;"), *leave = own ? strstr(own, "return;") : NULL, *more = strstr(s, "N48KS.more = N48KS.on"), *plain = strstr(s, "N48DO.plainDraw = access("), *fx = strstr(s, "n48fx_on = (access("), *kern = strstr(s, "N48KS.kernels = N48KS.on");
    CHECK(own && leave && more && plain && fx && kern && leave < more && leave < plain && leave < fx && leave < kern);
    free(s); puts("test-lol: PASS"); return 0;
}
