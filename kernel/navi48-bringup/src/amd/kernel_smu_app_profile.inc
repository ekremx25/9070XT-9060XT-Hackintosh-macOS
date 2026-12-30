// 0.1.203: one switch to a profile's slot (n48_app_profile_pure.h). The messages go out exactly where a live reading or a live change goes: under the
// kept DisplayPort owner or without one, at most a few 1 ms messages, each sent once (kernel_smu_tune_live.inc: SmuTuneLiveIO::message).
static struct { uint64_t generation; n48prof::Clocks clocks; uint32_t watts, base; bool power, any, boosted; } gAppProfile;      // what this life of the power firmware was sent
static bool gAppProfileRefused;      // the firmware did not take a power limit in this session: it is not asked again
static void smu_app_profile_life(const DeviceContext &dev) {
    const uint64_t g = __atomic_load_n(&dev.smuMetrics.generation, __ATOMIC_ACQUIRE);
    if (g != gAppProfile.generation) { gAppProfile = {}; gAppProfile.generation = g; gAppProfile.clocks.floor = gAppProfile.base = g704GfxMinAcked; gPowerBaseInForce = false; }      // started again: only the start's own floor is in it
}
bool smu_app_profile_current(const DeviceContext &dev) { return gAppProfile.any && gAppProfile.generation == __atomic_load_n(&dev.smuMetrics.generation, __ATOMIC_ACQUIRE); }
bool smu_app_profile_needed(const n48prof::Table &t, uint32_t slot) {
    return slot ? slot <= t.count : gAppProfile.any || (gPowerByMessage && gPowerBaseCut);
}
static n48prof::Goal smu_app_profile_goal(const n48prof::Slot &s) {
    n48prof::Goal g;
    const uint32_t pct = s.pct ? s.pct : uint32_t(100 - gPowerBaseCut);
    if (pct != 100 || gAppProfile.power) g.watts = n48prof::watts(gTuneWatts, gTuneMsgWatts, pct);      // stock and never changed: no message
    g.floor = s.floor >= 0 ? uint32_t(s.floor) : g704GfxMinAcked;
    g.mhz = n48prof::cap(s.mhz, g.floor);
    return g;      // without the busy boost's floor
}
// 0.1.207: more or less than what is in the card now (nothing is sent)
n48prof::Change smu_app_profile_change(const DeviceContext &dev, const n48prof::Table &t, uint32_t slot) {
    if (slot > t.count || !gPowerByMessage || gAppProfileRefused || __atomic_load_n(&gLiveMetricsFault, __ATOMIC_ACQUIRE)) return n48prof::Change::None;
    smu_app_profile_life(dev);
    n48prof::Clocks now = gAppProfile.clocks; now.floor = gAppProfile.base;      // the settings against each other: the boost's floor never pauses a video
    return n48prof::change(smu_app_profile_goal(t.slot[slot]), gAppProfile.watts, gTuneWatts, now);
}
bool smu_app_profile_attempt(DeviceContext &dev, const n48captureboot::ReadTicket &ticket, const n48prof::Table &t, uint32_t slot, bool *done, char *text, size_t cap) {
    using namespace n48prof;
    *done = false;
    if (slot > t.count) { snprintf(text, cap, "refused: this profile is not saved"); return false; }
    if (!gPowerByMessage) { snprintf(text, cap, "refused: the power firmware did not take a power limit in an earlier session; save the profiles again and restart"); return false; }
    if (gAppProfileRefused) { snprintf(text, cap, "refused: the power firmware did not take a power limit in this session"); return false; }
    if (__atomic_load_n(&gLiveMetricsFault, __ATOMIC_ACQUIRE)) { snprintf(text, cap, "refused: the power firmware did not answer earlier in this session"); return false; }
    if (!gTuneLimitsRead && smu_zero_rpm_probe_record() && n48fan::qualifyGeneric(gZeroRpmProbe) == n48zero::Reason::None)
        smu_tune_read_limits(n48fan::locateLimits(gZeroRpmProbe.samples[0].raw, gZeroRpmProbe.samples[0].changedEnd), gZeroRpmProbe);
    smu_app_profile_life(dev);
    const Slot &s = t.slot[slot];
    const uint32_t pct = s.pct ? s.pct : uint32_t(100 - gPowerBaseCut);
    Goal g = smu_app_profile_goal(s);
    const uint32_t base = g.floor;
    if (gAppProfile.boosted) g.floor = n48boost::floor_mhz(base, g.mhz);      // 0.1.225: the boost's floor stays through a change of the profile
    auto say = [&](bool ok, const char *why) {
        char power[48], clock[32], low[32] = "";
        if (g.watts) snprintf(power, sizeof power, "power limit %u W (%u %%)", g.watts, pct);
        else snprintf(power, sizeof power, pct == 100 ? "power limit stock" : "power limit not known for this card");
        if (g.mhz) snprintf(clock, sizeof clock, "highest clock %u MHz", g.mhz); else snprintf(clock, sizeof clock, "no highest clock");
        if (s.floor > 0) snprintf(low, sizeof low, ", lowest clock %u MHz", base); else if (!s.floor) snprintf(low, sizeof low, ", no lowest clock");
        snprintf(text, cap, "%s: %s, %s%s%s%s", ok ? "in force" : "failed", power, clock, low, ok ? "" : ": ", ok ? "" : why);
    };
    const bool beside = smu_dp_policy_owned() && n48vcnrt::besideVideo() && !vcnrtOtherSmuOwner();      // 0.1.208: a video plays on while the messages go out
    if (!beside && (smu_dp_policy_owned() ? smu_query_probe_owned() : vcnrtOtherSmuOwner())) {
        if (gAppProfile.any && change(g, gAppProfile.watts, gTuneWatts, gAppProfile.clocks) == Change::None) {      // 0.1.207: the same limits as now (another busy boost): nothing to send
            if (!slot) gPowerBaseInForce = gPowerBaseCut && g.watts;
            gAppProfile.base = base;
            say(true, ""); *done = true; return false;
        }
        snprintf(text, cap, "waiting: the video engine is in use"); return true;
    }
    Report rep; n48tunelive::Report r; n48tunelive::Want w;
    w.limits = &g; w.clocksNow = gAppProfile.clocks; w.limitsReport = &rep;
    if (beside) n48vcnrt::tuneBeside(dev, ticket, w, r);
    else if (smu_dp_policy_owned()) n48dcn::tuneLive(ticket, w, r); else n48vcnrt::tuneLive(dev, ticket, w, r);
    if (rep.outcome == Outcome::None || rep.outcome == Outcome::Busy) { snprintf(text, cap, "waiting: %s", name(Outcome::Busy)); return true; }
    const bool ok = rep.outcome == Outcome::Applied || rep.outcome == Outcome::Same;
    gAppProfile.clocks = rep.clocks; gAppProfile.any = true;
    if (ok) gAppProfile.base = base;
    if (rep.messages && g.watts) { gAppProfile.power = true; if (rep.after) gAppProfile.watts = rep.after; }
    const bool powerOk = !g.watts || rep.after == g.watts;
    if (!slot) gPowerBaseInForce = gPowerBaseCut && g.watts && powerOk;
    if (!powerOk) {      // the next start sends the OC page's power limit in the OverDrive table again, as until 0.1.202
        gAppProfileRefused = true;
        SMU_LOG("app profile: navi48-profiles-run=2 %s", navi48_nvram_mark("navi48-profiles-run", '2') ? "written" : "NOT written");
    }
    say(ok, name(rep.outcome));
    SMU_LOG("app profile: slot %u: %s; %u message(s), last answer %#x, power limit read %u W before, %u W after%s%s", slot, text, rep.messages, rep.response, rep.before, rep.after,
            rep.restored ? " (put back)" : "", beside ? "; beside a running video" : "");
    *done = ok;
    return false;
}

