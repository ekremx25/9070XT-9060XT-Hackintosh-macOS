// roadmap-4k160 UNI (18 Nov): the GENERIC fan upload's kernel IO (pure logic: n48_fan_pure.h / n48_fan_apply.h). Private 704 startup only,
// the same window, owner and VRAM transfer area as the exact-board Zero RPM switch (kernel_smu_zero_rpm_apply.inc); its stage/upload
// differ only in WHAT they accept: the one payload n48fan::build made from this boot's own capture.
#include "n48_fan_apply.h"
#include "n48_tune_pure.h"
static n48zero::Report gFanGeneric;
static uint32_t gFanGenericPublished;
static n48fan::Request gFanRequest;
static n48fan::Limits gFanLimits;
static uint32_t gFanReason;   // n48fan::Reason of the request (format / validation), 0 = ok
static uint8_t gFanPayload[n48fan::OdBytes];
// 0.1.198: undervolt / lower power limit (n48_tune_pure.h), in the same upload. The decision is made once per boot (a resume from sleep starts the
// power firmware again and must send the same table again, without reading its own run marker as a crash).
static n48tune::Request gTuneRequest;
static n48tune::Limits gTuneLimits;
static bool gTuneLimitsRead;
static uint32_t gTuneWatts, gTuneMsgWatts;          // 0.1.200: the board's own power limit, 0 = not found; 0.1.203: the most a message may ask for
// 0.1.203: the power limit goes to the firmware as a message after the start (n48_app_profile_pure.h), not as a percentage in this table. Off (as before)
// after a start on which the firmware did not take that message: NVRAM navi48-profiles-run = 2, which RDNA4 Control clears with the next save.
static bool gPowerByMessage, gPowerBaseInForce;
static int gPowerBaseCut;            // the OC page's power setting, per cent below the board's limit (negative = above)
static uint32_t gTuneMemStock, gTuneMemRoom;      // 0.1.201: the stock highest memory clock (0 = not one this driver knows) and how far above it a request may go
static bool gTuneMemoryMissed;       // 0.1.201: this start asked for a higher memory clock and does not run at it (kernel_smu_dp_thermal.inc)
// From this start's own capture (combo table, OverDrive table), all of it before anything is changed. The memory clock is offered on Navi 48 only.
static void smu_tune_read_limits(const n48fan::Limits &f, const n48odprobe::Report &p) {
    gTuneLimits = n48tune::limits(f, p.samples[0].raw);
    if (card().kind != CardKind::Navi48) gTuneLimits.mem = false;
    gTuneWatts = n48tune::boardWatts(f, p.samples[0].raw, p.samples[0].changedEnd, &gTuneMsgWatts);
    gTuneMemStock = n48tune::memStock(p.samples[2].raw); gTuneMemRoom = n48tune::maxMemUp(gTuneLimits, p.samples[2].raw);
    gTuneLimitsRead = true;
}
static inline const char *smu_tune_plus(int v) { return v > 0 ? "+" : ""; }
static void smu_tune_words(const n48tune::Request &r, char *out, size_t cap) {      // as the page shows it: offsets from stock
    snprintf(out, cap, "voltage %s%u mV, power %s%d %%, clock %s%d MHz, memory %s%u MHz", r.uvMv ? "-" : "", r.uvMv, smu_tune_plus(-r.pptCut), -r.pptCut,
             smu_tune_plus(-r.clkCut), -r.clkCut, r.memUp ? "+" : "", r.memUp);
}
static n48tune::Start gTuneStart = n48tune::Start::None;
static bool gTuneLatched, gTuneInForce;
static int gFanLiveZero = -1;      // 0.1.202: Zero RPM as the last live read-back shows it (0 / 1), -1 = no live change in this SMU lifetime
static bool gFanLiveInForce;      // 0.1.199: the curve in gFanRequest was put in force by a live change of this SMU lifetime (kernel_smu_tune_live.inc)
static uint32_t gTuneReason = uint32_t(n48tune::Reason::NoRequest);
static void smu_tune_hold(n48tune::Reason why) {
    gTuneStart = n48tune::Start::Hold; gTuneInForce = false; gTuneReason = uint32_t(why); gPowerBaseCut = 0;
    const bool ok = navi48_tune_mark('2');
    SMU_LOG("tune: %s: the card stays at stock from the next start on (navi48-tune-run=2 %s)", n48tune::reasonName(why), ok ? "written" : "NOT written");
}
// Called from the driver's probe, before the card is touched: the marker's NVRAM sync must not sit inside a timed table exchange.
void smu_tune_latch() {
    if (gTuneLatched) return;
    gTuneLatched = true;
    char run[8] = {};
    gPowerByMessage = !navi48_nvram_text("navi48-profiles-run", run, sizeof run - 1) || run[0] != '2';
    char t[24] = {}; const size_t tl = navi48_nvram_text("navi48-tune", t, sizeof t - 1);
    if (!tl) return;
    const auto why = n48tune::parse(t, tl, gTuneRequest);
    gTuneReason = uint32_t(why);
    if (why != n48tune::Reason::None) return;
    char m[8] = {}; const size_t ml = navi48_nvram_text("navi48-tune-run", m, sizeof m - 1);
    gTuneStart = n48tune::decide(true, m, ml);
    if (gTuneStart == n48tune::Start::Hold) { smu_tune_hold(n48tune::Reason::Held); return; }
    char words[96]; smu_tune_words(gTuneRequest, words, sizeof words);
    if (gPowerByMessage && gTuneRequest.pptCut) {
        gPowerBaseCut = gTuneRequest.pptCut; gTuneRequest.pptCut = 0;
        if (!gTuneRequest.any()) { gTuneStart = n48tune::Start::None; SMU_LOG("tune: asked for: %s; a power limit alone needs no run marker", words); return; }
    }
    if (navi48_tune_mark('1')) { SMU_LOG("tune: asked for: %s; navi48-tune-run=1 written", words); return; }
    gTuneStart = n48tune::Start::None; gTuneReason = uint32_t(n48tune::Reason::Marker);      // no marker, no tuning
    SMU_LOG("tune: not applied (%s)", n48tune::reasonName(n48tune::Reason::Marker));
}
const n48zero::Report *smu_fan_generic_record() {
    return __atomic_load_n(&gFanGenericPublished, __ATOMIC_ACQUIRE) ? &gFanGeneric : nullptr;
}
struct SmuFanGenericIO : SmuZeroRpmApplyIO {
    SmuFanGenericIO(DeviceContext &d, uint64_t e, uint64_t o, uint64_t end) : SmuZeroRpmApplyIO(d, e, o, end) {}
    bool same(const uint8_t *a) const { for (uint32_t i = 0; i < n48fan::OdBytes; ++i) if (a[i] != gFanPayload[i]) return false; return true; }
    bool stage(const uint8_t *src, uint32_t bytes) {
        if (staged || bytes != n48fan::OdBytes || !src || !same(src) || !available() ||
            n48fan::qualifyGeneric(gZeroRpmProbe) != n48zero::Reason::None || serial() != gZeroRpmProbe.serialEnd) return false;
        if (!prepare(0xa5, n48odprobe::RawBytes)) return false;
        for (uint32_t i = 0; i < bytes; ++i) pending[i] = src[i];
        bar0_memcpy_to_vram(dev, offset, pending, bytes);
        __asm__ __volatile__("mfence" ::: "memory");
        const volatile uint8_t *raw = dev.bar0 + offset;
        for (uint32_t i = 0; i < bytes; ++i) if (raw[i] != pending[i]) return false;
        if (!available()) return false;
        WREG32(dev, 0x7f000u / 4u, 0);          // the HDP flush, exactly as the exact-board path
        __asm__ __volatile__("mfence" ::: "memory");
        (void)RREG32(dev, 0x0de3u);
        if (!available()) return false;
        staged = true; return true;
    }
    bool upload(uint64_t end, n48board::Reply &out) {
        out = {}; const bool permitted = staged; staged = false;
        if (!permitted || !same(pending) || !available() || now() >= end || serial() != gZeroRpmProbe.serialEnd ||
            RREG32(dev, n48dal::kPpsmcResp) != 1 || RREG32(dev, n48dal::kRegResp) != 1) return false;
        const volatile uint8_t *raw = dev.bar0 + offset;
        for (uint32_t i = 0; i < n48fan::OdBytes; ++i) if (raw[i] != pending[i]) return false;
        for (uint32_t i = n48fan::OdBytes; i < n48odprobe::RawBytes; ++i) if (raw[i] != 0xa5) return false;
        uint32_t dal[3]{}; probe_mailbox_snapshot(dev, dal, n48dal::kRegMsg, n48dal::kRegArg, n48dal::kRegResp);
        if (!owns(epoch) || now() >= end || serial() == UINT64_MAX) return false;
        smu_boot_dpm_before_ppsmc(PPSMC::TransferTableDram2Smu, 8);
        smu_note_traffic(); out.sent = 1;
        WREG32(dev, n48dal::kPpsmcResp, 0); WREG32(dev, n48dal::kPpsmcArg, 8);
        WREG32(dev, n48dal::kPpsmcMsg, PPSMC::TransferTableDram2Smu);
        for (unsigned n = 0; n < 601; ++n) {      // `end` is the bound: 100 ms, 500 ms with a new memory clock
            if (!owns(epoch) || now() >= end) return false;
            out.response = RREG32(dev, n48dal::kPpsmcResp);
            if (out.response) break;
            IOSleep(1);
        }
        if (!owns(epoch) || now() >= end || (out.response != SMUResp::OK && out.response != SMUResp::UnknownCmd) ||
            RREG32(dev, n48dal::kPpsmcMsg) != PPSMC::TransferTableDram2Smu) return false;
        out.value = RREG32(dev, n48dal::kPpsmcArg);
        uint32_t after[3]{}; probe_mailbox_snapshot(dev, after, n48dal::kRegMsg, n48dal::kRegArg, n48dal::kRegResp);
        for (unsigned i = 0; i < 3; ++i) if (dal[i] != after[i]) return false;
        return owns(epoch);
    }
};
// The request of this boot, from NVRAM (read once, before the capture). Returns true when there is one.
static bool smu_fan_generic_request() {
    gFanRequest = n48fan::Request{}; gFanReason = 0;
    char z[8] = {}; const size_t zl = navi48_nvram_text("navi48-fan-zero", z, sizeof z - 1);
    if (zl) {
        if ((z[0] == '0' || z[0] == '1') && (zl == 1 || z[1] == '\0')) gFanRequest.zero = z[0] - '0';
        else gFanReason = uint32_t(n48fan::Reason::Format);
    }
    char c[64] = {}; const size_t cl = navi48_nvram_text("navi48-fan-curve", c, sizeof c - 1);
    if (cl) {
        n48fan::Request parsed = gFanRequest;
        const auto why = n48fan::parseCurve(c, cl, parsed);
        if (why == n48fan::Reason::None) gFanRequest = parsed; else gFanReason = uint32_t(why);
    }
    smu_tune_latch();
    return gFanRequest.any() || gTuneStart == n48tune::Start::Apply;
}
// After a qualified capture: validate against the board's own limits, build, upload, read back twice. false = a fault (quarantine).
static bool smu_fan_generic_apply(DeviceContext &dev, uint64_t epoch) {
    gFanLimits = n48fan::locateLimits(gZeroRpmProbe.samples[0].raw, gZeroRpmProbe.samples[0].changedEnd);
    const auto why = n48fan::validate(gFanRequest, gFanLimits, gZeroRpmProbe.samples[2].raw);
    const bool qualified = n48fan::qualifyGeneric(gZeroRpmProbe) == n48zero::Reason::None;
    smu_tune_read_limits(gFanLimits, gZeroRpmProbe);
    bool tune = gTuneStart == n48tune::Start::Apply && qualified;
    gTuneInForce = false;
    if (tune) {
        const auto tw = n48tune::validate(gTuneRequest, gTuneLimits, gZeroRpmProbe.samples[2].raw);
        gTuneReason = uint32_t(tw); tune = tw == n48tune::Reason::None;
        if (!tune) { gTuneStart = n48tune::Start::None; SMU_LOG("tune: not applied (%s)", n48tune::reasonName(tw)); }
    }
    if ((why != n48fan::Reason::None && !tune) || !qualified) {
        if (why != n48fan::Reason::None) gFanReason = uint32_t(why);
        gFanGeneric.state = n48zero::State::Skipped;
        __atomic_store_n(&gFanGenericPublished, 1u, __ATOMIC_RELEASE);
        SMU_LOG("fan generic: not applied (%s; limits %s at %u, %u candidate(s))", n48fan::reasonName(why),
                gFanLimits.valid ? "found" : "NOT found", gFanLimits.offset, gFanLimits.candidates);
        return true;   // nothing was sent: the firmware's own fan policy stays
    }
    if (why != n48fan::Reason::None && why != n48fan::Reason::NoRequest) gFanReason = uint32_t(why);      // the tuning alone goes on, the fan stays the firmware's
    (void)n48fan::build(why == n48fan::Reason::None ? gFanRequest : n48fan::Request{}, gZeroRpmProbe.samples[2].raw, gFanPayload);
    if (tune) n48tune::add(gTuneRequest, gFanPayload);
    if (tune && !n48tune::bounded(gFanPayload)) return false;      // cannot happen after validate(): nothing outside the bounds is ever sent
    const auto start = probe_now_us();
    if (start > UINT64_MAX - n48zero::BudgetUs || !smu_704_current(dev)) return false;
    SmuFanGenericIO io(dev, epoch, gDriverTableBootAddress.offset, start + n48zero::BudgetUs);
    const bool ok = n48fan::apply(io, gFanGeneric, gZeroRpmProbe, gFanPayload, tune && gTuneRequest.memUp ? uint64_t(500000) : n48zero::QueryUs,
                                  tune ? n48fan::SettingsBytes : n48fan::OdBytes);
    for (uint32_t i = 4, n = 0; gFanGeneric.count && i < n48fan::OdBytes && n < 12; ++i) {      // what the firmware shows differently, whether that is a fault or not
        const uint8_t shown = gFanGeneric.readbacks[gFanGeneric.count - 1].raw[i];
        if (!n48fan::dynamicField(i) && shown != gFanPayload[i]) { ++n; SMU_LOG("fan generic: byte %u: sent %#x, reads %#x", i, gFanPayload[i], shown); }
    }
    if (tune) {
        gTuneInForce = ok && n48fan::confirmed(gFanGeneric);
        if (gTuneInForce && gTuneRequest.memUp) n48thermalmodel::uclkRaise(n48fan::u16(gFanPayload + n48tune::OdMemMax));      // the level table and the floor come after this
        char words[96]; smu_tune_words(gTuneRequest, words, sizeof words);
        SMU_LOG("tune: %s: %s (board allows %d..%d mV, %d..%d %%, %d..%d MHz, memory up to %d MHz)", words, gTuneInForce ? "in force, read back twice" : "NOT in force",
                gTuneLimits.voltMin, gTuneLimits.voltMax, gTuneLimits.pptMin, gTuneLimits.pptMax, gTuneLimits.clkMin, gTuneLimits.clkMax, gTuneLimits.memMax);
        if (!gTuneInForce) smu_tune_hold(n48tune::Reason::Firmware);      // never the same upload again on the next start
    }
    SMU_LOG("fan generic: state=%u reason=%u upload=%u reads=%u zero=%d curve=%d limits@%u temp %u..%u pwm %u..%u",
            unsigned(gFanGeneric.state), unsigned(gFanGeneric.reason), gFanGeneric.uploadAttempted, gFanGeneric.count,
            gFanRequest.zero, int(gFanRequest.curve), gFanLimits.offset, gFanLimits.tempMin, gFanLimits.tempMax, gFanLimits.pwmMin, gFanLimits.pwmMax);
    __atomic_store_n(&gFanGenericPublished, 1u, __ATOMIC_RELEASE);
    return ok;
}
void smu_fan_generic_describe(char *out, size_t cap) {
    if (!out || !cap) return;
    const auto *r = smu_fan_generic_record();
    char req[96];
    if (!gFanRequest.any()) snprintf(req, sizeof req, gFanLiveInForce ? "automatic curve" : "no generic request");
    else if (gFanRequest.curve)
        snprintf(req, sizeof req, "zero %d, curve %u:%u %u:%u %u:%u %u:%u %u:%u", gFanRequest.zero, gFanRequest.temp[0], gFanRequest.pwm[0],
                 gFanRequest.temp[1], gFanRequest.pwm[1], gFanRequest.temp[2], gFanRequest.pwm[2], gFanRequest.temp[3], gFanRequest.pwm[3],
                 gFanRequest.temp[4], gFanRequest.pwm[4]);
    else snprintf(req, sizeof req, "zero %d, automatic curve", gFanRequest.zero);
    snprintf(out, cap, "%s; %s; board limits %s (temp %u..%u C, fan %u..%u %%)", req,
             gFanLiveInForce ? "IN FORCE" : !r ? "not attempted" : n48fan::confirmed(*r) ? "IN FORCE" : r->state == n48zero::State::Skipped ? "skipped" : "FAILED",
             gFanLimits.valid ? "found" : "not found",
             gFanLimits.tempMin, gFanLimits.tempMax, gFanLimits.pwmMin, gFanLimits.pwmMax);
    if (gFanReason) {
        const size_t used = strlen(out);
        if (used + 3 < cap) snprintf(out + used, cap - used, " (%s)", n48fan::reasonName(n48fan::Reason(gFanReason)));
    }
}
// 0.1.198: one line for the registry ("Navi48,Tune"), read by RDNA4 Control. The first word after the request is the state.
void smu_tune_describe(char *out, size_t cap) {
    if (!out || !cap) return;
    if (!gTuneLimitsRead && smu_zero_rpm_probe_record() && n48fan::qualifyGeneric(gZeroRpmProbe) == n48zero::Reason::None) {      // 0.1.200: read at this start by the Zero RPM switch alone
        smu_tune_read_limits(n48fan::locateLimits(gZeroRpmProbe.samples[0].raw, gZeroRpmProbe.samples[0].changedEnd), gZeroRpmProbe);
    }
    const auto why = n48tune::Reason(gTuneReason);
    char req[128];
    n48tune::Request shown = gTuneRequest;      // 0.1.203: with the power limit that went out as a message
    if (gPowerByMessage && gPowerBaseInForce) shown.pptCut = gPowerBaseCut;
    const bool inForce = gTuneInForce || (!gTuneRequest.any() && shown.any());
    if (!shown.any()) snprintf(req, sizeof req, "%s", why == n48tune::Reason::Format ? "setting malformed" : "stock");
    else {
        smu_tune_words(shown, req, sizeof req);
        if (gTuneMemoryMissed) { const size_t used = strlen(req); snprintf(req + used, sizeof req - used, " (memory clock not reached)"); }
    }
    snprintf(out, cap, "%s; %s; limits %s (voltage %d..0 mV, power %d..%d %%, clock %d..%d MHz, memory 0..%u MHz over %u MHz, board %u W)", req,
             !shown.any() ? "no tuning" : inForce ? "IN FORCE" : n48tune::reasonName(why),
             gTuneLimits.valid ? "found" : gTuneLimitsRead ? "not found" : "not read", -int(n48tune::maxUv(gTuneLimits)), -int(n48tune::maxCut(gTuneLimits)),
             int(n48tune::maxPptUp(gTuneLimits)), -int(n48tune::maxClk(gTuneLimits)), int(n48tune::maxClkUp(gTuneLimits)), gTuneMemRoom, gTuneMemStock, gTuneWatts);
}
bool smu_tune_in_force() { return gTuneInForce; }
