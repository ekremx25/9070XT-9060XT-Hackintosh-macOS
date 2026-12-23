// Metal 302: which surfaces are WindowServer's HDR working surfaces, and how often their pages are refreshed.
#include "n48_hdr302.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(n48hdr302_kind("CoreDisplay Assembly", 8) == N48HDR302_ASSEMBLY && n48hdr302_kind("CA Forward DM", 8) == N48HDR302_VIDEO);
    assert(!n48hdr302_kind("CoreDisplay Assembly", 4) && !n48hdr302_kind("CoreDisplay Scanout", 8) && !n48hdr302_kind("CoreDisplay Assembly 2", 8));
    assert(!n48hdr302_kind("decode", 8) && !n48hdr302_kind("", 8) && !n48hdr302_kind(NULL, 8));
    assert(n48hdr302_wb_ns(1, 500000000ull) == 500000000ull && n48hdr302_wb_ns(N48HDR302_VIDEO, 500000000ull) == 5000000000ull);
    assert(n48hdr302_vram_newer(N48HDR302_VIDEO, 1) && n48hdr302_vram_newer(N48HDR302_ASSEMBLY, 1) && !n48hdr302_vram_newer(N48HDR302_VIDEO, 0) && !n48hdr302_vram_newer(1, 1));
    assert(n48hdr302_wb_ns(N48HDR302_ASSEMBLY, 500000000ull) == 500000000ull);
    assert(n48flat308_kind("flattened-surface", 8) == N48HDR302_FLAT && n48flat308_kind("flattened-surface", 4) == N48HDR302_FLAT);   // Metal 308: HDR on and off
    assert(!n48flat308_kind("flattened-surface", 2) && !n48flat308_kind("flattened-surface 2", 8) && !n48flat308_kind("", 8) && !n48flat308_kind(NULL, 8) && !n48hdr302_kind("flattened-surface", 8));
    assert(n48hdr302_vram_newer(N48HDR302_FLAT, 1) && !n48hdr302_vram_newer(N48HDR302_FLAT, 0) && n48hdr302_wb_ns(N48HDR302_FLAT, 500000000ull) == 500000000ull);
    puts("test-hdr302: PASS"); return 0;
}
