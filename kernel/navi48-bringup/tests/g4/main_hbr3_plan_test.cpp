// Main HBR3 (dcn/navi48_main_hbr3.h, issue #46): which rates need the faster link, from made-up EDIDs without a serial number: a 2560x1440
// 180 Hz monitor (its fast rates in a DisplayID block), the same with an 8 bpc stream, a 60 Hz one, and the Dell AW3423DWF's timings.
// Every row is planned with AMD's display model at the raised clocks, and every change between two rows is built as the kernel builds it.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "navi48_main_hbr3_plan.h"
#include "dcn41_allow.h"
using namespace n48hbr3;
static n48dml_mem mem{ [](unsigned long n) { return calloc(1, n); }, [](void *p, unsigned long) { free(p); } };
static uint32_t gFreq = 900000, gBpc = 10;
static bool plan(const Edid::DetailedTiming &t, n48dp2r::Image &img) { static n48dml_out o; o = {}; return model(t, gBpc, gFreq, gFreq, mem, o, img); }
static void sum(uint8_t *b) { uint8_t s = 0; for (int i = 0; i < 127; ++i) s += b[i]; b[127] = (uint8_t)(0u - s); }
struct T { uint32_t khz, ha, hb, hfp, hs, va, vb, vfp, vs; };
static void dtd(uint8_t *d, const T &t) {
    const uint32_t c = t.khz / 10u;
    d[0] = c & 0xff; d[1] = c >> 8; d[2] = t.ha & 0xff; d[3] = t.hb & 0xff; d[4] = (uint8_t)(((t.ha >> 8) << 4) | (t.hb >> 8));
    d[5] = t.va & 0xff; d[6] = t.vb & 0xff; d[7] = (uint8_t)(((t.va >> 8) << 4) | (t.vb >> 8));
    d[8] = t.hfp & 0xff; d[9] = t.hs & 0xff; d[10] = (uint8_t)(((t.vfp & 15u) << 4) | (t.vs & 15u));
    d[11] = (uint8_t)(((t.hfp >> 8) << 6) | ((t.hs >> 8) << 4) | ((t.vfp >> 4) << 2) | (t.vs >> 4));
    d[12] = 0x55; d[13] = 0x50; d[14] = 0x21; d[17] = 0x1e;
}
static void did(uint8_t *d, const T &t) {      // DisplayID Type I: 10 kHz steps, every field minus one
    const uint32_t c = t.khz / 10u - 1u;
    auto p = [&](int i, uint32_t v) { d[i] = (v - 1u) & 0xff; d[i + 1] = ((v - 1u) >> 8) & 0xff; };
    d[0] = c & 0xff; d[1] = (c >> 8) & 0xff; d[2] = (c >> 16) & 0xff; d[3] = 0x80;
    p(4, t.ha); p(6, t.hb); p(8, t.hfp); p(10, t.hs); p(12, t.va); p(14, t.vb); p(16, t.vfp); p(18, t.vs); d[9] |= 0x80;
}
// base block (preferred timing), a CTA block with HDR metadata + BT.2020 RGB and `cta` timings, a DisplayID block with `id` timings
static std::vector<uint8_t> edid(uint8_t m0, uint8_t m1, uint8_t p0, uint8_t p1, const T &pref, const std::vector<T> &cta, const std::vector<T> &id) {
    std::vector<uint8_t> e(384, 0);
    uint8_t *b = e.data(); const uint8_t hdr[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    memcpy(b, hdr, 8); b[8] = m0; b[9] = m1; b[10] = p0; b[11] = p1; b[18] = 1; b[19] = 4; b[20] = 0xb5; b[21] = 80; b[22] = 33; b[24] = 0x0a;
    dtd(b + 54, pref); for (int k = 1; k < 4; ++k) b[54 + 18 * k + 3] = 0x10;
    b[126] = 2; sum(b);
    uint8_t *x = b + 128; x[0] = 2; x[1] = 3; x[2] = 12;
    const uint8_t blocks[8] = { 0xe3, 0x05, 0x80, 0x00, 0xe3, 0x06, 0x05, 0x01 }; memcpy(x + 4, blocks, 8);
    unsigned at = 12; for (const T &t : cta) { dtd(x + at, t); at += 18; }
    sum(x);
    uint8_t *y = b + 256; y[0] = 0x70; y[1] = 0x13; y[2] = (uint8_t)(3u + 20u * id.size()); y[5] = 0x03; y[7] = (uint8_t)(20u * id.size());
    for (size_t i = 0; i < id.size(); ++i) did(y + 8 + 20 * i, id[i]);
    uint8_t s = 0; for (unsigned i = 1; i < 5u + y[2]; ++i) s += y[i]; y[5 + y[2]] = (uint8_t)(0u - s);
    sum(y);
    return e;
}
static const T k1440_60{ 241500, 2560, 160, 48, 32, 1440, 41, 3, 5 }, k1440_120{ 497750, 2560, 160, 48, 32, 1440, 85, 3, 5 }, k1440_144{ 604250, 2560, 160, 48, 32, 1440, 103, 3, 5 },
               k1440_165{ 699750, 2560, 160, 48, 32, 1440, 119, 3, 5 }, k1440_180{ 769000, 2560, 160, 48, 32, 1440, 131, 3, 5 }, k1440_240{ 995520, 2560, 160, 48, 32, 1440, 85, 3, 5 };
static const T kUw60{ 319750, 3440, 160, 48, 32, 1440, 41, 3, 10 }, kUw100{ 538370, 3440, 126, 48, 32, 1440, 70, 3, 10 }, kUw165{ 1019280, 3440, 160, 48, 32, 1440, 276, 3, 10 };

struct Built { n48dp2r::Table tb; uint32_t mask; };
static Built table(const std::vector<uint8_t> &e, uint32_t bpc) {      // as mainRatesInit
    static Built r; r = {}; gBpc = bpc;
    Edid::DetailedTiming boot{}; assert(Edid::preferredTiming(e.data(), e.size(), boot));
    n48dp2m::build_modes_base(e.data(), (uint32_t)e.size(), boot, H2, plan, r.tb, 0u, true);
    r.mask = append(r.tb, 15u, e.data(), (uint32_t)e.size(), bpc, plan);
    return r;
}
static uint32_t rowOf(const n48dp2r::Table &tb, uint32_t khz) { for (uint32_t i = 0; i < tb.n; ++i) if (tb.m[i].t.pixelClockKHz == khz) return tb.m[i].id; return 0; }

// Every change of the table as mainRateSet builds it: to or from an HBR3 row the depth, the DIG input mode, the place of the training and the allow-list.
static unsigned changes(const Built &r, uint32_t bpc) {
    n48dp2r::Image boot{}; assert(plan(r.tb.m[0].t, boot));
    unsigned made = 0;
    for (uint32_t from = 1; from <= r.tb.n; ++from) for (uint32_t to = 1; to <= r.tb.n; ++to) {
        if (from == to || (liveMode(from, r.mask) && liveMode(to, r.mask))) continue;      // one HBR3 row to another goes by the boot mode
        const bool entering = liveMode(to, r.mask), crossing = entering || liveMode(from, r.mask);
        ModeSet::Plan scratch{}; n48dp2r::Plan p{};
        const auto why = n48dp2r::build(r.tb, to, from, 720000000u, clockFor(to, r.mask, H2), &boot, 1u, scratch, p, nullptr, 0u, 0u, 4u, entering);
        assert(why == n48dp2r::Why::Ok);
        if (entering && p.pix_khz >= 720000u) {      // without the switch the builder refuses the row, as before
            n48dp2r::Plan q{}; ModeSet::Plan s2{}; assert(n48dp2r::build(r.tb, to, from, 720000000u, H3, &boot, 1u, s2, q, nullptr, 0u, 0u, 4u) == n48dp2r::Why::Clock);
        }
        if (entering) { n48dp2r::Plan q{}; ModeSet::Plan s2{}; assert(n48dp2r::build(r.tb, to, from, 720000000u, H2, &boot, 1u, s2, q, nullptr, 0u, 0u, 4u, true) == n48dp2r::Why::Clock); }
        if (!crossing) continue;
        assert(n48maindepth::depth_steps(p, 1u, bpc));
        const unsigned before = p.count;
        assert(pixelMode(p, 720000u) && p.count == before + 1u && !pixelMode(p, 720000u));      // once, never twice
        const uint32_t code = ppcCode(pixPerCycle(p.pix_khz, 720000u)); assert(code == (p.pix_khz > 720000u ? 1u : 0u));
        const auto R = n48dp2::regs(1);
        unsigned levels = 0, interval = 0, gen = 0;
        for (unsigned k = 0; k < p.count; ++k) {
            const auto &s = p.steps[k].op; if (s.seg != 2u || s.op != ModeSet::Op::Update) continue;
            if (s.dword == R.kFifo0 && (s.mask & FifoLevelMask)) { assert(s.mask == (FifoLevelMask | FifoPpcMask) && s.value == (0x1cu | (code << 8))); ++levels; }
            if (s.dword == R.kVidTiming && s.mask == NIntervalMask) { assert(s.value == code << 14); interval = k; }
            if (s.dword == R.kVidTiming && s.mask == MnGen && s.value == MnGen) gen = k;
        }
        assert(levels == 2u && interval && gen == interval + 1u);
        assert(split(p));
        for (unsigned k = 0; k < p.count; ++k) {
            const auto &s = p.steps[k].op;
            if (s.op == ModeSet::Op::Write || s.op == ModeSet::Op::Update) assert(dcn41_allow_classify(n48dp2r::address(s), 0x80000, nullptr, nullptr) == DCN41_ALLOW_OK);
        }
        assert(p.dto_phase == (uint32_t)(uint64_t(p.pix_khz) * 1000u % 720000000u));
        assert(n48dp2m::std_link_khz(uint64_t(p.pix_khz) * 0x8000u / p.vid_m) == clockFor(to, r.mask, H2));      // what verify() reads back
        ++made;
    }
    return made;
}
int main() {
    // pixels per cycle and refusals
    assert(pixPerCycle(720000, 720000) == 1 && pixPerCycle(720001, 720000) == 2 && pixPerCycle(1440001, 720000) == 4 && pixPerCycle(1, 0) == 0);
    n48dp2r::Plan bad{}; bad.pix_khz = 1500000; assert(!pixelMode(bad, 720000)); bad.pix_khz = 858250; assert(!pixelMode(bad, 720000) && !split(bad));

    // 2560x1440, 180 Hz, 10 bpc: 144, 165 and 180 Hz need HBR3 (HBR2 carries 576 MHz); 240 Hz (995 MHz) is above the clock floors
    const auto qhd = edid(0x1e, 0x6d, 1, 2, k1440_60, { k1440_120, k1440_144 }, { k1440_165, k1440_180, k1440_240 });
    assert(edidOk(qhd.data(), 384) && !aw3423dwf(qhd.data(), 384) && candidates(qhd.data(), 384) == 3u);
    for (uint32_t f : { 900000u, 947368u }) {
        gFreq = f;
        const Built &r = table(qhd, 10u);
        const uint32_t a = rowOf(r.tb, 604250), b = rowOf(r.tb, 699750), c = rowOf(r.tb, 769000), d = rowOf(r.tb, 497750);
        assert(r.tb.n == 5u && a && b && c && d && !rowOf(r.tb, 995520) && r.mask == ((1u << a) | (1u << b) | (1u << c)));
        assert(clockFor(d, r.mask, H2) == H2 && clockFor(1, r.mask, H2) == H2 && clockFor(c, r.mask, H2) == H3);
        for (uint32_t i = 0; i < r.tb.n; ++i) assert(n48maindepth::row_bpc(r.tb.m[i].t.pixelClockKHz, clockFor(i + 1u, r.mask, H2), Lanes, 10u, false) == 10u);
        const unsigned n = changes(r, 10u); assert(n == 12u);
        printf("2560x1440 10 bpc at %u kHz: %u rows, HBR3 ids 0x%x, %u changes of the link built\n", f, r.tb.n, r.mask, n);
    }
    gFreq = 900000;
    {   // the same monitor with an 8 bpc stream: HBR2 carries 720 MHz, so only 180 Hz needs the faster link
        const Built &r = table(qhd, 8u); const uint32_t c = rowOf(r.tb, 769000);
        assert(c && r.mask == 1u << c && changes(r, 8u) == 6u + 2u * (r.tb.n - 4u));
        printf("2560x1440 8 bpc: %u rows, HBR3 ids 0x%x\n", r.tb.n, r.mask);
    }
    {   // the clocks of an ordinary boot: no row above HBR2 is planned, nothing is offered
        gFreq = 750000; const Built &r = table(qhd, 10u); assert(!r.mask && !rowOf(r.tb, 769000)); gFreq = 900000;
    }
    {   // a 60 / 120 Hz monitor: nothing needs HBR3
        const auto plain = edid(0x1e, 0x6d, 3, 4, k1440_60, { k1440_120 }, { k1440_120 });
        assert(edidOk(plain.data(), 384) && candidates(plain.data(), 384) == 0u && table(plain, 10u).mask == 0u);
    }
    {   // the Dell AW3423DWF: 165 Hz is above HBR3 at 10 bpc and above the floors at 8; its own row is natsukiro's 157 Hz
        const auto uw = edid(0x10, 0xac, 0x16, 0xa2, kUw60, { kUw100 }, { kUw165 });
        assert(aw3423dwf(uw.data(), 384) && candidates(uw.data(), 384) == 1u);
        const Built &r = table(uw, 10u); const uint32_t id = rowOf(r.tb, 858250);
        assert(id && r.tb.n == 3u && r.mask == 1u << id && !rowOf(r.tb, 1019280) && r.tb.m[id - 1u].t.refreshMilliHz() / 100u == 1570u);
        assert(changes(r, 10u) == 4u);
        auto other = uw; other[10] = 0x17; sum(other.data()); assert(edidOk(other.data(), 384) && !aw3423dwf(other.data(), 384) && !table(other, 10u).mask);
        printf("AW3423DWF: 157 Hz is id %u\n", id);
    }
    {   // a damaged EDID, a missing block, a table that is not the one the rules know
        auto x = qhd; x[200] ^= 1u; assert(!edidOk(x.data(), 384) && !candidates(x.data(), 384)); assert(!edidOk(qhd.data(), 256) && !edidOk(qhd.data(), 0) && !edidOk(nullptr, 384));
        n48dp2r::Table t{}; assert(!append(t, 15u, qhd.data(), 384u, 10u, plan)); Built r = table(qhd, 10u); assert(!append(r.tb, 15u, qhd.data(), 384u, 12u, plan));
    }
    // where it may run at all
    assert(route(2, true, true, 1, false, false, 10240) && route(1, true, true, 1, false, false, 13824) && !route(0, true, true, 1, false, false, 10240) && !route(3, true, true, 1, false, false, 10240));
    assert(!route(2, false, true, 1, false, false, 10240) && !route(2, true, false, 1, false, false, 10240) && !route(2, true, true, 2, false, false, 10240) &&
           !route(2, true, true, 1, true, false, 10240) && !route(2, true, true, 1, false, true, 10240) && !route(2, true, true, 1, false, false, 0) && !route(2, true, true, 1, false, false, 10241));
    puts("main HBR3 plans: PASS");
}
