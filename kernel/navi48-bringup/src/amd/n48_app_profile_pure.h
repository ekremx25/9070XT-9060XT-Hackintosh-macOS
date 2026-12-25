// 0.1.203: settings for one application: a power limit, a highest GPU clock and the busy boost, changed WHILE the system runs.
// Pure: no kernel, no IO; host test tests/uni/app_profile_test.cpp. The kernel side is kernel_smu_app_profile.inc and Navi48BringupProfile.inc.
//
// The idea (profiles that switch with the running application) is LACT's (https://github.com/ilya-zlobintsev/LACT, MIT). Which application asks for
// which profile is decided in RDNA4 Control; the driver knows numbered slots only.
//
// What a profile can hold is what this firmware takes by a message of its own, as Linux sends it (smu_v14_0.c):
//   SetPptLimit 0x32 (watts), GetPptLimit 0x33 (parameter: power source << 16, AC = 0), SetSoftMaxByFreq 0x1A (clock id << 16 | MHz, 0xffff = the firmware's own),
//   0.1.206: SetSoftMinByFreq 0x19 (the same; 0 = the firmware's own), the message the start sends for navi48-gfxmin
// None of them is an OverDrive import, so the firmware's clock policy, which holds the displays at 160 Hz, stays (Navi48BringupLive.inc, 0.1.202).
// The voltage and the fan curve exist in the OverDrive table only: they are the same for every application and change at a start.
//
// The power limit of the OC page goes the same way from now on (smu_v14_0_2_set_power_limit does the same: the OverDrive percentage stays 0 and
// the limit is a message), because the percentage would multiply every later message and a profile could not go above it.
//
// NVRAM navi48-profiles = up to eight slots "percent:MHz:boost", separated by ',': percent of the board's own power limit (70 .. 110, 0 = as the OC
// page), the highest GPU clock (1000 .. 3500, 0 = no limit), the busy boost (0 off, 2 always, 3 smart, - as saved). "80:2600:0,110:0:3".
// 0.1.206: and, if the profile has its own, the lowest GPU clock (300 .. 2000, 0 = none): "75:1500:-:600". Without it the one of this start.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace n48prof {

constexpr uint32_t kSlots = 8, kMinPct = 70, kMaxPct = 110, kMinMHz = 1000, kMaxMHz = 3500, kNoCap = 0xffff, kFloorLo = 300, kFloorHi = 2000;
constexpr uint32_t kMsgSetSoftMin = 0x19, kMsgSetSoftMax = 0x1A, kMsgSetPpt = 0x32, kMsgGetPpt = 0x33, kParamGetAc = 0;
constexpr uint32_t kHoldS = 100;      // a profile that nobody asks for again goes back to slot 0 after this long (RDNA4 Control asks every 30 s)

struct Slot { uint32_t pct = 0, mhz = 0; int boost = -1, floor = -1; };      // floor -1 = the one of this start
struct Table { uint32_t count = 0; Slot slot[kSlots + 1]; };      // slot[0] = the settings of this start

inline bool validPct(uint32_t p) { return p == 0 || (p >= kMinPct && p <= kMaxPct); }
inline bool validMHz(uint32_t m) { return m == 0 || (m >= kMinMHz && m <= kMaxMHz); }
inline bool validFloor(uint32_t m) { return m == 0 || (m >= kFloorLo && m <= kFloorHi); }

