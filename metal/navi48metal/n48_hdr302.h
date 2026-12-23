// n48_hdr302.h: Metal 302, WindowServer's own HDR working surfaces (host-tested: test-hdr302.c).
// With HDR on, macOS composites a display into a half-float IOSurface ("CoreDisplay Assembly", 5120x2880 = 112.5 MiB on the 4K HiDPI desktop) and tone-maps an HDR
// video layer into another one ("CA Forward DM", the video's size). WindowServer draws and reads both on the GPU and nobody else opens them, but they were bound to
// their system-memory pages: every frame wrote and read 112.5 MiB over PCIe. Measured on an RX 9070 XT, YouTube HDR in Edge (23 Dec 2026): composite 3.1 - 11 ms,
// final pass 3.1 ms, tone mapping 1.5 - 2.5 ms, WindowServer alone 88 - 98 % of the GPU (SDR: 0.55 ms, 0.19 ms, 9 %).
// They now live in VRAM by the rules of a display surface (Metal 272): a shadow at the first touch, never opted out, the pages refreshed only now and then.
#pragma once
#include <string.h>
#include <stdint.h>
enum { N48HDR302_NO = 0, N48HDR302_VIDEO = 2, N48HDR302_ASSEMBLY = 3, N48HDR302_LISTED = 4, N48HDR302_FLAT = 5 };      // = n48sh_e.disp (1 = a display surface)
static inline int n48hdr302_kind(const char *name, unsigned bytesPerPixel) {
    if (!name || bytesPerPixel != 8u) return N48HDR302_NO;
    return !strcmp(name, "CoreDisplay Assembly") ? N48HDR302_ASSEMBLY : !strcmp(name, "CA Forward DM") ? N48HDR302_VIDEO : N48HDR302_NO;
}
// Metal 308: "flattened-surface", the picture CoreAnimation makes of a whole desktop or window group while desktops are switched. WindowServer makes it, draws it whole
// in every frame and reads it on the GPU, with HDR on or off. Copying it to its pages each time was 5.8 GB/s (5120x2718 half-float, 55 a second) and frames waited up to
// 153 ms; with the copies held back: 23 ms, none above 25 ms over a whole pass of switching (RX 9070 XT, 23 Dec 2026).
static inline int n48flat308_kind(const char *name, unsigned bytesPerPixel) {
    return name && (bytesPerPixel == 4u || bytesPerPixel == 8u) && !strcmp(name, "flattened-surface") ? N48HDR302_FLAT : N48HDR302_NO;
}
// Only WindowServer's GPU work writes these surfaces: while the VRAM copy has frames that are not in the pages yet, the pages are never the newer side, whatever the
// surface's seed says (a display surface keeps its rule: its pages can be written by others).
static inline int n48hdr302_vram_newer(int disp, int dirty) { return disp >= N48HDR302_VIDEO && dirty; }
// How long the pages may stay behind the VRAM copy: a tone-mapped picture is drawn whole each time and a player cycles tens of them, so twice a second each
// would still copy most frames.
static inline uint64_t n48hdr302_wb_ns(int disp, uint64_t displayNs) { return disp == N48HDR302_VIDEO ? 5000000000ull : displayNs; }
