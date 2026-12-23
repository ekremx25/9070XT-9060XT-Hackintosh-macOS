// n48_tonereuse.h: Metal 303, HDR video is tone-mapped once per picture (host-tested: test-tonereuse.c).
// With HDR on, macOS composites at the display's rate while an HDR video plays, and tone-maps the video layer every time: a 60 fps video on the 160 Hz monitor was
// tone-mapped 159 times a second (1.33 ms of GPU each, YouTube 4K HDR in Edge, 23 Dec 2026), although only 60 pictures were new. When a dispatch would compute the
// picture the last one computed (same kernel, sizes, source picture and parameters), WindowServer's driver copies that result inside VRAM instead.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
enum { N48TR_PARTS = 24, N48TR_MAX_RUN = 16, N48TR_MAX_BYTES = 65536, N48TR_MAX_BUF = 16384 };   // MAX_RUN: after so many copies in a row the picture is computed again (0.1 s at 160 Hz)
static inline uint64_t n48tr_mix(uint64_t h, uint64_t v) { h ^= v; h *= 0x9E3779B97F4A7C15ull; h ^= h >> 32; h *= 0xD6E8FEB86659FD93ull; return h ^ (h >> 29); }
// A 64-bit hash of the bytes; never 0 (0 = not known).
static inline uint64_t n48tr_hash(const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p; uint64_t h = n48tr_mix(0x243F6A8885A308D3ull, (uint64_t)n);
    while (n >= 8) { uint64_t v; memcpy(&v, b, 8); h = n48tr_mix(h, v); b += 8; n -= 8; }
    if (n) { uint64_t v = 0; memcpy(&v, b, n); h = n48tr_mix(h, v); }
    return h ? h : 1;
}
// The hash of a parameter buffer. Shared buffers live in the CPU-visible part of video memory, where an ordinary read crosses PCIe for every 8 bytes; a streaming load
// takes 64 at a time. On normal memory it is an ordinary load. n <= N48TR_MAX_BUF.
#if defined(__x86_64__)
#include <smmintrin.h>
__attribute__((target("sse4.1"))) static inline uint64_t n48tr_hash_vram(const void *p, size_t n) {
    _Alignas(64) uint8_t t[N48TR_MAX_BUF]; if (n > sizeof t) return 0;
    const uint8_t *b = (const uint8_t *)p; size_t i = 0;
    while (i < n && ((uintptr_t)(b + i) & 15u)) { t[i] = b[i]; i++; }
    _mm_mfence();      // drops lines a streaming load read ahead of the CPU's last writes
    for (; n - i >= 16; i += 16) _mm_storeu_si128((__m128i *)(void *)(t + i), _mm_stream_load_si128((__m128i *)(uintptr_t)(b + i)));
    for (; i < n; i++) t[i] = b[i];
    return n48tr_hash(t, n);
}
#else
static inline uint64_t n48tr_hash_vram(const void *p, size_t n) { return n > N48TR_MAX_BUF ? 0 : n48tr_hash(p, n); }
#endif
// What a dispatch depends on: `source` = the picture (surface, seed, planes), part[] = everything else, one hash each, in a fixed order.
typedef struct { uint64_t source; uint32_t n; uint64_t part[N48TR_PARTS]; } n48tr_key;
static inline int n48tr_add(n48tr_key *k, uint64_t h) { if (k->n >= N48TR_PARTS) return 0; k->part[k->n++] = h; return 1; }
// -1 = the same computation; -2 = another picture; else the index of the first part that differs.
static inline int n48tr_diff(const n48tr_key *a, const n48tr_key *b) {
    if (!a->source || a->source != b->source) return -2;
    if (a->n != b->n) return (int)(a->n < b->n ? a->n : b->n);
    for (uint32_t i = 0; i < a->n; i++) if (a->part[i] != b->part[i]) return (int)i;
    return -1;
}