// One wrong slot makes the whole text wrong: the numbers of the others would mean something else.
inline bool parse(const char *s, size_t n, Table &t) {
    t = Table{};
    if (!s) return false;
    while (n && s[n - 1] == '\0') --n;
    if (!n) return true;
    size_t i = 0;
    auto number = [&](uint32_t &v) {
        uint32_t digits = 0; v = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9' && digits < 5) { v = v * 10 + uint32_t(s[i] - '0'); ++i; ++digits; }
        return digits > 0 && digits < 5;
    };
    Table r;
    for (;;) {
        if (r.count == kSlots) return false;
        Slot x; uint32_t b = 0;
        if (!number(x.pct) || !validPct(x.pct) || i >= n || s[i++] != ':') return false;
        if (!number(x.mhz) || !validMHz(x.mhz) || i >= n || s[i++] != ':') return false;
        if (i < n && s[i] == '-') { x.boost = -1; ++i; }
        else { if (!number(b) || (b != 0 && b != 2 && b != 3)) return false; x.boost = int(b); }
        if (i < n && s[i] == ':') { ++i; if (!number(b) || !validFloor(b)) return false; x.floor = int(b); }
        r.slot[++r.count] = x;
        if (i == n) break;
        if (s[i++] != ',') return false;
    }
    t = r;
    return true;
}
// "profile:N" of a caller; -1 = not that.
inline int asked(const char *s) {
    static const char kName[] = "profile:";
    if (!s) return -1;
    size_t i = 0;
    for (; kName[i]; ++i) if (s[i] != kName[i]) return -1;
    return s[i] >= '0' && s[i] <= '8' && !s[i + 1] ? s[i] - '0' : -1;
}

// The watts of a percentage, never above what a message may ask for (MsgLimits.Power[0][AC]). 0 = the board's limit is not known: no power message.
inline uint32_t watts(uint32_t board, uint32_t most, uint32_t pct) {
    if (!board || most < board || pct < kMinPct || pct > kMaxPct) return 0;
    const uint32_t w = board * pct / 100;
    return w > most ? most : w;
}
// The highest clock must stay above the floor in force with it: a maximum below the minimum is not a request to send.
inline uint32_t cap(uint32_t mhz, uint32_t floor) { return !mhz ? 0 : mhz < floor ? floor : mhz; }

// 0.1.205: how long a change of the slot waits, in ms. Three in one second go out at once; more wait a second, so that a program that asks in a loop does
// not keep the card's mailbox busy.
struct Pace {
    uint64_t second = 0; uint32_t count = 0;
    uint32_t next(uint64_t now) { if (now != second) { second = now; count = 0; } if (count < 4) ++count; return count <= 3 ? 1u : 1000u; }
};

// 0.1.207: the video engine keeps the card's mailbox for two minutes after its last picture, so that a video comes back at once. A change of the profile
// ends that early, the way a display change always has (VCNYIELD, vcn_runtime.cpp): the engine goes through its ordinary power-down, the messages go out,
// and the next picture powers it up again (0.7 to 0.9 s).
//   Rest      no picture for kRestS: nobody sees it, every change may do it
//   Playing   a video would stand still for that second: only a change that gives the card more (a game starts beside a video), kSettleS after it was asked for
//   Encoding  never: a recording or an export would end
enum class Video : uint32_t { Off, Rest, Playing, Encoding, Unknown };
enum class Change : uint32_t { None, Lower, Raise };
constexpr uint32_t kRestS = 3, kSettleS = 4;
inline Video video(bool powered, uint32_t encoders, uint64_t idleS) {
    return !powered ? Video::Off : encoders ? Video::Encoding : idleS >= kRestS ? Video::Rest : Video::Playing;
}
inline bool mayPause(Video v, Change c, uint64_t askedS) {
    return c != Change::None && (v == Video::Rest || (v == Video::Playing && c == Change::Raise && askedS >= kSettleS));
}
struct Goal { uint32_t watts = 0, mhz = 0, floor = 0; };      // watts 0 = leave the power limit alone; mhz 0 = no highest clock of ours; floor 0 = no lowest
struct Clocks { uint32_t mhz = 0, floor = 0; };                // what this driver sent last in this life of the power firmware
enum class Outcome : uint32_t { None, Applied, Same, Busy, Rejected, Unconfirmed, Fault };
struct Reply { bool sent = false; uint32_t response = 0, value = 0; };
struct Report {
    Outcome outcome = Outcome::None;
    uint32_t messages = 0, response = 0, before = 0, after = 0;      // before / after: the firmware's own answers in watts
    Clocks clocks;      // in force now
    bool restored = false;
};

