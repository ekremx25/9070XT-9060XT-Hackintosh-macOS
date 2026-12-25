// 0.1.199: the undervolt / power limit and the fan curve changed WHILE the system runs, as Linux does it (smu_v14_0_2_od_edit_dpm_table,
// PP_OD_COMMIT_DPM_TABLE). Pure: no kernel, no IO; host test
// tests/uni/tune_live_test.cpp. The kernel's IO and owners are kernel_smu_tune_live.inc.
//
// 0.1.202: what FeatureCtrlMask means to this firmware (0x685000, seen on an RX 9070 XT on 25 Dec 2026): an import takes the features the mask names
// and puts every feature it does NOT name back to stock. A fan curve sent alone (mask 0x10) read back exactly as sent, with Zero RPM on again. So a
// mask names every feature whose value is not the stock one, changed or not, and the ones that go back to stock.
// Linux came to the same rule since (smu_v14_0_2_get_od_feature_mask / _normalize_feature_mask: the mask it commits names every setting the user has
// changed so far and leaves out the ones that are stock), and commits such a table while its displays run.
// That also rules out any change here while the memory clock is raised: naming it or not naming it would both make the firmware look at the memory
// clock again, which it cannot switch while the displays run (n48_tune_pure.h).
//
// One change is a few short messages, each sent once, never repeated:
//   1  export the OverDrive table   (what is in force NOW: the firmware's own answer, not this driver's memory of it)
//   2  import it again with only the asked fields changed
//   3  export it once more: every setting must be as sent
//  2b (0.1.204) the clock floors this start sent as messages of their own go out once more, each once: whatever an import does to the firmware's clock
//     policy, the memory clock the displays stand on is asked for again a millisecond later
//  (4  after a "no" from the firmware: one harmless query, so that the mailbox's answer register reads OK again for the next user)
//  (4, 5  when 3 shows something else: the table of step 1 goes back in and is read, so that nothing half-applied stays)
// A step that cannot start sends nothing and changes nothing. Only an unanswered message is a fault.
#pragma once
#include "n48_tune_pure.h"
#include "n48_app_profile_pure.h"

