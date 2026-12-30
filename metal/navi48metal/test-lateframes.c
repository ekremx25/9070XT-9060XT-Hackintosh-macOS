// Host test of n48_lateframes.h: whole names only, every application once, and nothing on the list that cannot work.
#include "n48_lateframes.h"
#include <stdio.h>
static int fails;
#define CK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(void) {
    CK(n48lf_find("X-Plane") == &n48lf_apps[0], "X-Plane is not found");
    const char *no[] = { "", "X-Plan", "X-Plane 12", "X-Plane-Installer", "x-plane", "WindowServer", "Safari", "Photos" };
    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) CK(!n48lf_find(no[i]), "'%s' is found", no[i]);
    CK(!n48lf_find(NULL), "no name is found");
    for (unsigned i = 0; i < sizeof n48lf_apps / sizeof n48lf_apps[0]; i++) {
        const n48lf_app *a = &n48lf_apps[i]; CK(a->name && *a->name && a->fixes, "entry %u is empty", i); CK(n48lf_find(a->name) == a, "%s is there twice", a->name);
        CK(n48lf_for(a->name, 0) == a && n48lf_for(a->name, 1) == a, "%s: the list decides", a->name); CK(!(a->fixes & N48LF_EVEN) || ((a->fixes & N48LF_LIMIT) && a->last && *a->last), "%s: N48LF_EVEN needs N48LF_LIMIT and the label of the last pass", a->name);
    }
    CK(!n48lf_for("Safari", 0), "neither listed nor named"); CK(n48lf_for("Safari", 1) && n48lf_for("Safari", 1)->fixes == N48LF_TRIED, "named"); CK(!n48lf_for("WindowServer", 1) && !n48lf_for(NULL, 1), "never");
    printf(fails ? "test-lateframes: %d FAILED\n" : "test-lateframes: all passed\n", fails); return fails != 0;
}
