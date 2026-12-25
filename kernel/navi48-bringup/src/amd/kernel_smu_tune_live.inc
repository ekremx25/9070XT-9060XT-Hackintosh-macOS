// 0.1.199: the undervolt / power limit and the fan curve changed while the system runs (n48_tune_live_pure.h). Included after
// kernel_smu_dp_thermal.inc: under the kept DisplayPort owner it runs exactly like the temperature reading (the same capture object, the same
// pinned table address, the same few 1 ms messages), without one it runs like the RX 9060 XT's sensor reading (kernel_live_telemetry.inc).
// Values are never taken from a caller: they come from NVRAM, which only an administrator can write.
#include "n48_tune_live_pure.h"
static n48tunelive::Report gTuneLive;
static void smu_app_profile_forget();      // kernel_smu_app_profile.inc
// 0.1.204: the floors of this start, as they were sent and taken: UCLK (what holds the displays), FCLK, GFX; on Navi 44 its own pair.
static void smu_tune_live_floors(const DeviceContext &dev, n48tunelive::Want &w) {
    auto add = [&](uint32_t msg, uint32_t clk, uint32_t mhz) { if (mhz && mhz < 0xffffu && w.floorCount < n48tunelive::MaxFloors) w.floors[w.floorCount++] = {msg, clk << 16 | mhz}; };
    n48dpmem::BootFloor u{};
    const bool held = smu_boot_uclk_receipt(dev, &u);
    add(PPSMC::SetHardMinByFreq, 2u, held ? u.mhz : g704MemFloorMHz[0]);
    if (g704MemFloorMHz[1]) add(PPSMC::SetHardMinByFreq, 3u, g704MemFloorMHz[1]); else add(PPSMC::SetSoftMinByFreq, 3u, g704FclkMinAcked);
    add(PPSMC::SetSoftMinByFreq, 0u, g704GfxMinAcked);
}
struct SmuTuneLiveIO {
    const DeviceContext &dev; const n48captureboot::ReadTicket &ticket;
    DpThermalCapture *dp;                    // the DisplayPort owner's guard, or nullptr = the shared path (idle or video DAL owner, taken by the caller)
    uint64_t generation, offset, end;
    static constexpr uint64_t kAnswerUs = 1000000;      // one message; the known answers take about 1 ms
    bool slot() const {
        const auto &a = gDriverTableBootAddress;
        return a.acknowledged && a.dev == &dev && a.bar0 == dev.bar0 && a.offset == offset && a.serial && a.serial <= smu_traffic_serial() &&
            a.generation == generation && dev.vramMcBase && dev.vramMcBase <= UINT64_MAX - offset && a.mc == dev.vramMcBase + offset && dev.bar0 &&
            navi48_bar0_write_combined() && !(offset & 0xffffu) && offset <= dev.bar0Size && kSMUDriverTableSize <= dev.bar0Size - offset &&
            offset <= dev.vramLimit && kSMUDriverTableSize <= dev.vramLimit - offset && offset <= dev.vramSizeBytes && kSMUDriverTableSize <= dev.vramSizeBytes - offset;
    }
    bool owns() const {
        if (probe_now_us() >= end || !ticket.current(&dev) || __atomic_load_n(&gSmuOwner, __ATOMIC_ACQUIRE) != current_thread() || !gSmuDepth ||
            !dev.smuOnline || __atomic_load_n(&gSmuResumeLadder, __ATOMIC_ACQUIRE) || __atomic_load_n(&dev.smuMetrics.generation, __ATOMIC_ACQUIRE) != generation ||
            dev.smuMetrics.activeGeneration != generation || !slot()) return false;
        if (dp) return dp->owns();
        return !smu_dp_policy_owned() && !vcnrtOtherSmuOwner() &&
            (!n48vcnrt::powerReserved() || (!n48vcnrt::keptOwnerReservation() && vcnrtOwnerHeld()));
    }
    bool poison(uint8_t pattern) {
        if (!owns() || !smu_table_hdp_available(dev)) return false;
        bar0_memset_vram(dev, offset, uint32_t(pattern) * 0x01010101u, n48tunelive::WindowBytes);
        if (!smu_table_publish_cpu_writes(dev, [&] { return owns(); })) return false;
        const volatile uint8_t *p = dev.bar0 + offset;
        for (uint32_t i = 0; i < n48tunelive::WindowBytes; ++i) if (p[i] != pattern) return false;
        return owns();
    }
    // One message, no retry. The boot's DPM snapshot (UCLK / FCLK / display clock levels) stays valid: an OverDrive table with only the GFX
    // voltage, GFX clock, power and fan bits does not change any of them, so smu_boot_dpm_before_ppsmc is not asked (it would end the 160 Hz hold).
    void send(uint32_t msg, uint32_t param, n48tunelive::Reply &out) {
        out = {};
        uint32_t dal[3]{}, after[3]{};
        probe_mailbox_snapshot(dev, dal, n48dal::kRegMsg, n48dal::kRegArg, n48dal::kRegResp);
        const bool dalIdle = dal[2] == SMUResp::OK || (!dal[0] && !dal[1] && !dal[2]);
        if (!owns() || !dalIdle || __atomic_load_n(&gPpsmcEarlyPending, __ATOMIC_ACQUIRE) || smu_traffic_serial() == UINT64_MAX) return;
        const uint64_t start = probe_now_us();
        smu_note_traffic(); out.sent = true;
        WREG32(dev, n48dal::kPpsmcResp, 0); WREG32(dev, n48dal::kPpsmcArg, param); WREG32(dev, n48dal::kPpsmcMsg, msg);
        uint32_t resp = 0;
        for (uint32_t i = 0; i < 1100u; ++i) { resp = RREG32(dev, n48dal::kPpsmcResp); if (resp || probe_now_us() - start >= kAnswerUs) break; IOSleep(1); }
        probe_mailbox_snapshot(dev, after, n48dal::kRegMsg, n48dal::kRegArg, n48dal::kRegResp);
        const bool ours = RREG32(dev, n48dal::kPpsmcMsg) == msg && dal[0] == after[0] && dal[1] == after[1] && dal[2] == after[2];
        out.response = resp == 0xFFFFFFFFu || !ours ? 0u : resp;
        if (out.response == SMUResp::OK) out.value = RREG32(dev, n48dal::kPpsmcArg);
        SMU_LOG("tune live: message %#x %u: answer %#x in %llu us%s", msg, param, resp, (unsigned long long)(probe_now_us() - start), ours ? "" : " (another writer)");
        if (!out.response) {      // uncertain: nobody writes to this mailbox again in this session
            __atomic_store_n(&gPpsmcEarlyPending, 1u, __ATOMIC_RELEASE);
            __atomic_store_n(&gLiveMetricsFault, 1u, __ATOMIC_RELEASE);
            smu_boot_dpm_invalidate();
        }
    }
    bool answered() const { return RREG32(dev, n48dal::kPpsmcResp) == SMUResp::OK; }
    void exportTable(n48tunelive::Reply &o) { o = {}; if (answered()) send(PPSMC::TransferTableSmu2Dram, 8, o); }
    void importTable(n48tunelive::Reply &o) { o = {}; if (answered()) send(PPSMC::TransferTableDram2Smu, 8, o); }
    // 0.1.203: the three messages of an application's profile and nothing else (the parameters come from n48prof::run)
    void message(uint32_t msg, uint32_t param, n48prof::Reply &o) {
        o = {};
        if ((msg != n48prof::kMsgGetPpt && msg != n48prof::kMsgSetPpt && msg != n48prof::kMsgSetSoftMax) || !answered()) return;
        n48tunelive::Reply r; send(msg, param, r); o.sent = r.sent; o.response = r.response; o.value = r.value;
    }
    void settle(n48prof::Reply &o) { n48tunelive::Reply r; settle(r); o.sent = r.sent; o.response = r.response; o.value = r.value; }
    void floor(const n48tunelive::Floor &f, n48tunelive::Reply &o) {
        o = {};
        if ((f.msg == PPSMC::SetHardMinByFreq || f.msg == PPSMC::SetSoftMinByFreq) && answered()) send(f.msg, f.param, o);
    }
    void settle(n48tunelive::Reply &o) { send(PPSMC::GetSmuVersion, 0, o); }      // after a "no": a harmless query, its OK replaces the "no" in the answer register
    bool copy(uint8_t *dst, uint32_t bytes) {
        if (bytes != n48tunelive::WindowBytes || !owns()) return false;
        const volatile uint8_t *p = dev.bar0 + offset;
        __asm__ __volatile__("mfence" ::: "memory");
        for (uint32_t i = 0; i < bytes; ++i) dst[i] = p[i];
        __asm__ __volatile__("mfence" ::: "memory");
        for (uint32_t i = 0; i < bytes; ++i) if (dst[i] != p[i]) return false;
        return owns();
    }
    bool stage(const uint8_t *src) {
        if (!owns()) return false;
        bar0_memcpy_to_vram(dev, offset, src, n48fan::OdBytes);
        if (!smu_table_publish_cpu_writes(dev, [&] { return owns(); })) return false;
        const volatile uint8_t *p = dev.bar0 + offset;
        for (uint32_t i = 0; i < n48fan::OdBytes; ++i) if (p[i] != src[i]) return false;
        return owns();
    }
};
// The caller holds the mailbox lock and the owner of its path (token != 0: the DisplayPort owner). r->messages is what the caller's receipt moves by.
void smu_tune_live_locked(const DeviceContext &dev, const n48captureboot::ReadTicket &ticket, uint32_t token, const n48tunelive::Want &want, n48tunelive::Report &r) {
    r = n48tunelive::Report{};
    r.outcome = n48tunelive::Outcome::Busy; r.why = n48tunelive::Why::Owner;
    const auto &probe = gZeroRpmProbe;
    if (want.limits ? !want.limitsReport : n48fan::qualifyGeneric(probe) != n48zero::Reason::None) { r.outcome = n48tunelive::Outcome::Refused; r.why = n48tunelive::Why::NoCapture; return; }
    const auto &a = gDriverTableBootAddress;
    if (!ticket.current(&dev) || !dev.rmmio || uint64_t(n48dal::kPpsmcResp) * 4 + 4 > dev.rmmioSize || !dev.ip.isResolved(IPBlock::MP1, 1) ||
        SOC15_REG_OFFSET_BIDX(dev, IPBlock::MP1, 1, MP1Regs::C2PMSG_66) != n48dal::kPpsmcMsg ||
        SOC15_REG_OFFSET_BIDX(dev, IPBlock::MP1, 1, MP1Regs::C2PMSG_82) != n48dal::kPpsmcArg ||
        SOC15_REG_OFFSET_BIDX(dev, IPBlock::MP1, 1, MP1Regs::C2PMSG_90) != n48dal::kPpsmcResp ||
        dev.vramBase > UINT64_MAX - kSMUDriverTableVRAMOffset || gLiveMetricsActive || gDpThermalActive) return;
    const uint64_t start = probe_now_us(), offset = dev.vramBase + kSMUDriverTableVRAMOffset, end = start + 4 * SmuTuneLiveIO::kAnswerUs;
    auto limits = [&](SmuTuneLiveIO &io) {      // 0.1.203
        n48prof::run(io, *want.limits, want.mhzNow, *want.limitsReport);
        const auto o = want.limitsReport->outcome;
        r.messages = want.limitsReport->messages; r.response = want.limitsReport->response;
        r.outcome = o == n48prof::Outcome::Fault ? n48tunelive::Outcome::Fault : o == n48prof::Outcome::Busy ? n48tunelive::Outcome::Busy : n48tunelive::Outcome::Same;
        r.why = n48tunelive::Why::None;
    };
    const auto fan = want.limits ? n48fan::Limits{} : n48fan::locateLimits(probe.samples[0].raw, probe.samples[0].changedEnd);
    const auto lim = want.limits ? n48tune::Limits{} : n48tune::limits(fan, probe.samples[0].raw);
    if (!want.limits) { gFanLimits = fan; smu_tune_read_limits(fan, probe); }
    N48LogQuiet quiet;      // as the temperature reading: a verbose console must not stretch the hold
    if (token) {
        n48dpmem::BootTables tables{};
        if (!smu_boot_dpm_copy(dev, &tables)) return;
        DpThermalCapture guard{dev, token, tables.epoch, a.generation, offset, end};
        SmuTuneLiveIO io{dev, ticket, &guard, a.generation, offset, end};
        if (want.limits) return limits(io);
        n48tunelive::run(io, want, lim, fan, probe.samples[2].raw, r);
    } else {
        SmuTuneLiveIO io{dev, ticket, nullptr, a.generation, offset, end};
        if (want.limits) return limits(io);
        n48tunelive::run(io, want, lim, fan, probe.samples[2].raw, r);
    }
}
// One attempt (the driver's own thread call, no lock held). `tune` / `fan`: which saved setting is asked for. Returns true when the card's
// mailbox was busy and the caller should come back; *text = one line for the registry and the log.
bool smu_tune_live_attempt(DeviceContext &dev, const n48captureboot::ReadTicket &ticket, bool tune, bool fan, bool last, char *text, size_t cap) {
    using namespace n48tunelive;
    Want w; const bool before = gTuneInForce; bool memoryLater = false;
    if (tune) {
        char t[24] = {}; const size_t tl = navi48_nvram_text("navi48-tune", t, sizeof t - 1);
        const auto why = tl ? n48tune::parse(t, tl, w.request) : n48tune::Reason::NoRequest;
        if (why != n48tune::Reason::None && why != n48tune::Reason::NoRequest) { snprintf(text, cap, "refused: undervolt: %s", n48tune::reasonName(why)); return false; }
        w.tune = true;
        const uint32_t now = gTuneInForce ? gTuneRequest.memUp : 0u;      // the memory clock of this session stays; a new one is for the next start
        w.request.pptCut = gPowerByMessage ? 0 : w.request.pptCut;      // 0.1.203: the power limit is slot 0 of the profiles
        memoryLater = w.request.memUp != now;
        w.request.memUp = now;
    }
    if (fan) {
        char c[64] = {}; const size_t cl = navi48_nvram_text("navi48-fan-curve", c, sizeof c - 1);
        w.fan = true;
        if (cl) {
            const auto why = n48fan::parseCurve(c, cl, w.points);
            if (why != n48fan::Reason::None) { snprintf(text, cap, "refused: fan curve: %s", n48fan::reasonName(why)); return false; }
            w.curve = true;
        }
        // Zero RPM as a start reads it (smu_fan_generic_request, smu_zero_rpm_capture_then_features): the saved value, else the start switch, else the card's own
        char z[8] = {}; const size_t zl = navi48_nvram_text("navi48-fan-zero", z, sizeof z - 1);
        uint32_t off = 0;
        if (zl && (z[0] == '0' || z[0] == '1') && (zl == 1 || z[1] == '\0')) w.zero = z[0] - '0';
        else if (PE_parse_boot_argn("navi48-zero-rpm-off", &off, sizeof off) && off == 1) w.zero = 0;
        else w.zero = gZeroRpmProbe.samples[2].raw[n48fan::OdZero] == 1 ? 1 : 0;
        if (!n48fan::locateLimits(gZeroRpmProbe.samples[0].raw, gZeroRpmProbe.samples[0].changedEnd).zero()) w.zero = -1;
    }
    const bool tuned = w.tune && w.request.any();
    if (before && gTuneRequest.memUp) {      // nothing is sent: see n48_tune_live_pure.h. The marker goes on guarding the tuning that is in force
        if (navi48_tune_marked() != '1') (void)navi48_tune_mark('1');
        snprintf(text, cap, "next start: %s", whyName(Why::Memory)); return false;
    }
    if (__atomic_load_n(&gLiveMetricsFault, __ATOMIC_ACQUIRE)) { snprintf(text, cap, "refused: the power firmware did not answer earlier in this session"); return false; }
    // looked at before the marker is written, so that waiting for a long video does not write NVRAM: under the DisplayPort owner a powered video engine excludes this path
    if (!last && (smu_dp_policy_owned() ? smu_query_probe_owned() : vcnrtOtherSmuOwner())) { snprintf(text, cap, "waiting: the video engine is in use"); return true; }
    if (tuned && navi48_tune_marked() != '1' && !navi48_tune_mark('1')) { snprintf(text, cap, "refused: %s", whyName(Why::Marker)); return false; }      // no marker, no tuning
    smu_tune_live_floors(dev, w);
    Report r;
    if (smu_dp_policy_owned()) n48dcn::tuneLive(ticket, w, r); else n48vcnrt::tuneLive(dev, ticket, w, r);
    if (r.outcome == Outcome::Busy && !last) { snprintf(text, cap, "waiting: %s", whyName(r.why)); return true; }
    gTuneLive = r;
    if (r.uploads) smu_app_profile_forget();      // the caller asks for the profile again: its power limit and highest clock may be the firmware's own now
    if (const char m = markAfter(r, w.tune, tuned, before)) if (navi48_tune_marked() != m) (void)navi48_tune_mark(m);
    const bool ok = r.outcome == Outcome::Applied || r.outcome == Outcome::Same;
    if (ok) {      // from here on this is what a wake from sleep sends again
        if (w.tune) { gTuneLatched = true; gTuneRequest = w.request; gTuneInForce = tuned; gTuneStart = tuned ? n48tune::Start::Apply : n48tune::Start::None;
                      gTuneReason = uint32_t(tuned ? n48tune::Reason::None : n48tune::Reason::NoRequest); }
        if (w.fan) { const int zero = w.zero >= 0 ? w.zero : gFanRequest.zero; gFanRequest = w.points; gFanRequest.zero = zero; gFanRequest.curve = w.curve; gFanLiveInForce = true; gFanReason = 0; }
        __atomic_store_n(&gFanLiveZero, int(r.after[n48fan::OdZero] == 1), __ATOMIC_RELEASE);      // what the 160 Hz qualification must expect of the fans
    } else if (w.tune && !kept(r)) {
        gTuneRequest = w.request; gTuneInForce = false; gTuneStart = n48tune::Start::Hold; gTuneReason = uint32_t(n48tune::Reason::Firmware);
    }
    snprintf(text, cap, "%s: %s%s%s%s", ok ? "applied" : r.outcome == Outcome::Busy ? "not now" : r.outcome == Outcome::Rejected ? "rejected" : r.outcome == Outcome::Refused ? "refused" : "failed",
             w.tune ? "undervolt" : "", w.tune && w.fan ? " and " : "", w.fan ? "fan curve" : "", ok ? r.outcome == Outcome::Same ? " (already in force)" : " (read back)" : "");
    if (!ok) { const size_t used = strlen(text); if (used + 3 < cap) snprintf(text + used, cap - used, ": %s%s", whyName(r.why), r.restored ? "; the settings of before are in force again" : ""); }
    if (ok && r.uploads && r.floorsHeld < w.floorCount) { const size_t used = strlen(text); if (used + 3 < cap) snprintf(text + used, cap - used, "; clock floors: %u of %u confirmed", r.floorsHeld, w.floorCount); }
    if (ok && memoryLater) { const size_t used = strlen(text); if (used + 3 < cap) snprintf(text + used, cap - used, "; the memory clock changes at the next start"); }
    char words[96]; smu_tune_words(w.tune ? w.request : gTuneRequest, words, sizeof words);
    SMU_LOG("tune live: %s; mask %#x, %u message(s), %u upload(s), last answer %#x, %u other byte(s) moved; clock floors again: %u taken, %u refused, %u not sent; asked: %s", text, r.mask, r.messages, r.uploads, r.response, r.moved, r.floorsHeld, r.floorsNo, r.floorsLost, words);
    if ((r.outcome == Outcome::Unconfirmed || r.moved) && r.after[n48fan::OdMaxOp])      // which bytes the firmware shows differently
        for (uint32_t i = 4, n = 0; i < n48fan::OdBytes && n < 12; ++i)
            if (!n48fan::dynamicField(i) && r.after[i] != r.payload[i]) { ++n; SMU_LOG("tune live: byte %u: was %#x, sent %#x, reads %#x", i, r.before[i], r.payload[i], r.after[i]); }
    return false;
}