// 0.1.225: the lowest clock of the busy boost (n48_boost_pure.h, floor_wanted). One message, sent once, on the way of a profile's messages: under the same
// owners, never while the video engine has the mailbox (it is asked again), and never again in this session after a "no".
static bool gBoostFloorRefused;
static uint64_t gBoostFloorUps;
static uint32_t smu_boost_floor_goal(bool wanted) { return wanted ? n48boost::floor_mhz(gAppProfile.base, gAppProfile.clocks.mhz) : gAppProfile.base; }
bool smu_boost_floor_due(const DeviceContext &dev, bool wanted) {
    if (gBoostFloorRefused || __atomic_load_n(&gLiveMetricsFault, __ATOMIC_ACQUIRE)) return false;
    smu_app_profile_life(dev);
    return (wanted || gAppProfile.boosted) && smu_boost_floor_goal(wanted) != gAppProfile.clocks.floor;
}
bool smu_boost_floor_attempt(DeviceContext &dev, const n48captureboot::ReadTicket &ticket, bool wanted) {
    using namespace n48prof;
    if (!smu_boost_floor_due(dev, wanted)) return false;
    const bool beside = smu_dp_policy_owned() && n48vcnrt::besideVideo() && !vcnrtOtherSmuOwner();
    if (!beside && (smu_dp_policy_owned() ? smu_query_probe_owned() : vcnrtOtherSmuOwner())) return true;
    Goal g; g.mhz = gAppProfile.clocks.mhz; g.floor = smu_boost_floor_goal(wanted);      // no watts and the cap in force: only the floor is sent
    Report rep; n48tunelive::Report r; n48tunelive::Want w;
    w.limits = &g; w.clocksNow = gAppProfile.clocks; w.limitsReport = &rep;
    if (beside) n48vcnrt::tuneBeside(dev, ticket, w, r);
    else if (smu_dp_policy_owned()) n48dcn::tuneLive(ticket, w, r); else n48vcnrt::tuneLive(dev, ticket, w, r);
    if (rep.outcome == Outcome::None || rep.outcome == Outcome::Busy) return true;
    gAppProfile.clocks = rep.clocks;
    const bool ok = rep.outcome == Outcome::Applied || rep.outcome == Outcome::Same;
    if (ok) { gAppProfile.boosted = wanted; if (wanted) gBoostFloorUps++; } else gBoostFloorRefused = true;
    if (!ok || gBoostFloorUps <= 16ull) SMU_LOG("busy boost: lowest GFX clock %u MHz (%s): %s; %llu time(s) up", g.floor, wanted ? "heavy work" : "the work is over", name(rep.outcome), (unsigned long long)gBoostFloorUps);
    return false;
}