// What the goal is against the state this driver has sent: `watts` / `now` = what is in force (watts 0 = the board's own limit, `board`).
inline Change change(const Goal &g, uint32_t watts, uint32_t board, const Clocks &now) {
    const uint32_t have = watts ? watts : board, want = g.watts ? g.watts : have, capHave = now.mhz ? now.mhz : kNoCap, capWant = g.mhz ? g.mhz : kNoCap;
    if (want > have || capWant > capHave || g.floor > now.floor) return Change::Raise;
    return want != have || capWant != capHave || g.floor != now.floor ? Change::Lower : Change::None;
}
// `now` = the clocks this driver sent last in this life of the power firmware (0 = none). Every message goes out once and is never repeated. After a
// "no" one harmless query leaves the answer register at OK for the next user; a power limit that reads back as something else is put back once.
// The floor and the cap move in the order that keeps the floor at or below the cap at every moment: a lower floor goes first, a higher one last.
template<class IO> void run(IO &io, const Goal &g, const Clocks &now, Report &r) {
    r = Report{}; r.clocks = now;
    if (!io.owns()) { r.outcome = Outcome::Busy; return; }
    bool changed = false;
    // true = OK; else r.outcome is set
    auto send = [&](uint32_t msg, uint32_t param, uint32_t *value) {
        Reply a; io.message(msg, param, a);
        if (!a.sent) { r.outcome = changed ? Outcome::Unconfirmed : Outcome::Busy; return false; }
        ++r.messages; r.response = a.response;
        if (!a.response) { r.outcome = Outcome::Fault; return false; }
        if (a.response != 1) {
            Reply q; io.settle(q);
            if (q.sent) { ++r.messages; if (q.response != 1) { r.outcome = Outcome::Fault; return false; } }
            r.outcome = Outcome::Rejected; return false;
        }
        if (value) *value = a.value;
        return true;
    };
    if (g.watts) {
        if (!send(kMsgGetPpt, kParamGetAc, &r.before)) return;
        r.after = r.before;
        if (r.before != g.watts) {
            if (!send(kMsgSetPpt, g.watts, nullptr)) return;
            changed = true;
            if (!send(kMsgGetPpt, kParamGetAc, &r.after)) return;
            if (r.after != g.watts) {
                uint32_t now = 0;
                if (r.before && send(kMsgSetPpt, r.before, nullptr) && send(kMsgGetPpt, kParamGetAc, &now)) r.restored = now == r.before;
                if (r.outcome != Outcome::Fault) r.outcome = Outcome::Unconfirmed;
                return;
            }
        }
    }
    auto floor = [&] { if (!send(kMsgSetSoftMin, g.floor, nullptr)) return false; r.clocks.floor = g.floor; changed = true; return true; };      // clock id 0 = GFXCLK
    if (g.floor < now.floor && !floor()) return;
    if (g.mhz != now.mhz) {
        if (!send(kMsgSetSoftMax, g.mhz ? g.mhz : kNoCap, nullptr)) return;
        r.clocks.mhz = g.mhz; changed = true;
    }
    if (g.floor > now.floor && !floor()) return;
    r.outcome = changed ? Outcome::Applied : Outcome::Same;
}
inline const char *name(Outcome o) {
    switch (o) {
    case Outcome::None: return "nothing done"; case Outcome::Applied: return "in force"; case Outcome::Same: return "in force"; case Outcome::Busy: return "the card is busy (video, a display change)";
    case Outcome::Rejected: return "the power firmware said no"; case Outcome::Unconfirmed: return "the read-back does not show it"; case Outcome::Fault: return "the power firmware did not answer";
    }
    return "?";
}

} // namespace n48prof
