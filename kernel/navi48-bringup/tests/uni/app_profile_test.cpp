// Host test for the settings of one application (src/amd/n48_app_profile_pure.h, 0.1.203) against a mock power firmware: the NVRAM text, the
// watts and the clock of a slot, and every message with a busy mailbox, a "no" and no answer.
//   tests/run_tests.sh --only app_profile_test
#include "../../src/amd/n48_app_profile_pure.h"
#include "../../src/amd/vcn50_pure.h"
#include <cstdio>
#include <cstring>
#include <vector>
static int checks = 0, fails = 0;
#define CHECK(c, what) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); } } while (0)
using namespace n48prof;

struct Card {
    uint32_t ppt = 304, cap = kNoCap, floor = 0, mailbox = 1; int messages = 0, settles = 0, busyAt = 0, silentAt = 0, noAt = 0;
    bool ignoreSet = false; uint32_t roundTo = 1; bool owned = true; std::vector<uint32_t> log;
};
struct IO {
    Card &c;
    bool owns() { return c.owned; }
    void message(uint32_t m, uint32_t p, Reply &r) {
        r = Reply{};
        if (c.mailbox != 1 || c.busyAt == c.messages + 1) return;
        ++c.messages; r.sent = true; c.log.push_back(m);
        CHECK(m == kMsgSetPpt || m == kMsgGetPpt || m == kMsgSetSoftMax || m == kMsgSetSoftMin, "only these messages");
        if (c.silentAt == c.messages) { c.mailbox = 0; return; }
        if (c.noAt == c.messages) { c.mailbox = r.response = 0xff; return; }
        r.response = 1;
        if (m == kMsgGetPpt) { CHECK(p == 0, "AC"); r.value = c.ppt; }
        if (m == kMsgSetPpt) { CHECK(p >= 200 && p <= 340, "watts inside the board's range"); if (!c.ignoreSet) c.ppt = p / c.roundTo * c.roundTo; }
        if (m == kMsgSetSoftMax) { CHECK(p == kNoCap || (p >= kMinMHz && p <= kMaxMHz), "clock"); c.cap = p; }
        if (m == kMsgSetSoftMin) { CHECK(p == 0 || (p >= kFloorLo && p <= kFloorHi), "floor"); c.floor = p; }
        CHECK(c.floor <= c.cap, "the floor is never above the cap");
    }
    void settle(Reply &r) { r = Reply{}; ++c.messages; ++c.settles; r.sent = true; if (c.silentAt == c.messages) { c.mailbox = 0; return; } c.mailbox = r.response = 1; }
};
static Report go(Card &c, uint32_t w, uint32_t mhz, uint32_t now) { IO io{c}; Report r; run(io, Goal{w, mhz, 0}, Clocks{now, 0}, r); return r; }
static Report clocks(Card &c, uint32_t mhz, uint32_t floor) {
    IO io{c}; Report r; run(io, Goal{0, mhz, floor}, Clocks{c.cap == kNoCap ? 0 : c.cap, c.floor}, r); return r;
}
// 0.1.208: the same messages beside a running video. The readers of the display clocks (vcn50Serial / vcn60Serial: scan interrupt, present, watchdog) may
// look at any moment, so their question is asked again before and after every step; one "no" would take the 160 Hz hold away.
struct Beside {
    Card &c; Goal g; Clocks now; Report r;
    uint64_t traffic = 100, held = 100, copy = 100, before = 0; uint32_t transition = 0;
    bool healthy = true, foreign = false, lost = false; int faults = 0, looks = 0, announced = 0;
    bool reader() const { return (transition & 1u) ? traffic == before || traffic == before + 1 : traffic == copy; }
    void look() { ++looks; if (!foreign) CHECK(reader(), "a reader of the display clocks never sees a stranger's traffic"); }
    bool ready() { look(); return healthy && !(transition & 1u) && copy == held; }
    bool owns() { look(); return c.owned; }
    uint64_t serial() { return traffic; }
    uint64_t receipt() { return held; }
    void announce(uint64_t s) { look(); before = s; look(); ++transition; ++announced; look(); }
    bool messages() {
        struct Step {
            Beside &b; bool noted = false;
            bool owns() { b.look(); return b.c.owned; }
            void message(uint32_t m, uint32_t p, Reply &o) {
                IO io{b.c}; const int n = b.c.messages; io.message(m, p, o); note(n);
                if (b.lost) b.c.owned = false;
            }
            void settle(Reply &o) { IO io{b.c}; const int n = b.c.messages; io.settle(o); note(n); }
            void note(int n) { if (b.c.messages != n && !noted) { noted = true; ++b.traffic; } if (b.foreign) ++b.traffic; b.look(); }
        } io{*this};
        run(io, g, now, r); return r.outcome != Outcome::Fault;
    }
    void commit(uint64_t s) { look(); held = s; look(); copy = s; look(); }
    void retire() { ++transition; if (!faults && r.outcome != Outcome::Fault && !lost) look(); }
    void fault() { ++faults; }
};
// 0.1.209: the temperature reading beside a video: three messages, each of which looks at the serial itself (smu_dp_thermal_monitor's `step`).
struct Reading3 {
    int silentAt = 0, out = 0, faults = 0; uint64_t traffic = 7, held = 7, copy = 7, before = 0; uint32_t transition = 0;
    void look() { CHECK((transition & 1u) ? traffic == before || traffic == before + 1 : traffic == copy, "a reader of the display clocks during a reading"); }
    bool ready() { return !(transition & 1u) && copy == held; } bool owns() { look(); return true; }
    uint64_t serial() { return traffic; } uint64_t receipt() { return held; }
    void announce(uint64_t s) { before = s; ++transition; look(); }
    bool messages() {
        uint64_t own = traffic, step = 1; bool noted = false;
        for (int i = 1; i <= 3; ++i) { if (!noted) { noted = true; ++traffic; } ++out; look(); if (i == silentAt) return false; if (traffic != own + step) return false; own += step; step = 0; }
        return traffic == own;
    }
    void commit(uint64_t s) { held = s; look(); copy = s; look(); } void retire() { ++transition; if (!silentAt) look(); } void fault() { ++faults; }
};
static void beside() {
    using n48vcn50::Bundle; using n48vcn50::bundle;
    { Reading3 r; CHECK(bundle(r) == Bundle::Done && r.out == 3 && r.held == 8 && r.copy == 8 && !r.faults && bundle(r) == Bundle::Done && r.held == 9, "two readings beside a video"); }
    for (int at = 1; at <= 3; ++at) { Reading3 r; r.silentAt = at; CHECK(bundle(r) == Bundle::Fault && r.held == 7 && r.faults == 1 && r.out == at, "a reading without an answer: a fault, nothing more is sent"); }
    { Card c; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; CHECK(bundle(b) == Bundle::Done && c.ppt == 228 && c.cap == 1500 && b.r.outcome == Outcome::Applied, "a game ends beside a video");
      CHECK(b.traffic == 101 && b.held == 101 && b.copy == 101 && !(b.transition & 1u) && b.announced == 1 && !b.faults && b.looks > 12, "one step for all messages, committed");
      Beside back{c, Goal{243, 0, 0}, Clocks{1500, 0}, {}}; back.traffic = back.held = back.copy = 101;
      CHECK(bundle(back) == Bundle::Done && c.ppt == 243 && c.cap == kNoCap && back.held == 102, "a game starts beside a video"); }
    { Card c; c.busyAt = 1; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; CHECK(bundle(b) == Bundle::Unsent && b.traffic == 100 && b.held == 100 && !b.faults && !(b.transition & 1u) && !c.messages, "mailbox busy: nothing sent"); }
    { Card c; c.noAt = 2; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; CHECK(bundle(b) == Bundle::Done && b.r.outcome == Outcome::Rejected && c.settles == 1 && c.mailbox == 1 && b.held == 101 && !b.faults,
      "a no: settled, counted, the video's own power message finds an OK"); }
    for (int at = 1; at <= 4; ++at) { Card c; c.silentAt = at; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; CHECK(bundle(b) == Bundle::Fault && b.faults == 1 && b.held == 100 && !(b.transition & 1u), "no answer: a fault, never a receipt"); }
    { Card c; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; b.healthy = false; CHECK(bundle(b) == Bundle::Refused && !b.announced && !c.messages && !b.faults, "not healthy: refused"); }
    { Card c; c.owned = false; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; CHECK(bundle(b) == Bundle::Refused && !b.announced && !c.messages, "not the owner: refused"); }
    { Card c; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; b.transition = 1; b.before = 100; CHECK(bundle(b) == Bundle::Refused && !c.messages, "another announcement runs: refused"); }
    { Card c; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; b.traffic = b.copy = 101; b.held = 100; b.foreign = true; CHECK(bundle(b) == Bundle::Refused && !c.messages && !b.faults, "someone else's traffic: refused, no fault of ours"); }
    { Card c; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; b.foreign = true; CHECK(bundle(b) == Bundle::Fault && b.held == 100, "traffic of someone else in between: a fault, no receipt"); }
    { Card c; Beside b{c, Goal{228, 1500, 0}, Clocks{}, {}}; b.lost = true; CHECK(bundle(b) == Bundle::Fault && b.held == 100 && b.faults == 1, "the owner went away in between"); }
}
static bool ok(const char *s, Table &t) { return parse(s, std::strlen(s), t); }

