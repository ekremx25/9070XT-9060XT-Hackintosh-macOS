#pragma once
// The HBR3 link keeper. Pure, host-testable, no I/O.
// 17 Dec live: at 157 Hz (HBR3 x4, trained by this driver) the monitor was switched off and on. The
// source kept its stream; the sink came back untrained ("no signal") and nothing retrained it: the
// firmware/RDNA4FB knows only its boot HBR2 link, and no hot-plug handler watches the main connector.
// While OTG0 scans an HBR3 row, the rate tick feeds this machine every 500 ms with the connector's
// hot-plug level and, when it asks, a read-only DPCD look (00100h-00101h, 00202h-00205h, 00600h). It
// answers Relink when the sink is present, awake (D0) and not trained at HBR3 x4 with the stream
// synchronized; mainRateSet then runs the same plan and training again, with its 60 Hz HBR2
// way back if that fails. Bounded: a few attempts per loss, spaced, never while the line is low.
#include <stdint.h>
#include "navi48_main_hbr3.h"
namespace n48hbr3keep {
constexpr uint32_t kLowTicks = 2u;      // a recorded loss: the line low for 2 ticks (1 s); a 1 ms IRQ pulse is never one
constexpr uint32_t kSettleTicks = 4u;   // after a loss, the line high for 2 s before the first look (the panel boots)
constexpr uint32_t kCheckTicks = 4u;    // without a loss, one look every 2 s
constexpr uint32_t kBadLooks = 2u;      // without a loss, 2 looks in a row must say "not trained" (one AUX glitch is never one)
constexpr uint32_t kMaxTries = 3u;      // relinks per loss
constexpr uint32_t kCoolTicks = 10u;    // 5 s between two relinks
constexpr uint32_t kRetryTicks = 120u;  // after kMaxTries failures, a new round after 60 s (a monitor in standby that answers AUX
                                        // with its line high, then is switched on, must not stay dark until the line drops)
enum class Look : uint32_t { None = 0, AuxFailed, Asleep, Trained, Untrained };
struct State {
    uint32_t lowRun = 0, highRun = 0, sinceLook = 0, bad = 0, tries = 0, cool = 0, idle = 0;
    bool loss = false, gaveUp = false;
    uint32_t losses = 0, relinks = 0, looks = 0;
};
// The DPCD look, decided. cfg = 00100h..00101h, st = 00202h..00205h, power = 00600h.
constexpr Look judge(bool read, const uint8_t *cfg, const uint8_t *st, uint8_t power) {
    if (!read || !cfg || !st) return Look::AuxFailed;
    if ((power & 7u) != 1u) return Look::Asleep;
    return (cfg[0] == n48hbr3::Band3 && (cfg[1] & 0x1fu) == 4u && n48hbr3::lanesOk(st) && (st[3] & 1u)) ? Look::Trained : Look::Untrained;
}
// One tick, before any look. true = do the DPCD look now (hpd high, nothing cooling, not given up).
constexpr bool wantLook(State &s, bool hpd) {
    if (s.cool) --s.cool;
    if (!hpd) {
        s.highRun = 0; s.bad = 0;
        if (s.lowRun < 0xffffu && ++s.lowRun == kLowTicks) { s.loss = true; s.tries = 0; s.gaveUp = false; s.cool = 0; ++s.losses; }   // each low period, once
        return false;
    }
    s.lowRun = 0;
    if (s.highRun < 0xffffu) ++s.highRun;
    if (s.gaveUp) { if (++s.idle < kRetryTicks) return false; s.gaveUp = false; s.tries = 0; s.idle = 0; }
    if (s.cool) return false;
    if (s.loss) return s.highRun >= kSettleTicks;
    if (++s.sinceLook < kCheckTicks) return false;
    s.sinceLook = 0;
    return true;
}
// The look's result. true = relink now (the caller then reports the outcome with relinked()).
constexpr bool afterLook(State &s, Look l) {
    ++s.looks;
    if (l == Look::Trained) { s.bad = 0; s.loss = false; s.tries = 0; return false; }
    if (l != Look::Untrained) return false;                  // AUX silent or the sink asleep: wait
    if (!s.loss && ++s.bad < kBadLooks) return false;
    if (s.tries >= kMaxTries) { s.gaveUp = true; s.idle = 0; return false; }
    ++s.tries; ++s.relinks; s.cool = kCoolTicks; s.bad = 0;
    return true;
}
// The relink's outcome. ok = trained and verified at 157 Hz again.
constexpr void relinked(State &s, bool ok) {
    if (ok) { s.loss = false; s.bad = 0; s.tries = 0; }
    else if (s.tries >= kMaxTries) { s.gaveUp = true; s.idle = 0; }
}
// Host checks of the rules above (compile time).
constexpr bool selfTest() {
    const uint8_t cfg3[2] = { n48hbr3::Band3, 0x84 }, cfg2[2] = { n48hbr3::Band2, 0x84 }, cfg0[2] = { 0, 0 };
    const uint8_t ok[4] = { 0x77, 0x77, 0x01, 0x01 }, nosync[4] = { 0x77, 0x77, 0x01, 0x00 }, cr[4] = { 0x11, 0x11, 0x00, 0x00 };
    if (judge(true, cfg3, ok, 1) != Look::Trained || judge(true, cfg3, nosync, 1) != Look::Untrained ||
        judge(true, cfg2, ok, 1) != Look::Untrained || judge(true, cfg0, cr, 1) != Look::Untrained ||
        judge(true, cfg3, ok, 2) != Look::Asleep || judge(false, cfg3, ok, 1) != Look::AuxFailed) return false;
    // Steady and trained: one look every 4 ticks, never a relink.
    State a{};
    for (unsigned i = 0; i < 40; ++i) if (wantLook(a, true) && afterLook(a, Look::Trained)) return false;
    if (a.looks != 10 || a.relinks) return false;
    // A single untrained look is not enough; two in a row are.
    State b{};
    for (unsigned i = 0; i < 4; ++i) if (wantLook(b, true) != (i == 3)) return false;
    if (afterLook(b, Look::Untrained)) return false;
    for (unsigned i = 0; i < 4; ++i) if (wantLook(b, true) != (i == 3)) return false;
    if (!afterLook(b, Look::Untrained) || b.relinks != 1) return false;
    // A 1-tick dip is not a loss; 2 ticks low are. Nothing is looked at while low, then 4 ticks of settle.
    State c{};
    wantLook(c, false); wantLook(c, true);
    if (c.loss) return false;
    if (wantLook(c, false) || wantLook(c, false) || !c.loss || c.losses != 1) return false;
    for (unsigned i = 0; i < 3; ++i) if (wantLook(c, true)) return false;
    if (!wantLook(c, true)) return false;
    if (afterLook(c, Look::AuxFailed) || afterLook(c, Look::Asleep)) return false;       // panel still waking: wait
    if (!afterLook(c, Look::Untrained) || c.tries != 1) return false;                    // after a loss, the first untrained look relinks
    // A failed relink cools 10 ticks, then tries again; 3 tries, then it gives up until the next loss.
    relinked(c, false);
    for (unsigned i = 0; i < 9; ++i) if (wantLook(c, true)) return false;
    if (!wantLook(c, true) || !afterLook(c, Look::Untrained) || c.tries != 2) return false;
    relinked(c, false);
    for (unsigned i = 0; i < 9; ++i) wantLook(c, true);
    if (!wantLook(c, true) || !afterLook(c, Look::Untrained) || c.tries != 3) return false;
    relinked(c, false);
    if (!c.gaveUp) return false;
    for (unsigned i = 0; i < 40; ++i) if (wantLook(c, true)) return false;
    {   // without a new loss, a new round of tries after 60 s
        State e = c;
        for (unsigned i = 40; i < kRetryTicks - 1u; ++i) if (wantLook(e, true)) return false;
        if (!wantLook(e, true) || e.gaveUp || e.tries || !afterLook(e, Look::Untrained) || e.tries != 1) return false;
    }
    wantLook(c, false); wantLook(c, false);                                              // a new loss resets the attempts
    if (c.gaveUp || c.tries || c.losses != 2) return false;
    for (unsigned i = 0; i < 3; ++i) wantLook(c, true);
    if (!wantLook(c, true) || !afterLook(c, Look::Untrained)) return false;
    relinked(c, true);
    if (c.loss || c.tries) return false;
    // The monitor comes back already trained (it kept the link): no relink.
    State d{};
    wantLook(d, false); wantLook(d, false);
    for (unsigned i = 0; i < 3; ++i) wantLook(d, true);
    if (!wantLook(d, true) || afterLook(d, Look::Trained) || d.loss || d.relinks) return false;
    return true;
}
static_assert(selfTest(), "HBR3 link keeper rules");
}   // namespace n48hbr3keep
