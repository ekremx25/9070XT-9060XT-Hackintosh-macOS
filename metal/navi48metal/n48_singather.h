// n48_singather.h - Metal 320: the [[stage_in]] attributes of a compute kernel (plain C; host test: test-singather.c).
//
// Three faults, found in Shadow of the Tomb Raider (29 Dec 2026), whose hull shaders are kernels (tessControl_main_...) with stage-in inputs:
//   1. The translator puts every stage input into a FREE buffer slot (0, 1, ... in parameter order, slots the kernel's own buffers take are
//      skipped: metal2vulkan KernMeta::stage_input_bindings). The bundle took the slot number for the attribute number. Both are the same only
//      when the kernel leaves those slots free (Rise of the Tomb Raider). Here inputs 0..3 sat in slots 4, 12, 13, 14: the first one got attribute 4,
//      the others nothing (zeros), and patches of the ground were not drawn. The attribute number is in the kernel's AIR metadata, by parameter:
//      !{i32 <parameter>, !"air.stage_in", !"air.location_index", i32 <attribute>, i32 1, ...}
//   2. An attribute was gathered with one 16-byte copy region per element. 38,535 elements took 4.4 ms on an RX 9070 XT and 1 MiB of command
//      stream, several times a frame: 32 of the 47 ms. One dispatch of n48_singather.comp does it now.
//   3. The shader reads an array of the input's own type at its natural size (float 4, float2 8, float3 / float4 16 bytes: passes/stage_input); the bundle
//      always wrote 16-byte elements, so every input of one or two components (or of 16-bit components) was read at the wrong places.
#ifndef N48_SINGATHER_H
#define N48_SINGATHER_H
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define N48SIN_NONE 0xffu     // attribute not known

// The attribute number of parameter `param`, from the LLVM text of the kernel's module; N48SIN_NONE when it is not there or not unique.
static inline uint8_t n48sin_location(const char *ll, size_t n, uint32_t param) {
    static const char tag[] = "!\"air.stage_in\"", key[] = "!\"air.location_index\", i32 ";
    uint8_t found = N48SIN_NONE;
    const char *end = ll ? ll + n : NULL;
    for (const char *p = ll; p && p < end;) {
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p)), *e = nl ? nl : end;
        const char *t = (const char *)memmem(p, (size_t)(e - p), tag, sizeof tag - 1);
        const char *o = t ? (const char *)memmem(p, (size_t)(t - p), "!{i32 ", 6) : NULL;
        const char *k = t ? (const char *)memmem(t, (size_t)(e - t), key, sizeof key - 1) : NULL;
        if (*p == '!' && o && k) {
            uint64_t a = 0, l = 0; const char *q = o + 6, *r = k + sizeof key - 1; int da = 0, dl = 0;
            while (q < e && *q >= '0' && *q <= '9' && da < 10) { a = a * 10 + (uint64_t)(*q++ - '0'); da++; }
            while (r < e && *r >= '0' && *r <= '9' && dl < 10) { l = l * 10 + (uint64_t)(*r++ - '0'); dl++; }
            if (da && dl && a == param) {
                if (l >= 31 || (found != N48SIN_NONE && found != l)) return N48SIN_NONE;
                found = (uint8_t)l;
            }
        }
        p = nl ? nl + 1 : end;
    }
    return found;
}

// 32-bit formats: how many components (MTLAttributeFormatFloat .. Float4 = 28..31, Int .. Int4 = 32..35, UInt .. UInt4 = 36..39); 0 = another format.
static inline uint32_t n48sin_words(uint64_t fmt) { return fmt >= 28 && fmt <= 39 ? (uint32_t)((fmt - 28) & 3) + 1u : 0u; }