int main() {
    beside();
    Table t;
    CHECK(ok("", t) && t.count == 0, "empty");
    CHECK(ok("80:2600:0,110:0:3,0:0:-", t) && t.count == 3 && t.slot[1].pct == 80 && t.slot[1].mhz == 2600 && t.slot[1].boost == 0 && t.slot[2].pct == 110 && t.slot[2].mhz == 0 &&
          t.slot[2].boost == 3 && t.slot[3].pct == 0 && t.slot[3].boost == -1 && t.slot[0].pct == 0, "three slots");
    CHECK(parse("80:0:0\0", 7, t) && t.count == 1, "the closing 0 of NVRAM text");
    CHECK(ok("70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:3500:2", t) && t.count == 8, "eight slots");
    for (const char *bad : {"70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:1000:2,70:0:2", "69:0:0", "111:0:0", "80:999:0", "80:3501:0", "80:0:1", "80:0:4", "80:0", "80", ":0:0",
                            "80:0:0,", ",80:0:0", "80:0:0;80:0:0", "80:0:0 ", "80:0:0:", "80:0:0:299", "80:0:0:2001", "80:0:0:-", "80:0:-:600:1", "80:0:0:600:", "-80:0:0", "80:99999:0", "80:0:--", "80:0:-1", "a", "080000:0:0"}) {
        t.count = 5; CHECK(!ok(bad, t) && t.count == 0, bad);
    }
    CHECK(ok("75:1500:-:600,0:0:3,110:0:2:0", t) && t.count == 3 && t.slot[1].floor == 600 && t.slot[1].boost == -1 && t.slot[2].floor == -1 && t.slot[3].floor == 0 && t.slot[0].floor == -1, "the lowest clock");
    { const char *most = "110:3500:3:2000,110:3500:3:2000,110:3500:3:2000,110:3500:3:2000,110:3500:3:2000,110:3500:3:2000,110:3500:3:2000,110:3500:3:2000";
      CHECK(std::strlen(most) < 160 && ok(most, t) && t.count == 8 && t.slot[8].floor == 2000, "the longest text fits the driver's buffer"); }
    CHECK(asked("profile:0") == 0 && asked("profile:8") == 8, "asked");
    for (const char *bad : {"profile:9", "profile:", "profile:10", "profile", "tune", "", "profile:-1", "Profile:1"}) CHECK(asked(bad) == -1, bad);
    CHECK(asked(nullptr) == -1, "null");

    CHECK(watts(304, 340, 80) == 243 && watts(304, 340, 110) == 334 && watts(304, 320, 110) == 320 && watts(304, 340, 100) == 304 && watts(304, 340, 70) == 212, "watts");
    CHECK(!watts(0, 340, 80) && !watts(304, 0, 80) && !watts(304, 340, 0) && !watts(304, 340, 69) && !watts(304, 340, 111), "no watts");
    CHECK(cap(0, 1500) == 0 && cap(2600, 1500) == 2600 && cap(1000, 1500) == 1500 && cap(1000, 0) == 1000, "cap over the floor");

    { Card c; auto r = go(c, 243, 2600, 0); CHECK(r.outcome == Outcome::Applied && c.ppt == 243 && c.cap == 2600 && r.before == 304 && r.after == 243 && r.clocks.mhz == 2600 && r.messages == 4, "both");
      r = go(c, 243, 2600, 2600); CHECK(r.outcome == Outcome::Same && r.messages == 1, "the same again sends one query");
      r = go(c, 304, 0, 2600); CHECK(r.outcome == Outcome::Applied && c.ppt == 304 && c.cap == kNoCap && r.clocks.mhz == 0, "back"); }
    { Pace p; CHECK(p.next(5) == 1 && p.next(5) == 1 && p.next(5) == 1 && p.next(5) == 1000 && p.next(5) == 1000 && p.next(6) == 1, "three changes a second at once, then slowly"); }
    { Card c; auto r = go(c, 0, 2600, 0); CHECK(r.outcome == Outcome::Applied && c.ppt == 304 && r.messages == 1, "no power message without a known limit"); }
    { Card c; auto r = go(c, 0, 0, 0); CHECK(r.outcome == Outcome::Same && c.messages == 0, "nothing to do sends nothing"); }
    { Card c; c.owned = false; auto r = go(c, 243, 0, 0); CHECK(r.outcome == Outcome::Busy && c.messages == 0, "not ours"); }
    { Card c; c.ignoreSet = true; auto r = go(c, 243, 2600, 0); CHECK(r.outcome == Outcome::Unconfirmed && c.ppt == 304 && r.restored && c.cap == kNoCap && r.clocks.mhz == 0, "ignored: put back, no clock sent"); }
    { Card c; c.roundTo = 10; auto r = go(c, 243, 0, 0); CHECK(r.outcome == Outcome::Unconfirmed && !r.restored && c.ppt == 300, "a value that cannot be put back is said"); }
    for (int at = 1; at <= 4; ++at) {
        { Card c; c.busyAt = at; auto r = go(c, 243, 2600, 0); CHECK(r.messages == uint32_t(at - 1) && r.outcome == (at <= 2 ? Outcome::Busy : Outcome::Unconfirmed), "busy"); }
        { Card c; c.silentAt = at; auto r = go(c, 243, 2600, 0); CHECK(r.outcome == Outcome::Fault && r.messages == uint32_t(at) && c.settles == 0 && c.messages == at, "silent: nothing after it"); }
        { Card c; c.noAt = at; auto r = go(c, 243, 2600, 0); CHECK(r.outcome == Outcome::Rejected && c.settles == 1 && c.mailbox == 1 && r.messages == uint32_t(at + 1) && r.clocks.mhz == 0, "no: one settle, nothing after it"); }
    }
    { Card c; c.noAt = 1; c.silentAt = 2; auto r = go(c, 243, 0, 0); CHECK(r.outcome == Outcome::Fault, "no answer to the settle"); }
    // the floor and the cap from every state to every other: right at the end, never crossed on the way (checked in the card), one message for each that changes
    { const uint32_t caps[] = {0, 1000, 1500, 2000, 3500}, floors[] = {0, 300, 1000, 1500, 2000};
      for (uint32_t c0 : caps) for (uint32_t f0 : floors) for (uint32_t c1 : caps) for (uint32_t f1 : floors) {
        const uint32_t from = cap(c0, f0), to = cap(c1, f1);
        Card c; c.cap = from ? from : kNoCap; c.floor = f0;
        auto r = clocks(c, to, f1);
        CHECK(c.cap == (to ? to : kNoCap) && c.floor == f1 && r.clocks.mhz == to && r.clocks.floor == f1 && c.messages == int(from != to) + int(f0 != f1), "from any clocks to any others");
        CHECK(r.outcome == (from == to && f0 == f1 ? Outcome::Same : Outcome::Applied), "said");
        for (int at = 1; at <= 2; ++at) { Card s; s.cap = from ? from : kNoCap; s.floor = f0; s.silentAt = at; const int most = int(from != to) + int(f0 != f1);
          r = clocks(s, to, f1); CHECK(s.messages == (most < at ? most : at) && (most < at || r.outcome == Outcome::Fault), "no answer: nothing after it"); }
      } }
    // 0.1.207: more or less than now, and when the video engine may be asked to step aside
    CHECK(change(Goal{243, 0, 1500}, 228, 304, Clocks{1500, 1500}) == Change::Raise && change(Goal{228, 1500, 1500}, 243, 304, Clocks{0, 1500}) == Change::Lower, "daily and back");
    CHECK(change(Goal{243, 0, 1500}, 243, 304, Clocks{0, 1500}) == Change::None && change(Goal{0, 0, 0}, 0, 304, Clocks{}) == Change::None, "nothing to send");
    CHECK(change(Goal{243, 0, 0}, 0, 304, Clocks{}) == Change::Lower && change(Goal{334, 0, 0}, 0, 304, Clocks{}) == Change::Raise && change(Goal{0, 2600, 0}, 0, 304, Clocks{}) == Change::Lower, "against the board's own limit");
    CHECK(change(Goal{228, 0, 1500}, 243, 304, Clocks{1500, 1500}) == Change::Raise && change(Goal{243, 1500, 600}, 243, 304, Clocks{1500, 1500}) == Change::Lower &&
          change(Goal{243, 1500, 1500}, 243, 304, Clocks{1500, 600}) == Change::Raise, "one part up is up; the floor counts");
    CHECK(video(false, 1, 0) == Video::Off && video(true, 1, 99) == Video::Encoding && video(true, 0, 3) == Video::Rest && video(true, 0, 2) == Video::Playing, "what the engine does");
    for (uint32_t v = 0; v <= 4; ++v) for (uint32_t c = 0; c <= 2; ++c) for (uint64_t s : {0, 3, 4, 100}) {
        const bool want = c != 0 && (Video(v) == Video::Rest || (Video(v) == Video::Playing && Change(c) == Change::Raise && s >= 4));
        CHECK(mayPause(Video(v), Change(c), s) == want, "may pause");
    }
    for (uint32_t o = 0; o <= 6; ++o) CHECK(name(Outcome(o))[0] != '?', "name");
    std::printf("app profile: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
