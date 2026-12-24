// 0.1.199: the undervolt / power limit and the fan curve changed WHILE the system runs, as Linux does it (smu_v14_0_2_od_edit_dpm_table,
// PP_OD_COMMIT_DPM_TABLE: one upload whose FeatureCtrlMask names only the settings of this one operation). Pure: no kernel, no IO; host test
// tests/uni/tune_live_test.cpp. The kernel's IO and owners are kernel_smu_tune_live.inc.
//
// One change is at most four short messages, each sent once, never repeated:
//   1  export the OverDrive table   (what is in force NOW: the firmware's own answer, not this driver's memory of it)
//   2  import it again with only the asked fields changed
//   3  export it once more: every byte must be as sent
//  (4  after a "no" from the firmware: one harmless query, so that the mailbox's answer register reads OK again for the next user)
// A step that cannot start sends nothing and changes nothing. Only an unanswered message is a fault.
#pragma once
#include "n48_tune_pure.h"

namespace n48tunelive {

constexpr uint32_t WindowBytes = 512;      // looked at after an export: the 156 bytes of the table and a poisoned rest
static_assert(WindowBytes > n48fan::OdBytes, "the window must show the end of the table");

struct Want {
    bool tune = false; n48tune::Request request;       // request.any() == false: back to stock
    bool fan = false; bool curve = false;              // fan && !curve: the card's own automatic curve again
    n48fan::Request points;                            // points.curve when curve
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
enum class Why : uint32_t { None, NoCapture, Request, Owner, Window, Export, Layout, Table, Higher, Stage, Import, Readback, Marker };
inline const char *whyName(Why w) {
    switch (w) {
    case Why::None: return "ok"; case Why::NoCapture: return "the card's limits were not read at this start"; case Why::Request: return "the setting is not valid";
    case Why::Owner: return "the power firmware is in use"; case Why::Window: return "the transfer window did not hold its test pattern";
    case Why::Export: return "the firmware did not hand out its table"; case Why::Layout: return "the table has an unknown size";
    case Why::Table: return "the table in force is not one this driver knows"; case Why::Higher: return "the result would be outside the limits";
    case Why::Stage: return "the new table did not reach the card's memory"; case Why::Import: return "the firmware said no";
    case Why::Readback: return "the read-back does not show the new values"; case Why::Marker: return "the safety marker could not be written";
    }
    return "?";
}
struct Reply { bool sent = false; uint32_t response = 0; };     // response 0 = no answer, 1 = OK, anything else = a "no"
struct Report {
    Outcome outcome = Outcome::None; Why why = Why::None;
    uint32_t messages = 0, response = 0, mask = 0, uploads = 0;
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
    }
    return true;
}

// The table as exported (its mask may still read as the last operation's) is one this driver may change: known layout, inside this driver's bounds.
inline bool known(const uint8_t *raw) {
    uint8_t t[n48fan::OdBytes];
    for (uint32_t i = 0; i < n48fan::OdBytes; ++i) t[i] = i < 4 ? uint8_t(0) : raw[i];
    return n48fan::plausibleOd(t) && n48tune::bounded(t);
}

// cur + the asked fields; the mask names only what differs. Returns the mask (0 = nothing to do).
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
    }
    auto differs = [&](uint32_t from, uint32_t bytes) { for (uint32_t i = from; i < from + bytes; ++i) if (out[i] != cur[i]) return true; return false; };
    uint32_t mask = 0;
    if (differs(n48tune::OdVolt, 2 * n48tune::Zones)) mask |= 1u << n48tune::BitVf;
    if (differs(n48tune::OdPpt, 2)) mask |= 1u << n48tune::BitPpt;
    if (differs(n48tune::OdClk, 2)) mask |= 1u << n48tune::BitClk;
    if (differs(OdFanMode, 1) || differs(OdTemp, 6) || differs(OdPwm, 6)) mask |= 1u << BitFanCurve;
    out[0] = uint8_t(mask); out[1] = uint8_t(mask >> 8);
    return mask;
}

// IO needs: owns(), poison(byte), exportTable(Reply&), copy(dst, bytes), stage(payload), importTable(Reply&), settle(Reply&).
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
    const Outcome first = read(0xa5, r.before);
    if (first != Outcome::None) return end(first, r.why);
    if (!known(r.before)) return end(Outcome::Refused, Why::Table);
    r.mask = build(r.before, stock, w, l, r.payload);
    if (!r.mask) { for (uint32_t i = 0; i < n48fan::OdBytes; ++i) r.after[i] = r.before[i]; return end(Outcome::Same, Why::None); }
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
    const Outcome second = read(0x5a, r.after);
    if (second == Outcome::Fault) return end(second, r.why);
    if (second != Outcome::None || !n48fan::inForce(r.payload, r.after)) return end(Outcome::Unconfirmed, Why::Readback);
    end(Outcome::Applied, Why::None);
}
// Was the tuning of the card changed or possibly changed by this run?
inline bool touched(const Report &r) { return r.uploads != 0 && r.outcome != Outcome::Rejected; }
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