// The shader's type of an input ("float2", "uint", "half4", ...): components and bits of one. false = not one of these (taken as 4 x 32 bits, as before).
static inline bool n48sin_type(const char *name, uint8_t *comps, uint8_t *bits) {
    static const struct { const char *n; uint8_t len, bits; } B[] = { { "float", 5, 32 }, { "uint", 4, 32 }, { "int", 3, 32 }, { "half", 4, 16 }, { "ushort", 6, 16 }, { "short", 5, 16 }, { "uchar", 5, 8 }, { "char", 4, 8 } };
    *comps = 4; *bits = 32;
    for (unsigned i = 0; name && i < sizeof B / sizeof B[0]; i++) if (!strncmp(name, B[i].n, B[i].len)) {
        const char *r = name + B[i].len;
        if (*r && !(r[0] >= '2' && r[0] <= '4' && !r[1])) return false;
        *comps = *r ? (uint8_t)(*r - '0') : 1; *bits = B[i].bits; return true;
    }
    return false;
}
static inline uint32_t n48sin_out_comps(uint32_t comps) { return comps == 3 ? 4u : comps; }   // a vector of three takes the room of four
static inline uint16_t n48sin_half(float f) {   // nearest, ties to even
    uint32_t x; memcpy(&x, &f, 4);
    const uint16_t s = (uint16_t)(x >> 16 & 0x8000u); const uint32_t a = x & 0x7fffffffu;
    if (a > 0x7f800000u) return (uint16_t)(s | 0x7e00u);
    if (a >= 0x477ff000u) return (uint16_t)(s | 0x7c00u);
    uint32_t m, sh;
    if (a >= 0x38800000u) { m = a - 0x38000000u; sh = 13; }
    else { if (a < 0x33000000u) return s; m = (a & 0x7fffffu) | 0x800000u; sh = 126u - (a >> 23); }
    const uint32_t q = m >> sh, r = m & ((1u << sh) - 1u), h = 1u << (sh - 1u);
    return (uint16_t)(s | (q + (r > h || (r == h && (q & 1u)))));
}
// One decoded element (four words) -> the shader's type; returns the bytes of an element.
static inline uint32_t n48sin_pack(const uint32_t v[4], char kind, uint32_t comps, uint32_t bits, uint8_t *out) {
    const uint32_t n = n48sin_out_comps(comps), b = bits / 8u;
    for (uint32_t i = 0; i < n; i++) {
        if (bits == 32) memcpy(out + i * 4, &v[i], 4);
        else if (bits == 16) { uint16_t h; if (kind == 'f') { float f; memcpy(&f, &v[i], 4); h = n48sin_half(f); } else h = (uint16_t)v[i]; memcpy(out + i * 2, &h, 2); }
        else out[i] = (uint8_t)v[i];
    }
    return n * b;
}

typedef struct { uint32_t base, stride, avail, count, comps, w, words; } n48sin_pc;   // the push constants of n48_singather.comp
#define N48SIN_GROUP 64u

// The dispatch that gathers `count` elements: element i is `comps` words at offset + i * stride (bytes) of a buffer of `length` bytes.
// kind / shaderComps / shaderBits: the shader's type (a missing fourth component reads as 1). false = not this way (the older paths take it).
static inline bool n48sin_plan(uint64_t fmt, char kind, uint32_t shaderComps, uint32_t shaderBits, uint64_t length, uint64_t offset, uint64_t stride, uint64_t count,
                               uint64_t maxRange, uint32_t maxGroups, n48sin_pc *pc) {
    const uint32_t c = n48sin_words(fmt);
    if (!c || shaderBits != 32 || shaderComps < 1 || shaderComps > 4 || !count || !stride || (offset | stride) & 3u || stride > UINT32_MAX || length > maxRange || length >> 2 > UINT32_MAX) return false;
    if (count > (uint64_t)maxGroups * N48SIN_GROUP || count > (4u << 20)) return false;
    uint64_t avail = offset <= length && length - offset >= c * 4u ? (length - offset - c * 4u) / stride + 1u : 0u;
    if (avail > count) avail = count;
    *pc = (n48sin_pc){ avail ? (uint32_t)(offset >> 2) : 0u, (uint32_t)(stride >> 2), (uint32_t)avail, (uint32_t)count, c, kind == 'f' ? 0x3f800000u : 1u, n48sin_out_comps(shaderComps) };
    return true;
}
static inline uint32_t n48sin_groups(const n48sin_pc *pc) { return (pc->count + N48SIN_GROUP - 1u) / N48SIN_GROUP; }

// Whole elements a buffer holds from `offset` on (an indirect dispatch: the number of threads is not known when it is encoded).
static inline uint64_t n48sin_elements(uint64_t length, uint64_t offset, uint64_t stride, uint64_t bytes, uint64_t cap) {
    if (!stride || !bytes || offset > length || length - offset < bytes) return 0;
    const uint64_t n = (length - offset - bytes) / stride + 1u;
    return n < cap ? n : cap;
}
#endif
