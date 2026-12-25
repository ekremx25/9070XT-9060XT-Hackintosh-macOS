// Host test for settings changed while the system runs (src/amd/n48_tune_live_pure.h, 0.1.199) against a mock power firmware that takes what
// the mask names and puts every other feature back to stock, as the real one does (0.1.202; RX 9070 XT, 25 Dec 2026): the undervolt, the power limit and the fan curve, one at a time and together, back to stock, a busy
// mailbox at every step, a "no", no answer at every message, a table nobody knows, and the run marker after each of them.
//   tests/run_tests.sh --only tune_live_test
#include "../../src/amd/n48_fan_apply.h"
#include "../../src/amd/n48_tune_live_pure.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>

static int checks = 0, fails = 0;
#define CHECK(c, what) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); } } while (0)
namespace f = n48fan; namespace t = n48tune;
using namespace n48tunelive;

struct Card {
    uint8_t od[f::OdBytes], window[4096]; uint32_t mailbox = 1;      // the answer register
    int messages = 0, uploads = 0, settles = 0; uint32_t lastMask = 0;
    int busyAt = 0, silentAt = 0, noAt = 0; uint32_t no = 0xff;       // 1-based message numbers
    bool ignore = false, ignoreOnce = false, touchesOther = false, movesMirror = false, shortTable = false, keepsMask = false; int ownsLeft = -1; bool resetFanOnUpload = false;
    uint32_t clock[16] = {}; int floors = 0;      // the floors in force; an import drops them all (the worst a firmware could do)
    Card() { std::memcpy(od, n48zero::KnownOd, sizeof od); }
};
struct IO {
    Card &c;
    bool owns() { if (c.ownsLeft < 0) return true; if (!c.ownsLeft) return false; --c.ownsLeft; return true; }
    bool poison(uint8_t p) { if (!owns()) return false; std::memset(c.window, p, sizeof c.window); return true; }
    bool begin(Reply &r) {
        r = Reply{};
        if (c.mailbox != 1 || c.busyAt == c.messages + 1) return false;
        ++c.messages; r.sent = true;
        if (c.silentAt == c.messages) { c.mailbox = 0; return false; }
        if (c.noAt == c.messages) { c.mailbox = r.response = c.no; return false; }
        r.response = 1; return true;
    }
    void exportTable(Reply &r) { if (!begin(r)) return; std::memcpy(c.window, c.od, c.shortTable ? 120 : f::OdBytes); if (c.keepsMask) c.window[0] = uint8_t(c.lastMask), c.window[1] = uint8_t(c.lastMask >> 8); }
    void importTable(Reply &r) {
        if (!begin(r)) return;
        ++c.uploads; const uint8_t *p = c.window; const uint32_t m = f::u32(p); c.lastMask = m;
        std::memset(c.clock, 0, sizeof c.clock);
        if (c.ignore) return;
        for (const Group &g : kGroups) std::memcpy(c.od + g.at, ((m >> g.bit) & 1u ? p : n48zero::KnownOd) + g.at, g.bytes);
        CHECK((m & ~((1u << t::BitVf) | (1u << t::BitPpt) | (1u << t::BitClk) | (1u << f::BitFanCurve) | (1u << f::BitZeroFan))) == 0, "the memory clock is never named, nor anything unknown");
        if (c.ignoreOnce) { c.ignoreOnce = false; std::memcpy(c.od + t::OdVolt, n48zero::KnownOd + t::OdVolt, 12); }
        c.od[84] = uint8_t(c.od[84] + 1);                 // GfxclkFmaxVmax moves by itself
        if (c.touchesOther) c.od[16] ^= 1;
        if (c.movesMirror) c.od[72] ^= 4;                 // GfxclkFullCtrlMode follows the highest clock
        if (c.resetFanOnUpload) c.od[f::OdFanMode] = 0;
    }
    void floor(const Floor &x, Reply &r) { if (!begin(r)) return; ++c.floors; CHECK(x.msg == 0x1b || x.msg == 0x19, "a floor and nothing else"); c.clock[x.param >> 16] = x.param & 0xffff; }
    void settle(Reply &r) { r = Reply{}; if (c.busyAt == c.messages + 1) return; ++c.messages; ++c.settles; r.sent = true; if (c.silentAt == c.messages) { c.mailbox = 0; return; } c.mailbox = r.response = 1; }
    bool copy(uint8_t *d, uint32_t n) { if (!owns()) return false; std::memcpy(d, c.window, n); return true; }
    bool stage(const uint8_t *s) { if (!owns()) return false; std::memcpy(c.window, s, f::OdBytes); return true; }
};
static const f::Limits FL = f::locateLimits(n48zero::KnownCombo, n48zero::ComboBytes);
static const t::Limits TL = t::limits(FL, n48zero::KnownCombo);
static const uint8_t *const stock = n48zero::KnownOd;
static Want tune(uint32_t mv, int cut, int mhz = 0) { Want w; w.tune = true; w.request.uvMv = mv; w.request.pptCut = cut; w.request.clkCut = mhz; return w; }
static Want curve(const char *s, int zero = -1) { Want w; w.fan = true; w.zero = zero; if (s) { w.curve = f::parseCurve(s, std::strlen(s), w.points) == f::Reason::None; CHECK(w.curve, "curve text"); } return w; }
static Report go(Card &c, const Want &w) { IO io{c}; Report r; run(io, w, TL, FL, stock, r); return r; }
static Want held(Want w) { const Floor k[] = {{0x1b, 2u << 16 | 1258}, {0x19, 3u << 16 | 1700}, {0x19, 300}}; for (const Floor &x : k) w.floors[w.floorCount++] = x; return w; }
static bool stands(const Card &c) { return c.clock[2] == 1258 && c.clock[3] == 1700 && c.clock[0] == 300; }
static bool volts(const Card &c, int mv) { for (uint32_t i = 0; i < t::Zones; ++i) if (t::s16(c.od + t::OdVolt + 2 * i) != mv) return false; return true; }
static bool isStock(const Card &c) { for (uint32_t i = 0; i < f::OdBytes; ++i) if (!f::dynamicField(i) && c.od[i] != stock[i]) return false; return true; }
static const char *const kBalanced = "56:30,66:37,76:46,84:62,90:85", *const kCool = "40:35,55:50,65:65,75:80,85:100";

