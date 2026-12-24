// Host test for the undervolt / lower power limit (src/amd/n48_tune_pure.h, 0.1.198): the NVRAM text, the board's own limits, the driver's floor, the
// payload (one table together with the fan fields), the full read / upload / readback protocol against a mock firmware, and the run marker.
//   tests/run_tests.sh --only tune_test
#include "../../src/amd/n48_fan_apply.h"
#include "../../src/amd/n48_tune_pure.h"
#include "../../src/amd/smu_dp_model_limits.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>

static int checks = 0, fails = 0;
#define CHECK(c, what) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); } } while (0)
namespace f = n48fan;
using namespace n48tune;

struct Card {
    uint8_t combo[n48zero::ComboBytes], od[f::OdBytes], window[n48odprobe::RawBytes], last[f::OdBytes]{};
    uint64_t clock = 1000, serial = 1; int uploads = 0; uint32_t answer = 1; bool ignore = false, touchesOther = false, movesMirror = false;
    Card() { std::memcpy(combo, n48zero::KnownCombo, sizeof combo); std::memcpy(od, n48zero::KnownOd, sizeof od); }
};
struct IO {
    Card &c; uint64_t epoch = 7; bool staged = false; uint8_t pending[f::OdBytes]{};
    uint64_t now() { return c.clock += 50; }
    uint64_t serial() { return c.serial; }
    bool owns(uint64_t e) { return e == epoch; }
    bool pause(uint64_t us, uint64_t deadline) { c.clock += us; return c.clock < deadline; }
    bool prepare(uint32_t byte, uint32_t bytes) { std::memset(c.window, int(byte), bytes); return true; }
    bool transfer(uint32_t table, uint64_t end, n48board::Reply &out) {
        out = {}; out.sent = 1; if (now() >= end) return false; ++c.serial; out.response = 1;
        if (table == 1) std::memcpy(c.window, c.combo, sizeof c.combo); else std::memcpy(c.window, c.od, f::OdBytes);
        return true;
    }
    bool copy(uint8_t *dst, uint32_t bytes) { std::memcpy(dst, c.window, bytes); return true; }
    bool available() { return true; }
    bool stage(const uint8_t *src, uint32_t bytes) { std::memcpy(pending, src, bytes); staged = true; return true; }
    bool upload(uint64_t end, n48board::Reply &out) {
        out = {}; if (!staged || now() >= end) return false;
        staged = false; out.sent = 1; ++c.serial; ++c.uploads; out.response = c.answer; std::memcpy(c.last, pending, f::OdBytes);
        if (c.ignore || c.answer != 1) return true;
        const uint32_t m = f::u32(pending);
        if (m & (1u << BitVf)) std::memcpy(c.od + OdVolt, pending + OdVolt, 12);
        if (m & (1u << BitPpt)) std::memcpy(c.od + OdPpt, pending + OdPpt, 2);
        if (m & (1u << f::BitFanCurve)) { c.od[f::OdFanMode] = pending[f::OdFanMode]; std::memcpy(c.od + f::OdPwm, pending + f::OdPwm, 12); }
        if (m & (1u << f::BitZeroFan)) c.od[f::OdZero] = pending[f::OdZero];
        c.od[84] = 0x10;                                  // GfxclkFmaxVmax moves by itself (dynamicField)
        if (c.movesMirror) c.od[72] ^= 4;                // GfxclkFullCtrlMode follows the highest clock
        if (c.touchesOther) c.od[16] ^= 1;                // the firmware changed a field nobody asked for
        return true;
    }
};
static n48odprobe::Report capture(Card &c) { n48odprobe::Report r; IO io{c}; n48odprobe::capture(io, r, {0x685000, 0x33, 0x40000000, 1u << 29, 0, 0, 7}); return r; }
static Reason text(const char *s, Request &r) { return parse(s, std::strlen(s), r); }

