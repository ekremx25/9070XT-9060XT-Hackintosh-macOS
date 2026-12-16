// issue #15: the ASUS VG259QMR5A (1920x1080, 310 Hz) on an RX 9060 XT listed 240 Hz as its top rate. Its 310 Hz timing (about 700 MHz) can only be a
// DisplayID timing (an EDID detailed timing stops at 655.35 MHz); the table dropped it without a word because the display clock the card ran
// (620.689 MHz) does not carry it. Host test of navi48_main_why_pure.h: the reason is named, and with the Navi 44 floor at 750 MHz
// (NVRAM navi48-n44dispmhz=750) the same EDID lists 310 Hz on the same HBR2 x 4 link at 8 bpc.
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>
#include "navi48_main_why_pure.h"
static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; std::printf("FAIL %d %s\n", __LINE__, #x); } } while (0)
static void sum(uint8_t *b) { uint8_t s = 0; for (int i = 0; i < 127; ++i) s += b[i]; b[127] = (uint8_t)(0u - s); }
static void dtd(uint8_t *d, uint32_t khz, uint32_t ha, uint32_t hb, uint32_t va, uint32_t vb, uint32_t hfp, uint32_t hs, uint32_t vfp, uint32_t vs) {
    const uint32_t c = khz / 10u;
    d[0] = c & 0xff; d[1] = c >> 8; d[2] = ha & 0xff; d[3] = hb & 0xff; d[4] = (uint8_t)(((ha >> 8) << 4) | (hb >> 8));
    d[5] = va & 0xff; d[6] = vb & 0xff; d[7] = (uint8_t)(((va >> 8) << 4) | (vb >> 8));
    d[8] = hfp & 0xff; d[9] = hs & 0xff; d[10] = (uint8_t)(((vfp & 15u) << 4) | (vs & 15u));
    d[11] = (uint8_t)(((hfp >> 8) << 6) | ((hs >> 8) << 4) | ((vfp >> 4) << 2) | (vs >> 4));
    d[12] = 0x55; d[13] = 0x50; d[14] = 0x21; d[17] = 0x1e;
}
// one 20-byte DisplayID timing (all fields minus one); hpos / vpos = sync polarity
static void did(uint8_t *d, bool type7, uint32_t khz, uint32_t ha, uint32_t hb, uint32_t va, uint32_t vb, uint32_t hfp, uint32_t hs, uint32_t vfp, uint32_t vs, bool hpos, bool vpos, bool lace = false) {
    const uint32_t c = (type7 ? khz : khz / 10u) - 1u;
    auto p = [&](int i, uint32_t v) { d[i] = (v - 1u) & 0xff; d[i + 1] = ((v - 1u) >> 8) & 0xff; };
    d[0] = c & 0xff; d[1] = (c >> 8) & 0xff; d[2] = (c >> 16) & 0xff; d[3] = (uint8_t)(0x80u | (lace ? 0x10u : 0u));
    p(4, ha); p(6, hb); p(8, hfp); p(10, hs); p(12, va); p(14, vb); p(16, vfp); p(18, vs);
    if (hpos) d[9] |= 0x80; if (vpos) d[17] |= 0x80;
}
// a DisplayID extension block holding `n` timings of one type
static void didBlock(uint8_t *x, uint8_t version, bool type7, const uint8_t *timings, unsigned n) {
    std::memset(x, 0, 128); x[0] = 0x70; x[1] = version; x[2] = (uint8_t)(3u + 20u * n); x[3] = 0; x[4] = 0;
    x[5] = type7 ? 0x22 : 0x03; x[6] = 0; x[7] = (uint8_t)(20u * n); std::memcpy(x + 8, timings, 20u * n);
    uint8_t s = 0; for (unsigned i = 1; i < 5u + x[2]; ++i) s += x[i]; x[5 + x[2]] = (uint8_t)(0u - s);
    sum(x);
}
static void baseBlock(uint8_t *e, unsigned ext) {
    std::memset(e, 0, 128);
    const uint8_t hdr[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    std::memcpy(e, hdr, 8); e[8] = 0x1e; e[9] = 0x6d; e[18] = 1; e[19] = 4; e[20] = 0xb5; e[21] = 60; e[22] = 34; e[24] = 0x0a;
    dtd(e + 54, 148500u, 1920u, 280u, 1080u, 45u, 88u, 44u, 4u, 5u);                  // preferred: 1080p60, 2200 x 1125
    for (int k = 1; k < 4; ++k) e[54 + 18 * k + 3] = 0x10;
    e[126] = (uint8_t)ext; sum(e);
}
static uint32_t mOf(uint32_t pixKhz, uint32_t linkKhz) { return (uint32_t)((uint64_t)pixKhz * 0x8000u / linkKhz); }
// the kernel's main_plan (navi48_main_rate.inc) for a main display alone, at given display clocks (DISPCLK = DPPCLK = clkKhz)
static void *al(unsigned long n) { return std::calloc(1, n); }
static void fr(void *p, unsigned long) { std::free(p); }
static bool plan_at(const Edid::DetailedTiming &t, n48dp2r::Image &img, uint32_t clkKhz) {
    n48dml_stream s[2]; n48dml_clocks c{};
    s[0] = n48dml_stream{ t.hActive, t.vActive, t.hTotal(), t.vTotal(), t.hSyncOffset, t.vSyncOffset, t.hSyncWidth, t.pixelClockKHz, 1u, 0u, 0u, 8u, 2u };
    c = n48dml_clocks{ clkKhz, { clkKhz, clkKhz } };
    static n48dml_out o; const n48dml_mem mem = { al, fr };
    if (n48dml_run(s, 1u, &c, &mem, &o) != N48DML_OK || !n48dp2r::image_from_model(o.stream[0], t, img, clkKhz)) return false;
    c.det_kb[0] = n48dp2r::kPipe1DetKb; c.det_kb[1] = n48dp2r::kPipe1DetKb;
    return n48dml_run(s, 1u, &c, &mem, &o) == N48DML_OK && n48dp2r::top_ok(o.stream[0], clkKhz);
}
static bool has(const n48dp2r::Table &tb, uint32_t khz) { for (uint32_t i = 0; i < tb.n; ++i) if (tb.m[i].t.pixelClockKHz == khz) return true; return false; }
int main() {
    using namespace n48mainwhy;
    // base (1080p60) + CTA (120 Hz) + DisplayID 1.3 (240 Hz at 554.11 MHz, 310 Hz at 700.6 MHz, CVT-RB2-like 2000 x 1130)
    static uint8_t e[384]; std::memset(e, 0, sizeof(e));
    baseBlock(e, 2u);
    uint8_t *x = e + 128; x[0] = 2; x[1] = 3; x[2] = 4; x[3] = 0;
    dtd(x + 4, 297000u, 1920u, 280u, 1080u, 45u, 88u, 44u, 4u, 5u);                   // 120 Hz
    sum(x);
    uint8_t two[40];
    did(two, false, 554110u, 1920u, 160u, 1080u, 30u, 48u, 32u, 3u, 5u, true, false);        // 239.999 Hz, 2080 x 1110 (the tester's mode 3)
    did(two + 20, false, 700600u, 1920u, 80u, 1080u, 50u, 8u, 32u, 3u, 5u, true, false);     // 310 Hz, 2000 x 1130
    didBlock(e + 256, 0x13, false, two, 2u);
    const uint32_t len = sizeof(e);

    // every 1920x1080 timing is read, the 310 Hz one included
    uint32_t n = 0; bool saw310 = false;
    for_each_size_timing(e, len, 1920u, 1080u, true, [&](const Edid::DetailedTiming &t) { ++n; if (t.pixelClockKHz == 700600u) { saw310 = true; CHECK(t.refreshMilliHz() >= 309990u && t.refreshMilliHz() <= 310010u); } });
    CHECK(n == 4u && saw310);
    n = 0; for_each_size_timing(e, len, 1920u, 1080u, false, [&](const Edid::DetailedTiming &) { ++n; }); CHECK(n == 2u);    // not wide: no DisplayID

    // the tester's card: HBR2 x 4 (720000 kHz at 8 bpc), DISPCLK 620.689 MHz
    const uint32_t link = 540000u, lanes = 4u, linkMax8 = n48maindepth::link_max_khz(link, lanes, 8u);
    CHECK(linkMax8 == 720000u);
    CHECK(why(700600u, linkMax8, 620689u) == Why::Clock);
    CHECK(n44_floor_mhz(n48dp2hr::disp_need_khz(700600u)) > 700u && n44_floor_mhz(n48dp2hr::disp_need_khz(700600u)) <= 750u);
    CHECK(why(700600u, linkMax8, 750000u) == Why::Model);          // the clock carries it: what is left is the model's own judgement
    CHECK(why(730000u, linkMax8, 750000u) == Why::Link);           // above HBR2 x 4 at 8 bpc: no clock helps
    CHECK(why(554110u, linkMax8, 620689u) == Why::Model);          // 240 Hz: listed on the card, so the clock carries it

    // the table itself: the kernel's main_plan at 620.689 MHz has no 310 Hz row; at 750 MHz it has
    const Edid::DetailedTiming &base = [] { static Edid::DetailedTiming b{}; b.pixelClockKHz = 148500u; b.hActive = 1920u; b.hBlank = 280u; b.hSyncOffset = 88u; b.hSyncWidth = 44u;
                                            b.vActive = 1080u; b.vBlank = 45u; b.vSyncOffset = 4u; b.vSyncWidth = 5u; b.hSyncPositive = b.vSyncPositive = true; return b; }();
    static n48dp2r::Table lo, hi;
    n48dp2m::build_modes_base(e, len, base, link, [](const Edid::DetailedTiming &t, n48dp2r::Image &img) { return plan_at(t, img, 620689u); }, lo, 0u, true);
    n48dp2m::build_modes_base(e, len, base, link, [](const Edid::DetailedTiming &t, n48dp2r::Image &img) { return plan_at(t, img, 750000u); }, hi, 0u, true);
    CHECK(has(lo, 554110u) && !has(lo, 700600u));
    CHECK(has(hi, 554110u) && has(hi, 700600u));
    CHECK(n48maindepth::row_bpc(700600u, link, lanes, 12u, true) == 8u);    // listed at 8 bpc, as the tester's 240 Hz row
    std::printf("%s: %d checks, %d failed\n", bad ? "FAILED" : "main_why_test: all passed", checks, bad);
    return bad ? 1 : 0;
}