int main() {
    CHECK(FL.valid && TL.volt && TL.ppt, "the RX 9070 XT's limits");
    // --- the ordinary changes ---
    { Card c; Report r = go(c, tune(30, 0)); CHECK(r.outcome == Outcome::Applied && r.messages == 3 && r.uploads == 1 && c.uploads == 1 && c.messages == 3 && volts(c, -30) && t::s16(c.od + t::OdPpt) == 0 && c.lastMask == 1u, "-30 mV: three messages, only the voltage bit");
      r = go(c, tune(30, 0)); CHECK(r.outcome == Outcome::Same && r.messages == 1 && c.uploads == 1, "asked again: read, nothing uploaded");
      r = go(c, tune(50, 15)); CHECK(r.outcome == Outcome::Applied && volts(c, -50) && t::s16(c.od + t::OdPpt) == -15 && c.lastMask == 9u, "-50 mV and -15 %");
      r = go(c, tune(50, 5)); CHECK(r.outcome == Outcome::Applied && c.lastMask == 9u && volts(c, -50) && t::s16(c.od + t::OdPpt) == -5, "only the power limit moves: the voltage is named too, or it would go back to stock");
      r = go(c, curve(kBalanced)); CHECK(r.outcome == Outcome::Applied && c.lastMask == 25u && c.od[f::OdFanMode] == 1 && c.od[f::OdPwm + 4] == 85 && c.od[f::OdTemp] == 56 && volts(c, -50) && t::s16(c.od + t::OdPpt) == -5, "a fan curve keeps the undervolt");
      r = go(c, tune(0, 0)); CHECK(r.outcome == Outcome::Applied && c.lastMask == 25u && volts(c, 0) && t::s16(c.od + t::OdPpt) == 0 && c.od[f::OdFanMode] == 1 && c.od[f::OdPwm + 4] == 85, "back to stock keeps the fan curve");
      r = go(c, curve(nullptr)); CHECK(r.outcome == Outcome::Applied && isStock(c), "the automatic fan: the card's own table again");
      r = go(c, curve(nullptr)); CHECK(r.outcome == Outcome::Same && isStock(c), "nothing left to do"); }
    { Card c; Report r = go(c, tune(0, 0, 275)); CHECK(r.outcome == Outcome::Applied && c.lastMask == 256u && t::s16(c.od + t::OdClk) == -275 && volts(c, 0), "the highest clock alone");
      r = go(c, tune(80, 25, 275)); CHECK(r.outcome == Outcome::Applied && c.lastMask == 265u && t::s16(c.od + t::OdClk) == -275 && volts(c, -80), "then voltage and power: the clock keeps");
      r = go(c, curve(kCool)); CHECK(r.outcome == Outcome::Applied && t::s16(c.od + t::OdClk) == -275, "a fan curve keeps the clock");
      CHECK(go(c, tune(0, 0, 501)).why == Why::Request, "below the floor");
      r = go(c, tune(30, -10, -300)); CHECK(r.outcome == Outcome::Applied && t::s16(c.od + t::OdPpt) == 10 && t::s16(c.od + t::OdClk) == 300, "above stock: power and clock"); CHECK(go(c, tune(0, -11)).why == Why::Request && go(c, tune(0, 0, -301)).why == Why::Request, "too far above");
      { Want m = tune(30, -10, -300); m.request.memUp = 40; const uint16_t was = f::u16(c.od + t::OdMemMax); r = go(c, m); CHECK(r.outcome == Outcome::Same && f::u16(c.od + t::OdMemMax) == was, "a memory clock is never sent while the system runs"); }
      { Card x; t::put16(x.od + t::OdMemMax, 1300); r = go(x, tune(30, 0)); CHECK(r.outcome == Outcome::Refused && r.why == Why::Memory && !x.uploads && f::u16(x.od + t::OdMemMax) == 1300, "a start with a raised memory clock: nothing is sent while the displays run"); } t::Limits a = TL; a.clk = false; IO io{c}; Report x; run(io, tune(0, 0, 100), a, FL, stock, x); CHECK(x.outcome == Outcome::Refused, "a board without it");
      r = go(c, tune(0, 0)); r = go(c, curve(nullptr)); CHECK(isStock(c), "all of it back to stock"); }
    { Card c; t::put16(c.od + t::OdClk, 400); CHECK(go(c, tune(30, 0)).why == Why::Table && !c.uploads, "a card somebody else overclocked"); }
    { Card c; Want w = tune(40, 10); Want k = curve(kCool); w.fan = true; w.curve = true; w.points = k.points; Report r = go(c, w); CHECK(r.outcome == Outcome::Applied && c.uploads == 1 && c.lastMask == 25u && volts(c, -40) && c.od[f::OdPwm + 4] == 100, "both together: one upload"); }
    { Card c; c.keepsMask = true; CHECK(go(c, tune(30, 0)).outcome == Outcome::Applied && go(c, tune(40, 0)).outcome == Outcome::Applied && go(c, tune(0, 0)).outcome == Outcome::Applied && isStock(c), "a firmware whose table shows the last mask"); }
    // --- every allowed value, and nothing else ---
    for (uint32_t mv = 0; mv <= 130; ++mv) for (int cut = -20; cut <= 35; ++cut) {
        Card c; Report r = go(c, tune(mv, cut)); const bool ok = mv <= 120 && cut <= 30 && cut >= -10;
        CHECK(ok ? (r.outcome == (mv || cut ? Outcome::Applied : Outcome::Same) && volts(c, -int(mv)) && t::s16(c.od + t::OdPpt) == -cut) : (r.outcome == Outcome::Refused && r.why == Why::Request && !c.messages), "range");
        CHECK(t::bounded(c.od), "always inside the bounds");
    }
    { Card c; CHECK(go(c, Want{}).outcome == Outcome::Refused && !c.messages, "nothing asked");
      Want w; w.fan = w.curve = true; w.points.curve = true; const uint8_t T[5] = {40, 50, 60, 70, 80}, P[5] = {30, 30, 30, 30, 40}; std::memcpy(w.points.temp, T, 5); std::memcpy(w.points.pwm, P, 5);
      CHECK(go(c, w).outcome == Outcome::Refused && !c.messages, "a curve below the driver's floor: nothing sent");
      w.points.curve = false; CHECK(go(c, w).outcome == Outcome::Refused && !c.messages, "a curve that is none"); }
    { Card c; IO io{c}; Report r; run(io, tune(30, 0), t::Limits{}, FL, stock, r); CHECK(r.outcome == Outcome::Refused && !c.messages, "no limits: nothing sent");
      t::Limits a = TL; a.volt = false; run(io, tune(30, 0), a, FL, stock, r); CHECK(r.outcome == Outcome::Refused && !c.messages, "a board without the voltage feature");
      run(io, tune(0, 10), a, FL, stock, r); CHECK(r.outcome == Outcome::Applied && c.lastMask == 8u && volts(c, 0), "... its power limit alone"); }
    // --- a mailbox in use: nothing is changed, and the same request works later ---
    for (int at = 1; at <= 2; ++at) { Card c; c.busyAt = at; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Busy && !c.uploads && isStock(c) && r.messages == uint32_t(at - 1) && c.mailbox == 1, "busy before the upload"); c.busyAt = 0; CHECK(go(c, tune(30, 5)).outcome == Outcome::Applied && volts(c, -30), "... and later"); }
    { Card c; c.busyAt = 3; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Unconfirmed && c.uploads == 1 && r.messages == 2, "busy at the read-back: not called applied"); }
    for (int left = 0; left < 8; ++left) { Card c; c.ownsLeft = left; Report r = go(c, tune(30, 5)); CHECK(r.outcome != Outcome::Fault && (r.outcome == Outcome::Applied) == (r.uploads == 1 && volts(c, -30) && c.messages == 3 && r.why == Why::None) && r.messages == uint32_t(c.messages), "the owner lost at any step"); }
    // --- no answer: a fault, and never a second try ---
    for (int at = 1; at <= 3; ++at) { Card c; c.silentAt = at; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Fault && c.messages == at && r.messages == uint32_t(at) && c.uploads <= 1 && !c.settles, "no answer: stop there"); }
    // --- a "no" ---
    for (uint32_t no : {0xffu, 0xfeu, 0xfdu, 0xfcu}) {
        { Card c; c.noAt = 1; c.no = no; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Refused && !c.uploads && isStock(c) && c.mailbox == 1 && r.messages == 2 && c.settles == 1, "the table is not handed out"); }
        { Card c; c.noAt = 2; c.no = no; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Rejected && isStock(c) && c.mailbox == 1 && r.messages == 3 && c.settles == 1 && r.uploads == 1 && !touched(r), "the new table is refused: the old values stay, the mailbox reads OK again"); }
        { Card c; c.noAt = 2; c.no = no; c.silentAt = 3; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Fault && r.messages == 3, "... and then no answer"); }
        { Card c; c.noAt = 3; c.no = no; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Unconfirmed && c.mailbox == 1 && r.messages == 4 && r.messages == uint32_t(c.messages), "the read-back is not handed out"); }
    }
    // --- what the firmware shows is not what was asked ---
    { Card c; c.ignore = true; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Unconfirmed && r.restored && isStock(c) && c.uploads == 2 && r.messages == 5 && r.messages == uint32_t(c.messages) && c.mailbox == 1, "accepted and ignored: the table of before goes back in"); }
    { Card c; c.touchesOther = true; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Unconfirmed && c.uploads == 2, "another setting moved"); }
    { Card c; c.movesMirror = true; Report r = go(c, tune(30, 5, 100)); CHECK(r.outcome == Outcome::Applied && r.moved == 1 && c.uploads == 1, "a value the firmware derives itself moved: counted, not a failure"); }
    // the case of 25 Dec 2026: fans that never stop + a curve from the start, then a change. Whatever is changed, the rest must stay
    { Card c; CHECK(go(c, curve(kCool, 0)).outcome == Outcome::Applied && c.od[f::OdZero] == 0 && c.lastMask == 2064u, "Zero RPM off and a curve");
      Report r = go(c, tune(30, 10, 50)); CHECK(r.outcome == Outcome::Applied && c.od[f::OdZero] == 0 && c.od[f::OdFanMode] == 1 && c.od[f::OdPwm + 4] == 100 && c.lastMask == 2329u, "an undervolt keeps the fans turning and their curve");
      r = go(c, curve(kBalanced, 0)); CHECK(r.outcome == Outcome::Applied && c.od[f::OdZero] == 0 && volts(c, -30) && t::s16(c.od + t::OdClk) == -50, "another curve keeps the undervolt and Zero RPM off");
      c.ignoreOnce = true; r = go(c, tune(60, 10, 50)); CHECK(r.outcome == Outcome::Unconfirmed && r.restored && kept(r) && volts(c, -30) && c.od[f::OdZero] == 0 && c.od[f::OdPwm + 4] == 85 && r.messages == 5, "a voltage that is not taken: everything of before is in force again, not half of it");
      r = go(c, curve(nullptr, 1)); CHECK(r.outcome == Outcome::Applied && c.od[f::OdZero] == 1 && c.od[f::OdFanMode] == 0 && volts(c, -30), "the card's own fan profile: automatic curve and Zero RPM");
      r = go(c, curve(nullptr, 0)); CHECK(r.outcome == Outcome::Applied && c.od[f::OdZero] == 0 && c.od[f::OdFanMode] == 0 && volts(c, -30), "the automatic curve with fans that never stop");
      r = go(c, tune(0, 0)); r = go(c, curve(nullptr, 1)); CHECK(isStock(c), "all of it stock"); }
    { Card c; Want w = curve(nullptr, 2); CHECK(go(c, w).outcome == Outcome::Refused && !c.messages, "Zero RPM is 0 or 1"); f::Limits a = FL; a.zeroMax = 0; IO io{c}; Report r; run(io, curve(nullptr, 0), TL, a, stock, r); CHECK(r.outcome == Outcome::Refused && !c.messages, "a board without Zero RPM"); }
    for (int at = 4; at <= 5; ++at) { Card c; c.ignore = true; c.silentAt = at; CHECK(go(c, tune(30, 5)).outcome == Outcome::Fault && c.messages == at, "no answer on the way back"); c = Card(); c.ignore = true; c.noAt = at; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Unconfirmed && !r.restored && !kept(r) && c.mailbox == 1 && r.messages == uint32_t(c.messages), "a no on the way back"); c = Card(); c.ignore = true; c.busyAt = at; r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Unconfirmed && !r.restored && c.mailbox == 1, "busy on the way back"); }
    { Card c; CHECK(go(c, curve(kCool)).outcome == Outcome::Applied, "curve"); c.resetFanOnUpload = true; CHECK(go(c, tune(30, 0)).outcome == Outcome::Unconfirmed, "an upload that would drop the fan curve is noticed"); }
    { Report r; r.outcome = Outcome::Unconfirmed; CHECK(!kept(r), "not restored: not kept"); r.restored = true; CHECK(kept(r), "restored: kept"); }
    { Card c; c.shortTable = true; Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Refused && r.why == Why::Layout && !c.uploads, "another table size"); }
    { Card c; t::put16(c.od + t::OdVolt, 10); Report r = go(c, tune(30, 5)); CHECK(r.outcome == Outcome::Refused && r.why == Why::Table && !c.uploads, "a card somebody else raised"); }
    { Card c; c.od[f::OdMaxOp] = 0; CHECK(go(c, tune(30, 5)).why == Why::Table && !c.uploads, "a table that makes no sense"); }
    // --- 0.1.204: the clock floors behind an import ---
    { Card c; c.clock[2] = 1258; c.clock[3] = 1700; c.clock[0] = 300;
      Report r = go(c, held(curve(kCool, 0))); CHECK(r.outcome == Outcome::Applied && stands(c) && r.floorsHeld == 3 && !r.floorsNo && !r.floorsLost && r.messages == 6 && r.messages == uint32_t(c.messages) && c.uploads == 1, "a fan curve: the three floors stand again");
      r = go(c, held(curve(kCool, 0))); CHECK(r.outcome == Outcome::Same && r.messages == 1 && c.floors == 3 && stands(c), "nothing to change: no import and no floor sent");
      r = go(c, held(curve(nullptr, 1))); CHECK(r.outcome == Outcome::Applied && isStock(c) && stands(c), "back to the card's own fan"); }
    { Card c; c.ignore = true; Report r = go(c, held(tune(30, 5))); CHECK(r.outcome == Outcome::Unconfirmed && r.restored && stands(c) && c.floors == 6 && r.floorsHeld == 3 && r.messages == uint32_t(c.messages), "the table of before goes back in: the floors behind it as well"); }
    for (int at = 3; at <= 5; ++at) {
        { Card c; c.silentAt = at; Report r = go(c, held(curve(kCool))); CHECK(r.outcome == Outcome::Fault && r.why == Why::Floor && c.messages == at && r.messages == uint32_t(at) && !c.settles, "a floor without an answer: stop there"); }
        { Card c; c.noAt = at; Report r = go(c, held(curve(kCool))); CHECK(r.outcome == Outcome::Applied && r.floorsHeld == 2 && r.floorsNo == 1 && c.mailbox == 1 && r.messages == 7 && r.messages == uint32_t(c.messages) && c.floors == 2, "a refused floor is counted, the others go out, never twice"); }
        { Card c; c.busyAt = at; Report r = go(c, held(curve(kCool))); CHECK(r.floorsLost >= 1 && r.outcome != Outcome::Fault && r.messages == uint32_t(c.messages), "a floor that could not go out is counted"); }
    }
    { Card c; c.busyAt = 2; Report r = go(c, held(curve(kCool))); CHECK(r.outcome == Outcome::Busy && !c.floors && !c.uploads, "no import, no floors"); }
    { Card c; c.noAt = 2; Report r = go(c, held(curve(kCool))); CHECK(r.outcome == Outcome::Rejected && !c.floors, "a refused import, no floors"); }
    { Card c; Want w = held(curve(kCool)); w.floors[3] = w.floors[2]; w.floorCount = 9; Report r = go(c, w); CHECK(r.outcome == Outcome::Applied && r.messages == 3 + MaxFloors, "never more than the list holds"); }
    // --- the run marker ---
    { auto rep = [](Outcome o) { Report r; r.outcome = o; r.uploads = 1; return r; };
      CHECK(markAfter(rep(Outcome::Applied), true, true, false) == '\0' && markAfter(rep(Outcome::Same), true, true, true) == '\0', "tuned: the 1 written before stays");
      CHECK(markAfter(rep(Outcome::Applied), true, false, true) == '0', "back to stock: 0");
      CHECK(markAfter(rep(Outcome::Busy), true, true, false) == '0' && markAfter(rep(Outcome::Refused), true, true, false) == '0' && markAfter(rep(Outcome::Busy), true, true, true) == '\0', "nothing sent: 0, unless the older tuning still runs");
      for (Outcome o : {Outcome::Rejected, Outcome::Unconfirmed, Outcome::Fault}) CHECK(markAfter(rep(o), true, true, false) == '2' && markAfter(rep(o), true, true, true) == '2', "never the same upload at the next start");
      CHECK(markAfter(rep(Outcome::Applied), false, false, true) == '\0' && markAfter(rep(Outcome::Fault), false, false, false) == '\0' && markAfter(rep(Outcome::Fault), false, false, true) == '2', "a fan change alone"); }
    // --- a long session: random changes, the card always holds the last applied ones ---
    { Card c; std::srand(7); int mv = 0, cut = 0, mhz = 0, zr = stock[f::OdZero]; const char *cv = nullptr; bool ok = true;
      for (int i = 0; i < 20000 && ok; ++i) {
          const int k = std::rand() % 4; c.busyAt = std::rand() % 5 == 0 ? c.messages + 1 + std::rand() % 2 : 0;
          if (k < 2) { const int a = std::rand() % 121, b = std::rand() % 41 - 10, h = std::rand() % 801 - 300; const Outcome o = go(c, tune(uint32_t(a), b, h)).outcome; if (o == Outcome::Applied || o == Outcome::Same) mv = a, cut = b, mhz = h; else ok = ok && o == Outcome::Busy; }
          else { const char *n = k == 2 ? kCool : std::rand() % 2 ? kBalanced : nullptr; const int zz = std::rand() % 2; const Outcome o = go(c, curve(n, zz)).outcome; if (o == Outcome::Applied || o == Outcome::Same) cv = n, zr = zz; else ok = ok && o == Outcome::Busy; }
          f::Request q; if (cv) (void)f::parseCurve(cv, std::strlen(cv), q);
          ok = ok && volts(c, -mv) && t::s16(c.od + t::OdPpt) == -cut && t::s16(c.od + t::OdClk) == -mhz && c.od[f::OdZero] == zr && c.od[f::OdFanMode] == (cv ? 1 : stock[f::OdFanMode]) && c.od[f::OdPwm + 4] == (cv ? q.pwm[4] : stock[f::OdPwm + 4]) && c.mailbox == 1;
      }
      CHECK(ok, "20,000 random changes"); }
    std::printf("tune live: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