int main() {
    // --- the text ---
    Request r;
    CHECK(text("50:10", r) == Reason::None && r.uvMv == 50 && r.pptCut == 10, "50:10");
    CHECK(text("0:0", r) == Reason::NoRequest && !r.any(), "0:0 = stock");
    CHECK(text("0:15", r) == Reason::None && r.uvMv == 0 && r.pptCut == 15, "power only");
    { const char s[] = "50:10"; CHECK(parse(s, sizeof s, r) == Reason::None && r.uvMv == 50, "trailing NUL"); }
    for (const char *bad : {"", "50", ":", "50:", ":10", "-50:10", "50:-10", "50 :10", "50:10 ", "50:10:", "50:10:1:", "50:10:1:1:1", "+50:10", "50:+", "50:+:1", "50:++1", "50:10:1:+1", "50:10:1:-1", "50:10:1:0040", "50:10:0500", "50:10:-1", "50:10:x", "50:10:100 ", "::", "50::100", "0050:10", "50.5:10", "x", "50;10"})
        CHECK(text(bad, r) == Reason::Format && !r.any(), "malformed: no request");
    CHECK(parse(nullptr, 5, r) == Reason::Format, "null");
    CHECK(text("50:10:100", r) == Reason::None && r.uvMv == 50 && r.pptCut == 10 && r.clkCut == 100, "the three-part form");
    CHECK(text("0:0:275", r) == Reason::None && r.clkCut == 275 && !r.uvMv && text("0:0:0", r) == Reason::NoRequest && !r.any(), "clock only / all stock");
    CHECK(text("50:10", r) == Reason::None && r.clkCut == 0, "the two-part form asks for no clock change");
    CHECK(text("30:+10:+100:40", r) == Reason::None && r.uvMv == 30 && r.pptCut == -10 && r.clkCut == -100 && r.memUp == 40, "above stock: power, clock and memory");
    CHECK(text("0:+10", r) == Reason::None && r.pptCut == -10 && text("0:0:0:20", r) == Reason::None && r.memUp == 20 && r.any() && text("0:+0:+0:0", r) == Reason::NoRequest, "one of them alone; +0 is stock");
    { const char s[] = "50:10:100"; CHECK(parse(s, sizeof s, r) == Reason::None && r.clkCut == 100, "trailing NUL"); }

    // --- the board's own limits (the real RX 9070 XT table) ---
    const f::Limits fl = f::locateLimits(n48zero::KnownCombo, n48zero::ComboBytes);
    const Limits L = limits(fl, n48zero::KnownCombo);
    CHECK(L.valid && L.volt && L.ppt && L.voltMin == -200 && L.voltMax == 0 && L.pptMin == -30 && L.pptMax == 10, "9070 XT: -200..0 mV, -30..+10 %");
    CHECK(maxUv(L) == 120 && maxCut(L) == 30, "this driver: at most 120 mV and 30 % lower");
    CHECK(L.clk && L.clkMin == -500 && L.clkMax == 1000 && maxClk(L) == 500, "9070 XT: the highest clock -500..+1000 MHz");
    CHECK(maxPptUp(L) == 10 && maxClkUp(L) == 300, "above stock: the board's +10 %, this driver's +300 MHz");
    CHECK(L.mem && L.memMax == 1500 && memStock(n48zero::KnownOd) == 1259 && maxMemUp(L, n48zero::KnownOd) == 141, "memory: 1259 MHz, the board allows 1500, this driver 1400");
    { uint8_t o[f::OdBytes]; std::memcpy(o, n48zero::KnownOd, sizeof o); put16(o + OdMemMax, 1500); CHECK(memStock(o) == 0 && maxMemUp(L, o) == 0, "a memory clock this driver does not know"); f::Limits a = fl; a.mask &= ~(1u << BitMem); CHECK(!limits(a, n48zero::KnownCombo).mem, "a board without the memory feature"); }
    { f::Limits a = fl; a.mask &= ~(1u << BitClk); CHECK(!limits(a, n48zero::KnownCombo).clk && maxClk(limits(a, n48zero::KnownCombo)) == 0, "a board without the clock feature"); }
    CHECK(boardWatts(fl, n48zero::KnownCombo, n48zero::ComboBytes) == 304, "its power limit: 304 W");
    CHECK(boardWatts(f::Limits{}, n48zero::KnownCombo, n48zero::ComboBytes) == 0 && boardWatts(fl, nullptr, n48zero::ComboBytes) == 0 && boardWatts(fl, n48zero::KnownCombo, fl.offset + 840) == 0, "no limits, no table, a short table: no watts");
    { uint8_t c[n48zero::ComboBytes]; for (const auto &x : {std::pair<uint32_t, int>{CustomSkuFromLimits, 0}, {CustomSkuFromLimits, 700}, {CustomSkuFromLimits, 341}, {CustomSkuFromLimits, 150}, {CustomSkuFromLimits + 20, 0}, {CustomSkuFromLimits + 22, 300}}) {
        std::memcpy(c, n48zero::KnownCombo, sizeof c); put16(c + fl.offset + x.first, x.second); CHECK(boardWatts(fl, c, sizeof c) == 0, "another layout: no watts, not a wrong number"); } }
    CHECK(!limits(f::Limits{}, n48zero::KnownCombo).valid && maxUv(Limits{}) == 0 && maxCut(Limits{}) == 0, "no limits: nothing allowed");
    { f::Limits a = fl; a.mask &= ~1u; CHECK(!limits(a, n48zero::KnownCombo).volt, "a board without the voltage feature"); a = fl; a.mask &= ~8u; CHECK(!limits(a, n48zero::KnownCombo).ppt, "a board without the power feature"); }
    { uint8_t c[n48zero::ComboBytes]; std::memcpy(c, n48zero::KnownCombo, sizeof c); put16(c + fl.offset + LimVolt + 6, -40);
      const Limits a = limits(fl, c); CHECK(a.voltMin == -40 && maxUv(a) == 40, "the tightest zone counts");
      put16(c + fl.offset + LimVolt, 5); CHECK(!limits(fl, c).volt, "a minimum above zero is no undervolt range");
      put16(c + fl.offset + LimPpt, -90); CHECK(!limits(fl, c).ppt, "an absurd power range is refused"); }

    // --- validation ---
    const uint8_t *od = n48zero::KnownOd;
    auto v = [&](uint32_t mv, uint32_t cut, const Limits &l, const uint8_t *o) { Request q; q.uvMv = mv; q.pptCut = int(cut); return validate(q, l, o); };
    CHECK(v(0, 0, L, od) == Reason::NoRequest && v(50, 10, L, od) == Reason::None && v(120, 30, L, od) == Reason::None, "inside");
    CHECK(v(121, 0, L, od) == Reason::Range && v(0, 31, L, od) == Reason::Range && v(999, 0, L, od) == Reason::Range, "outside");
    CHECK(v(50, 0, Limits{}, od) == Reason::Limits && v(50, 0, L, nullptr) == Reason::Od, "no limits / no table");
    { uint8_t o[f::OdBytes]; std::memcpy(o, od, sizeof o); put16(o + OdVolt + 4, -10); CHECK(v(50, 0, L, o) == Reason::Od, "already tuned voltage"); std::memcpy(o, od, sizeof o); put16(o + OdPpt, 5); CHECK(v(50, 0, L, o) == Reason::Od, "already tuned power"); std::memcpy(o, od, sizeof o); put16(o + OdClk, 50); CHECK(v(50, 0, L, o) == Reason::Od, "already tuned clock"); }
    { Request q; q.clkCut = 500; CHECK(validate(q, L, od) == Reason::None, "clock inside"); q.clkCut = 501; CHECK(validate(q, L, od) == Reason::Range, "clock outside"); q.clkCut = -300; CHECK(validate(q, L, od) == Reason::None, "clock up"); q.clkCut = -301; CHECK(validate(q, L, od) == Reason::Range, "clock too far up"); q.clkCut = 0; q.pptCut = -10; CHECK(validate(q, L, od) == Reason::None, "power up"); q.pptCut = -11; CHECK(validate(q, L, od) == Reason::Range, "power above the board's limit"); q.pptCut = 0; q.memUp = 141; CHECK(validate(q, L, od) == Reason::None, "memory up"); q.memUp = 142; CHECK(validate(q, L, od) == Reason::Range, "memory too far up"); { Limits b = L; b.mem = false; q.memUp = 10; CHECK(validate(q, b, od) == Reason::Unsupported, "memory not offered (RX 9060 XT)"); } q.memUp = 0; Limits a = L; a.clk = false; q.clkCut = 50; CHECK(validate(q, a, od) == Reason::Unsupported, "clock not offered"); }

    // --- the payload: only the asked fields and their bits, never above stock ---
    for (uint32_t mv = 0; mv <= kMaxUvMv; mv += 5) for (uint32_t cut = 0; cut <= kMaxPptCut; cut += 5) {
        Request q; q.uvMv = mv; q.pptCut = int(cut); uint8_t p[f::OdBytes]; (void)f::build(f::Request{}, od, p); add(q, p);
        bool rest = true; for (uint32_t i = 4; i < f::OdBytes; ++i) if (!(i >= OdVolt && i < OdVolt + 12) && i != OdPpt && i != OdPpt + 1 && p[i] != od[i]) rest = false;
        bool zones = true; for (uint32_t i = 0; i < Zones; ++i) if (s16(p + OdVolt + 2 * i) != -int(mv)) zones = false;
        CHECK(rest && zones && s16(p + OdPpt) == -int(cut) && bounded(p) && f::u32(p) == ((mv ? 1u : 0u) | (cut ? 8u : 0u)), "payload");
    }
    { uint8_t p[f::OdBytes]; std::memcpy(p, od, sizeof p); put16(p + OdVolt + 10, 1); CHECK(!bounded(p), "a raised zone is caught"); std::memcpy(p, od, sizeof p); put16(p + OdPpt, 16); CHECK(!bounded(p), "a power limit above the bound is caught"); std::memcpy(p, od, sizeof p); put16(p + OdClk, 301); CHECK(!bounded(p), "a clock above the bound is caught"); put16(p + OdClk, 0); p[1] = 2; put16(p + OdMemMax, 1401); CHECK(!bounded(p), "a memory clock above the bound is caught"); p[1] = 0; CHECK(bounded(p), "a memory clock that is not sent is not judged"); put16(p + OdClk, -501); CHECK(!bounded(p), "a clock below the floor is caught"); }
    { Request q; q.clkCut = 275; uint8_t p[f::OdBytes]; (void)f::build(f::Request{}, od, p); add(q, p); CHECK(f::u32(p) == 1u << BitClk && s16(p + OdClk) == -275 && s16(p + OdVolt) == 0 && s16(p + OdPpt) == 0, "the clock alone: its bit and its field"); }
    { Request q; q.uvMv = 30; q.pptCut = -10; q.clkCut = -100; q.memUp = 41; uint8_t p[f::OdBytes]; (void)f::build(f::Request{}, od, p); add(q, p); CHECK(f::u32(p) == 0x309u && s16(p + OdVolt) == -30 && s16(p + OdPpt) == 10 && s16(p + OdClk) == 100 && f::u16(p + OdMemMax) == 1300 && f::u16(p + 28) == f::u16(od + 28) && bounded(p), "above stock: four bits, four fields, the lowest memory clock stays"); }

    // --- the protocol: with a fan curve in the same single upload ---
    auto run = [&](Card &c, bool fan, n48zero::Report &z) {
        auto cap = capture(c); f::Request fr; if (fan) { const char s[] = "56:30,66:37,76:46,84:62,90:85"; (void)f::parseCurve(s, sizeof s - 1, fr); }
        uint8_t p[f::OdBytes]; (void)f::build(fr, cap.samples[2].raw, p); Request q; q.uvMv = 50; q.pptCut = 10; add(q, p);
        IO io{c}; return f::apply(io, z, cap, p, n48zero::QueryUs, f::SettingsBytes);
    };
    { Card c; n48zero::Report z; CHECK(run(c, true, z) && f::confirmed(z) && c.uploads == 1 && s16(c.od + OdVolt + 10) == -50 && s16(c.od + OdPpt) == -10 && c.od[f::OdFanMode] == 1 && c.od[f::OdPwm + 4] == 85,
        "undervolt + power + fan curve: one upload, read back twice"); CHECK(f::u32(c.last) == ((1u << BitVf) | (1u << BitPpt) | (1u << f::BitFanCurve)), "its mask"); }
    { Card c; n48zero::Report z; CHECK(run(c, false, z) && f::confirmed(z) && c.uploads == 1 && c.od[f::OdFanMode] == n48zero::KnownOd[f::OdFanMode], "without a fan request the fan stays the firmware's"); }
    { Card c; c.answer = 0xfe; n48zero::Report z; CHECK(run(c, false, z) && !f::confirmed(z) && c.uploads == 1, "refused by the firmware: not in force, not repeated"); }
    { Card c; c.ignore = true; n48zero::Report z; CHECK(!run(c, false, z) && !f::confirmed(z) && c.uploads == 1, "accepted but not in the readback: a fault, not in force"); }
    { Card c; c.touchesOther = true; n48zero::Report z; CHECK(!run(c, false, z) && !f::confirmed(z), "another setting moved: a fault, not in force"); }
    { Card c; c.movesMirror = true; n48zero::Report z; CHECK(run(c, true, z) && f::confirmed(z), "a value the firmware derives itself moved: in force"); }

    // --- the clock the displays are held on (smu_dp_model_limits.h) ---
    { using namespace n48thermalmodel;
      uclkStock(); CHECK(uclkFloor(1258) && !uclkFloor(1300) && uclkMeasured(1258) && uclkMeasured(1259) && !uclkMeasured(1260) && !uclkMeasured(1257) && !uclkRaised(), "stock: exactly as before");
      uclkTableTop(1300); CHECK(uclkFloor(1258) && !uclkFloor(1300), "a level table that shows another clock without a raise: refused as before");
      uclkRaise(1259); CHECK(!uclkRaised(), "the stock value is no raise");
      uclkRaise(1300); uclkTableTop(1300); CHECK(uclkFloor(1300) && !uclkFloor(1258) && uclkMeasured(1300) && uclkMeasured(1299) && uclkMeasured(1301) && uclkMeasured(1294) && !uclkMeasured(1293) && !uclkMeasured(1302) && !uclkMeasured(1258), "raised, the table shows it");
      uclkRaise(1300); uclkTableTop(1258); CHECK(uclkFloor(1258) && uclkMeasured(1300) && !uclkMeasured(1258), "raised, the table keeps 1258: the card must run at the raised level");
      uclkRaise(1300); uclkTableTop(1400); CHECK(uclkFloor(1258) && !uclkFloor(1400), "a table entry above the request is not taken");
      uclkStock(); CHECK(uclkFloor(1258) && uclkMeasured(1258), "the next start"); }

    // --- the run marker ---
    CHECK(decide(false, "1", 1) == Start::None, "no request: the marker is not looked at");
    CHECK(decide(true, "", 0) == Start::Apply && decide(true, "0", 1) == Start::Apply && decide(true, "0\0", 2) == Start::Apply, "first time / ended normally");
    CHECK(decide(true, "1", 1) == Start::Hold && decide(true, "2", 1) == Start::Hold && decide(true, "00", 2) == Start::Hold && decide(true, "x", 1) == Start::Hold, "crashed / held / unknown");
    CHECK(finishMark('1', true, false) == '0' && finishMark('1', true, true) == '2' && finishMark('1', false, true) == '0', "a normal end");
    CHECK(finishMark('2', false, false) == '\0' && finishMark('\0', false, false) == '\0' && finishMark('2', true, true) == '\0', "held or never tuned: nothing is written");
    {   // boots in a row: the marker as the driver writes it
        char m = '0'; auto boot = [&](bool endsNormally, bool hang) { const Start s = decide(true, &m, 1); if (s == Start::Hold) { m = '2'; return false; } m = '1'; if (endsNormally) { const char e = finishMark(m, true, hang); if (e) m = e; } return true; };
        CHECK(boot(true, false) && boot(true, false), "two normal sessions are both tuned");
        CHECK(boot(false, false), "the third one freezes"); CHECK(!boot(true, false) && !boot(true, false), "after it the card stays at stock until the user saves again");
        m = '0'; CHECK(boot(true, true) && !boot(true, false), "a GPU hang and a normal restart: held as well");
    }
    std::printf("tune: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
