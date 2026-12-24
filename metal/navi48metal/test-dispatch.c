#include <assert.h>
#include "n48_dispatch.h"

int main(void) {
    // The shared-prefix shader only consumes full groups of three words. A
    // truncated source or destination must keep the original guarded dispatch.
    assert(n48_index_units(6, 2, 2, 12, 12) == 1);
    assert(n48_index_units(9, 3, 4, 36, 36) == 3);
    assert(!n48_index_units(3, 1, 2, 6, 6));
    assert(!n48_index_units(12, 3, 2, 24, 24));
    assert(!n48_index_units(12, 4, 2, 23, 24));
    assert(!n48_index_units(12, 4, 2, 24, 23));
    assert(!n48_index_units(6, 2, 0, 24, 24));
    assert(!n48_index_units(UINT32_MAX, UINT32_MAX/3, 4, UINT32_MAX, UINT32_MAX));
    // The guarded fixup runs a single grid even for a short final group. Rounding
    // must not wrap, truncate a Metal NSUInteger or exceed the device's limit.
    for (uint32_t n = 1; n <= 4096; ++n) {
        uint32_t groups = n48_index_groups(n, 64);
        assert(groups * 64 >= n && (groups - 1) * 64 < n);
    }
    assert(!n48_index_groups(0, 64));
    assert(!n48_index_groups(4097, 64));
    assert(!n48_index_groups(UINT32_MAX, 65535));
    assert(!n48_index_groups(UINT64_C(0x100000001), UINT32_MAX));
    assert(n48_index_span(16, 80, 16, 64));
    assert(!n48_index_span(2, 64, 16, 64));
    assert(!n48_index_span(16, 81, 16, 64));
    assert(!n48_index_span(16, 16, 16, 64));
    assert(!n48_index_span(UINT64_MAX - 15, 64, 16, 64));

    // Vary the full-group count and the tail independently, including a grid smaller than one group.
    for (uint32_t local = 1; local <= 128; ++local) {
        for (uint32_t x = 0; x <= 3 * local; ++x) {
            N48Region r[8];
            uint32_t threads[] = { x, 1, 1 }, nom[] = { local, 1, 1 };
            int n = n48_plan(threads, nom, r);
            assert(n == (x >= local) + (x % local != 0));
            uint32_t base = 0;
            for (int i = 0; i < n; ++i) {
                assert(r[i].tbase[0] == base && r[i].gbase[0] == base / local);
                assert(r[i].local[0] == (x - base < local ? x - base : local));
                for (int d = 1; d < 3; ++d) {
                    assert(r[i].local[d] == 1 && r[i].groups[d] == 1);
                    assert(!r[i].tbase[d] && !r[i].gbase[d]);
                }
                base += r[i].groups[0] * r[i].local[0];
            }
            assert(base == x);
        }
    }
    N48Region xyz[8];
    assert(n48_plan((uint32_t[]){9,5,3}, (uint32_t[]){8,4,2}, xyz) == 8);
    assert(n48_plan((uint32_t[]){8,1,1}, (uint32_t[]){8,4,2}, xyz) == 1);
    assert(xyz[0].local[1] == 1 && xyz[0].local[2] == 1);
    return 0;
}
