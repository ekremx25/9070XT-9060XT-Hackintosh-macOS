// test-singather.c: host unit test of n48_singather.h (Metal 320: stage inputs of compute kernels), and pins of how the bundle uses it.
#include <stdio.h>
#include "n48_singather.h"
#include "n48_singather_spv.h"
#include "n48_test_source.h"
static int fails;
#define CHECK(name, cond) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "ok  " : "FAIL", name); if (!ok_) fails++; } while (0)

// What n48_singather.comp does, one invocation after another.
static void run(const n48sin_pc *p, const uint32_t *s, size_t words, uint32_t *d, int *oob) {
    for (uint32_t i = 0; i < n48sin_groups(p) * N48SIN_GROUP; i++) {
        if (i >= p->count) continue;
        uint32_t v[4] = { 0, 0, 0, 0 };
        if (i < p->avail) {
            const uint64_t a = (uint64_t)p->base + (uint64_t)i * p->stride;
            if (a + p->comps > words) { *oob = 1; continue; }
            for (uint32_t c = 0; c < p->comps; c++) v[c] = s[a + c];
            if (p->comps < 4) v[3] = p->w;
        }
        memcpy(d + i * p->words, v, p->words * 4);
    }
}

int main(int argc, char **argv) {
    // the attribute numbers: inputs of Shadow's hull kernels (parameters 9..12; buffers take 0..3 and 5..11, so the slots are 4, 12, 13, 14)
    static const char ll[] =
        "define void @tessControl_main() {\n  ret void ; !{i32 9, !\"air.stage_in\", !\"air.location_index\", i32 30, i32 1}\n}\n"
        "!0 = !{void ()* @tessControl_main, !1, !2}\n"
        "!5 = !{i32 1, !\"air.buffer\", !\"air.location_index\", i32 3, i32 1, !\"air.read\"}\n"
        "!10 = !{i32 9, !\"air.stage_in\", !\"air.location_index\", i32 0, i32 1, !\"air.arg_type_name\", !\"float4\", !\"air.arg_name\", !\"a\"}\n"
        "!11 = !{i32 10, !\"air.stage_in\", !\"air.location_index\", i32 1, i32 1, !\"air.arg_type_name\", !\"float4\"}\n"
        "!12 = distinct !{i32 11, !\"air.stage_in\", !\"air.location_index\", i32 5, i32 1}\n"
        "!13 = !{i32 12, !\"air.stage_in\", !\"air.location_index\", i32 12, i32 1}\n"
        "!14 = !{i32 13, !\"air.stage_in\", !\"air.location_index\", i32 31, i32 1}\n"
        "!15 = !{i32 14, !\"air.stage_in\", !\"air.location_index\", i32 2, i32 1}\n"
        "!16 = !{i32 14, !\"air.stage_in\", !\"air.location_index\", i32 3, i32 1}\n"
        "!17 = !{i32 15, !\"air.stage_in\", !\"air.location_index\", i32 7, i32 1}";   // no newline at the end
    const size_t n = sizeof ll - 1;
    CHECK("parameter 9 = attribute 0", n48sin_location(ll, n, 9) == 0);
    CHECK("parameter 10 = attribute 1", n48sin_location(ll, n, 10) == 1);
    CHECK("a distinct node", n48sin_location(ll, n, 11) == 5);
    CHECK("two digits", n48sin_location(ll, n, 12) == 12);
    CHECK("outside 0..30: not known", n48sin_location(ll, n, 13) == N48SIN_NONE);
    CHECK("two answers: not known", n48sin_location(ll, n, 14) == N48SIN_NONE);
    CHECK("the last line without a newline", n48sin_location(ll, n, 15) == 7);
    CHECK("a buffer parameter is no stage input", n48sin_location(ll, n, 1) == N48SIN_NONE);
    CHECK("no text", n48sin_location(NULL, 0, 9) == N48SIN_NONE && n48sin_location("", 0, 9) == N48SIN_NONE);
    int cut = 0; for (size_t k = 0; k <= n; k++) { char *c = malloc(k ? k : 1); memcpy(c, ll, k); (void)n48sin_location(c, k, 15); free(c); cut++; }
    CHECK("every truncation is read inside its bounds", cut == (int)n + 1);

    CHECK("formats", n48sin_words(28) == 1 && n48sin_words(31) == 4 && n48sin_words(35) == 4 && n48sin_words(36) == 1 && n48sin_words(39) == 4 && !n48sin_words(27) && !n48sin_words(40) && !n48sin_words(0));

    n48sin_pc p; const uint64_t R = 0xfffffffcull; const uint32_t G = 65535;
    CHECK("the game's case", n48sin_plan(31, 'f', 4, 32, 3699360, 64, 96, 38535, R, G, &p) && p.base == 16 && p.stride == 24 && p.avail == 38535 && p.count == 38535 && p.comps == 4 && p.words == 4 && n48sin_groups(&p) == 603);
    CHECK("unaligned offset / stride, unknown format, nothing to do, too long: refused",
          !n48sin_plan(31, 'f', 4, 32, 4096, 2, 96, 4, R, G, &p) && !n48sin_plan(31, 'f', 4, 32, 4096, 0, 18, 4, R, G, &p) && !n48sin_plan(9, 'f', 4, 32, 4096, 0, 16, 4, R, G, &p) &&
          !n48sin_plan(31, 'f', 4, 32, 4096, 0, 32, 0, R, G, &p) && !n48sin_plan(31, 'f', 4, 32, 4096, 0, 0, 4, R, G, &p) && !n48sin_plan(31, 'f', 4, 32, 8192, 0, 32, 4, 4096, G, &p) && !n48sin_plan(31, 'f', 4, 32, 4096, 0, 32, 129, R, 2, &p) && !n48sin_plan(31, 'f', 4, 16, 4096, 0, 32, 4, R, G, &p));
    CHECK("the elements of an indirect dispatch", n48sin_elements(100, 4, 32, 16, 1000) == 3 && n48sin_elements(100, 90, 32, 16, 1000) == 0 && n48sin_elements(100, 200, 32, 16, 1000) == 0 && n48sin_elements(1 << 20, 0, 16, 16, 50) == 50 && !n48sin_elements(100, 0, 0, 16, 9));

    // against the definition, on random layouts
    srand(320); int bad = 0, oob = 0, some = 0, tail = 0;
    for (int t = 0; t < 20000; t++) {
        const uint32_t words = 1 + rand() % 300, fmt = 28 + rand() % 12, off = (rand() % 340) * 4, stride = (1 + rand() % 12) * 4, count = 1 + rand() % 200; const char kind = "fui"[rand() % 3]; const uint32_t sc = 1 + rand() % 4, wo = sc == 3 ? 4 : sc;
        uint32_t s[300]; for (uint32_t i = 0; i < words; i++) s[i] = (uint32_t)rand() + 1u;
        if (!n48sin_plan(fmt, kind, sc, 32, words * 4, off, stride, count, R, G, &p)) { bad++; continue; }
        uint32_t d[260 * 4]; memset(d, 0xcd, sizeof d); run(&p, s, words, d, &oob); some++;
        const uint32_t c = (fmt - 28) % 4 + 1;
        for (uint32_t i = 0; i < 260; i++) {
            uint32_t e[4] = { 0, 0, 0, 0 };
            if (i >= count) memset(e, 0xcd, 16);
            else if ((uint64_t)off + (uint64_t)i * stride + c * 4 <= words * 4) { memcpy(e, (const char *)s + off + i * stride, c * 4); if (c < 4) e[3] = kind == 'f' ? 0x3f800000u : 1u; }
            else tail++;
            if (memcmp(e, d + i * wo, wo * 4)) bad++;
        }
    }
    CHECK("20000 random layouts gather what Metal defines", !bad && !oob && some == 20000 && tail > 1000);
    // the shader's types and the packing of a converted copy
    uint8_t c, b;
    CHECK("types", n48sin_type("float", &c, &b) && c == 1 && b == 32 && n48sin_type("float2", &c, &b) && c == 2 && n48sin_type("uint4", &c, &b) && c == 4 && b == 32 && n48sin_type("int3", &c, &b) && c == 3 &&
          n48sin_type("half2", &c, &b) && c == 2 && b == 16 && n48sin_type("ushort", &c, &b) && c == 1 && b == 16 && n48sin_type("uchar4", &c, &b) && c == 4 && b == 8 &&
          !n48sin_type("float4x4", &c, &b) && c == 4 && b == 32 && !n48sin_type("matrix", &c, &b) && !n48sin_type(NULL, &c, &b) && !n48sin_type("float5", &c, &b));
    int hb = 0;   // every half goes there and back, the values between go to the nearest
    for (uint32_t h = 0; h < 0x7c00u; h++) {
        const uint32_t ex = h >> 10, mn = h & 0x3ffu; const float f = ex ? (float)(1024u + mn) * (ex >= 25u ? (float)(1u << (ex - 25u)) : 1.0f / (float)(1u << (25u - ex))) : (float)mn / 16777216.0f;
        if (n48sin_half(f) != h || n48sin_half(-f) != (h | 0x8000u)) hb++;
        if (h && h < 0x7bffu) { uint32_t u; memcpy(&u, &f, 4); u++; float g; memcpy(&g, &u, 4); if (n48sin_half(g) != h) hb++; }
    }
    CHECK("half floats", !hb && n48sin_half(65520.0f) == 0x7c00u && n48sin_half(65519.0f) == 0x7bffu && n48sin_half(1e-9f) == 0);
    const float fv[4] = { 1, -2, 0.5f, 1 }; uint32_t v4[4]; memcpy(v4, fv, 16); uint8_t o[16]; const uint16_t hv[4] = { 0x3c00, 0xc000, 0x3800, 0x3c00 }; const uint32_t iv[4] = { 1, 0xfffffffeu, 300, 1 };
    CHECK("packing", n48sin_pack(v4, 'f', 2, 32, o) == 8 && !memcmp(o, fv, 8) && n48sin_pack(v4, 'f', 3, 32, o) == 16 && !memcmp(o, fv, 16) && n48sin_pack(v4, 'f', 3, 16, o) == 8 && !memcmp(o, hv, 8) &&
          n48sin_pack(iv, 'i', 2, 16, o) == 4 && o[2] == 0xfe && o[3] == 0xff && n48sin_pack(iv, 'u', 3, 8, o) == 4 && o[1] == 0xfe && o[2] == 44);
    CHECK("the shader is SPIR-V", n48_singather_spv[0] == 0x07230203u && sizeof n48_singather_spv > 400);

    char *src = n48_bundle_source(argc > 1 ? argv[1] : ".");
    CHECK("bundle source read", src != NULL);
    if (src) {
        CHECK("the attribute is looked up by its number, not by the slot", strstr(src, "MTLAttributeDescriptor *ad = _sin.attributes[at];") && !strstr(src, "_sin.attributes[a]"));
        CHECK("both kinds of dispatch bind the stage inputs", strstr(src, "indirect:NO saved:saved]") && strstr(src, "indirect:YES saved:saved]"));
        CHECK("the numbers come from the AIR of the function the application gave", strstr(src, "[self n48SinLocate:fn320 params:sp320]") != NULL);
        free(src);
    }
    printf("%s\n", fails ? "FAILED" : "all passed"); return fails != 0;
}