namespace n48tunelive {

constexpr uint32_t WindowBytes = 512;      // looked at after an export: the 156 bytes of the table and a poisoned rest
static_assert(WindowBytes > n48fan::OdBytes, "the window must show the end of the table");

struct Floor { uint32_t msg = 0, param = 0; };      // SetHardMinByFreq / SetSoftMinByFreq, clock id << 16 | MHz: exactly what the start sent and the firmware took
constexpr uint32_t MaxFloors = 4;

struct Want {
    Floor floors[MaxFloors]; uint32_t floorCount = 0;  // 0.1.204
    bool tune = false; n48tune::Request request;       // request.any() == false: back to stock
    bool fan = false; bool curve = false;              // fan && !curve: the card's own automatic curve again
    n48fan::Request points;                            // points.curve when curve
    int zero = -1;                                     // with fan: Zero RPM 0 off, 1 on, -1 as it is
    // 0.1.203: instead of all that, the power limit and the highest clock of an application (n48_app_profile_pure.h) under the same owners: no table at all
    const n48prof::Goal *limits = nullptr; uint32_t mhzNow = 0; n48prof::Report *limitsReport = nullptr;
    bool any() const { return tune || fan; }
};

enum class Outcome : uint32_t {
    None,
    Applied,        // uploaded, read back, in force
    Same,           // the card already has exactly these values: nothing uploaded
    Busy,           // nothing sent: another user of the card's mailbox (video, a display change); ask again later
    Refused,        // nothing uploaded: the table or the request is not one this driver sends
    Rejected,       // the firmware answered "no": the old values stay
    Unconfirmed,    // the firmware took it, the read-back does not show it
    Fault           // a message was not answered: the mailbox is not used again in this session
};
enum class Why : uint32_t { None, NoCapture, Request, Owner, Window, Export, Layout, Table, Higher, Stage, Import, Readback, Marker, Memory, Floor };
inline const char *whyName(Why w) {
    switch (w) {
    case Why::None: return "ok"; case Why::NoCapture: return "the card's limits were not read at this start"; case Why::Request: return "the setting is not valid";
    case Why::Owner: return "the power firmware is in use"; case Why::Window: return "the transfer window did not hold its test pattern";
    case Why::Export: return "the firmware did not hand out its table"; case Why::Layout: return "the table has an unknown size";
    case Why::Table: return "the table in force is not one this driver knows"; case Why::Higher: return "the result would be outside the limits";
    case Why::Stage: return "the new table did not reach the card's memory"; case Why::Import: return "the firmware said no";
    case Why::Readback: return "the read-back does not show the new values"; case Why::Marker: return "the safety marker could not be written";
    case Why::Floor: return "a clock floor was not answered";
    case Why::Memory: return "with a raised VRAM clock the settings change at a restart";
    }
    return "?";
}
struct Reply { bool sent = false; uint32_t response = 0, value = 0; };     // response 0 = no answer, 1 = OK, anything else = a "no"; value = the argument register of an OK
struct Report {
    Outcome outcome = Outcome::None; Why why = Why::None;
    uint32_t messages = 0, response = 0, mask = 0, uploads = 0, moved = 0;      // moved: bytes outside the settings that the firmware changed itself
    bool restored = false;                                                      // Unconfirmed: the table of before is in force again (read back)
    uint32_t floorsHeld = 0, floorsNo = 0, floorsLost = 0;                      // 0.1.204, after the last import: taken again, refused, not sent
    uint8_t before[n48fan::OdBytes]{}, payload[n48fan::OdBytes]{}, after[n48fan::OdBytes]{};
};

// The request against the board's own limits and this driver's bounds (stock is always allowed). request.memUp is not looked at and never sent
// here: the memory clock can only change at a start (n48_tune_pure.h).
inline bool allowed(const Want &w, const n48tune::Limits &l, const n48fan::Limits &f, const uint8_t *stock) {
    if (!w.any() || !stock || !l.valid || !f.valid) return false;
    if (w.tune && !n48tune::inRange(w.request, l)) return false;
    if (w.fan) {
        if (!f.curve()) return false;
        if (w.curve) { n48fan::Request p = w.points; p.zero = -1; if (!p.curve || n48fan::validate(p, f, stock) != n48fan::Reason::None) return false; }
        if (w.zero > 1 || w.zero < -1 || (w.zero >= 0 && !f.zero())) return false;
    }
    return true;
}

// The table as exported (its mask may still read as the last operation's) is one this driver may change: known layout, inside this driver's bounds.
inline bool known(const uint8_t *raw) {
    uint8_t t[n48fan::OdBytes];
    for (uint32_t i = 0; i < n48fan::OdBytes; ++i) t[i] = i < 4 ? uint8_t(0) : raw[i];
    return n48fan::plausibleOd(t) && n48tune::bounded(t);
}

// The settings a mask can name, each with its bytes.
struct Group { uint32_t bit, at, bytes; };
constexpr Group kGroups[] = {
    {n48tune::BitVf, n48tune::OdVolt, 2 * n48tune::Zones}, {n48tune::BitPpt, n48tune::OdPpt, 2}, {n48tune::BitClk, n48tune::OdClk, 2}, {n48tune::BitMem, n48tune::OdMemMax - 2, 4},
    {n48fan::BitFanCurve, n48fan::OdFanMode, 1}, {n48fan::BitFanCurve, n48fan::OdTemp, 6}, {n48fan::BitFanCurve, n48fan::OdPwm, 6}, {n48fan::BitZeroFan, n48fan::OdZero, 1},
};
inline uint32_t differing(const uint8_t *a, const uint8_t *b) {
    uint32_t mask = 0;
    for (const Group &g : kGroups) for (uint32_t i = g.at; i < g.at + g.bytes; ++i) if (a[i] != b[i]) mask |= 1u << g.bit;
    return mask;
}
inline void putMask(uint8_t *out, uint32_t mask) { for (uint32_t i = 0; i < 4; ++i) out[i] = uint8_t(mask >> (8 * i)); }
inline bool memoryRaised(const uint8_t *cur, const uint8_t *stock) { return (differing(cur, stock) >> n48tune::BitMem) & 1u; }

// cur + the asked fields. Returns what differs from cur (0 = nothing to do); the mask in `out` names that and everything that is not stock.
inline uint32_t build(const uint8_t *cur, const uint8_t *stock, const Want &w, const n48tune::Limits &l, uint8_t *out) {
    using namespace n48fan;
    for (uint32_t i = 0; i < OdBytes; ++i) out[i] = i < 4 ? uint8_t(0) : cur[i];
    if (w.tune) {
        if (l.volt) for (uint32_t i = 0; i < n48tune::Zones; ++i) n48tune::put16(out + n48tune::OdVolt + 2 * i, -int(w.request.uvMv));
        if (l.ppt) n48tune::put16(out + n48tune::OdPpt, -w.request.pptCut);
        if (l.clk) n48tune::put16(out + n48tune::OdClk, -w.request.clkCut);
    }
    if (w.fan) {
        out[OdFanMode] = w.curve ? ModeManualLinear : stock[OdFanMode];
        for (uint32_t k = 0; k < 6; ++k) {
            if (w.curve && k >= Points) break;      // the sixth point stays as it is, as in n48fan::build
            out[OdTemp + k] = w.curve ? w.points.temp[k] : stock[OdTemp + k];
            out[OdPwm + k] = w.curve ? w.points.pwm[k] : stock[OdPwm + k];
        }
        if (w.zero >= 0) out[OdZero] = uint8_t(w.zero);
    }
    const uint32_t changed = differing(out, cur);
    putMask(out, changed | differing(out, stock));
    return changed;
}
// The read-back: every byte of the settings area as sent. Behind it (64 on: the full-control mirror, spares) the firmware may keep its own values;
// what moved there is counted and logged, never sent.
constexpr uint32_t SettingsEnd = 64;
inline bool shows(const uint8_t *sent, const uint8_t *read, uint32_t &moved) {
    moved = 0;
    for (uint32_t i = 4; i < SettingsEnd; ++i) if (sent[i] != read[i]) return false;
    for (uint32_t i = SettingsEnd; i < n48fan::OdBytes; ++i) if (!n48fan::dynamicField(i) && sent[i] != read[i]) ++moved;
    return known(read);
}

// IO needs: owns(), poison(byte), exportTable(Reply&), copy(dst, bytes), stage(payload), importTable(Reply&), floor(Floor, Reply&), settle(Reply&).
// A send that returns with sent == false sent nothing.
template<class IO> void run(IO &io, const Want &w, const n48tune::Limits &l, const n48fan::Limits &f, const uint8_t *stock, Report &r) {
    r = Report{};
    auto end = [&](Outcome o, Why y) { r.outcome = o; r.why = y; };
    if (!allowed(w, l, f, stock)) return end(Outcome::Refused, Why::Request);
    if (!io.owns()) return end(Outcome::Busy, Why::Owner);
    uint8_t raw[WindowBytes];
    // 0 = read, else the outcome
    auto read = [&](uint8_t pattern, uint8_t *dst) -> Outcome {
        if (!io.poison(pattern)) { r.why = Why::Window; return Outcome::Refused; }
        Reply a; io.exportTable(a);
        if (!a.sent) { r.why = Why::Owner; return Outcome::Busy; }
        ++r.messages; r.response = a.response;
        if (!a.response) { r.why = Why::Export; return Outcome::Fault; }
        if (a.response != 1) {
            r.why = Why::Export; Reply q; io.settle(q); if (q.sent) { ++r.messages; if (q.response != 1) return Outcome::Fault; }
            return Outcome::Refused;
        }
        if (!io.copy(raw, WindowBytes)) { r.why = Why::Window; return Outcome::Refused; }
        uint32_t changed = 0;
        for (uint32_t i = 0; i < WindowBytes; ++i) if (raw[i] != pattern) changed = i + 1;
        if (changed != n48fan::OdBytes) { r.why = Why::Layout; return Outcome::Refused; }
        for (uint32_t i = 0; i < n48fan::OdBytes; ++i) dst[i] = raw[i];
        return Outcome::None;
    };
    // false = a message without an answer
    auto hold = [&]() -> bool {
        r.floorsHeld = r.floorsNo = r.floorsLost = 0;
        for (uint32_t i = 0; i < w.floorCount && i < MaxFloors; ++i) {
            Reply q; io.floor(w.floors[i], q);
            if (!q.sent) { ++r.floorsLost; continue; }
            ++r.messages; r.response = q.response;
            if (!q.response) return false;
            if (q.response == 1) { ++r.floorsHeld; continue; }
            ++r.floorsNo;
            Reply s; io.settle(s); if (s.sent) { ++r.messages; if (s.response != 1) return false; }
        }
        return true;
    };
    const Outcome first = read(0xa5, r.before);
    if (first != Outcome::None) return end(first, r.why);
    if (!known(r.before)) return end(Outcome::Refused, Why::Table);
    if (memoryRaised(r.before, stock)) return end(Outcome::Refused, Why::Memory);
    const uint32_t changed = build(r.before, stock, w, l, r.payload);
    r.mask = n48fan::u32(r.payload);
    if (!changed) { for (uint32_t i = 0; i < n48fan::OdBytes; ++i) r.after[i] = r.before[i]; return end(Outcome::Same, Why::None); }
    if (!n48tune::bounded(r.payload)) return end(Outcome::Refused, Why::Higher);
    if (!io.stage(r.payload)) return end(Outcome::Refused, Why::Stage);
    Reply a; io.importTable(a);
    if (!a.sent) return end(Outcome::Busy, Why::Owner);
    ++r.messages; ++r.uploads; r.response = a.response;
    if (!a.response) return end(Outcome::Fault, Why::Import);
    if (a.response != 1) {
        Reply q; io.settle(q);
        if (q.sent) { ++r.messages; if (q.response != 1) return end(Outcome::Fault, Why::Import); }
        return end(Outcome::Rejected, Why::Import);
    }
    if (!hold()) return end(Outcome::Fault, Why::Floor);
    const Outcome second = read(0x5a, r.after);
    if (second == Outcome::Fault) return end(second, r.why);
    if (second == Outcome::None && shows(r.payload, r.after, r.moved)) return end(Outcome::Applied, Why::None);
    if (second != Outcome::None) return end(Outcome::Unconfirmed, Why::Readback);
    // The firmware answered every message and shows something else: the table of before goes back in, once, and is read.
    uint8_t back[n48fan::OdBytes], now[n48fan::OdBytes];
    for (uint32_t i = 0; i < n48fan::OdBytes; ++i) back[i] = r.before[i];
    putMask(back, differing(back, stock) | differing(back, r.after) | changed);
    if (!io.stage(back)) return end(Outcome::Unconfirmed, Why::Readback);
    Reply b; io.importTable(b);
    if (!b.sent) return end(Outcome::Unconfirmed, Why::Readback);
    ++r.messages; ++r.uploads;
    if (!b.response) return end(Outcome::Fault, Why::Import);
    if (b.response != 1) {
        Reply q; io.settle(q);
        if (q.sent) { ++r.messages; if (q.response != 1) return end(Outcome::Fault, Why::Import); }
        return end(Outcome::Unconfirmed, Why::Readback);
    }
    if (!hold()) return end(Outcome::Fault, Why::Floor);
    const Outcome third = read(0xa5, now);
    if (third == Outcome::Fault) return end(third, r.why);
    uint32_t moved = 0;
    r.restored = third == Outcome::None && shows(back, now, moved);
    end(Outcome::Unconfirmed, Why::Readback);
}
// Was the tuning of the card changed or possibly changed by this run?
inline bool touched(const Report &r) { return r.uploads != 0 && r.outcome != Outcome::Rejected; }
// Is the tuning that was in force before still (or again) the one in force?
inline bool kept(const Report &r) { return r.outcome == Outcome::Busy || r.outcome == Outcome::Refused || r.outcome == Outcome::Rejected || (r.outcome == Outcome::Unconfirmed && r.restored); }
// What the run marker (n48_tune_pure.h) must say afterwards; '\0' = leave it. `tuned` = a voltage / power reduction is asked for,
// `before` = one was in force before this change.
inline char markAfter(const Report &r, bool tune, bool tuned, bool before) {
    if (!tune) return before && (r.outcome == Outcome::Fault || r.outcome == Outcome::Unconfirmed) ? '2' : '\0';
    switch (r.outcome) {
    case Outcome::Applied: case Outcome::Same: return tuned ? '\0' : '0';      // '1' was written before the upload
    case Outcome::Rejected: case Outcome::Unconfirmed: case Outcome::Fault: return '2';
    default: return before ? '\0' : '0';       // nothing sent: the saved setting is for the next start
    }
}

} // namespace n48tunelive
