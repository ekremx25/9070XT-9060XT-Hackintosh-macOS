// n48_s3_arm_pure.h - may this boot arm the S3 resume? Pure, host-tested (tests/s3arm_test.cpp).
//
// Kernel 0.1.119 (4 Dec 2026, a user's XFX RX 9070 XT with a 2560x1440 144 Hz monitor): black screen after the wake, forced power-off.
// The resume re-creates ONE display layout: the reference monitor's firmware mode. `coldLightRun` lights pipe 0 with the typed plan
// 3840x2160 at 533.25 MHz (dcn/navi48_coldlight.inc), the return to 60 Hz before the sleep and the rate reconciler after it know only
// that monitor's rate pair, and the foreign display's own rate engine (dcn/navi48_main_rate.inc) has no sleep code. NVRAM navi48-s3=2
// (the installer's default on the RX 9070 / 9070 XT) armed the resume on every main display all the same.
// Rule: with a foreign main display (any other monitor, an HDMI main display, every RX 9060 XT) the resume is NOT armed and this
// driver vetoes the system sleep itself: Apple menu > Sleep turns the displays off, the machine stays awake, the picture comes back.
// NVRAM navi48-s3foreign=1 armed it all the same (0.1.119..0.1.151: expect a black screen).
// Kernel 0.1.152 (8 Dec 2026, the RX 9060 XT sleep work): the cold light can now light a foreign DisplayPort main display in its OWN
// firmware mode (the boot capture's words for every mode register, the monitor's boot timing for the stream; dcn/navi48_coldlight.inc),
// and the foreign rate engine brings macOS's rate back after the wake. Still OPT-IN until it is verified on real cards: NVRAM
// navi48-s3foreign=1. It arms only when that path is READY (mainS3Ready + the kept VBIOS window): a DisplayPort main display on
// HBR2 x 4 lanes whose boot timing the boot capture holds completely. An HDMI main display, another link, a table with mixed depths
// or an incomplete capture stays vetoed, with the reason in Navi48,S3Foreign.
#pragma once
#include <stdint.h>
namespace n48s3arm {
// Waiting for the DSC link isn't an attempted primary rate change.
constexpr bool wait_for_pair(uint64_t deadline, uint64_t now, bool target, uint32_t wanted) {
    return deadline && now < deadline && target && wanted == 160000u;
}
constexpr bool pair_complete(bool forward, unsigned rc, bool live, unsigned hz) {
    return forward && rc == 0 && live && hz == 160;
}
constexpr bool retry_primary(bool busy, unsigned reason, bool mutated, unsigned waits) {
    return busy && (reason == 1 || reason == 2) && !mutated && waits < 20;
}
// Only the first resumed secondary DP transition may use the still-current two
// samples taken in this SMU lifetime. Reserve time for the forward path.
constexpr bool wake_permit(bool dual, unsigned hz, uint64_t issued, uint64_t sample,
                           uint64_t now, uint64_t until, bool current, unsigned samples, bool seeded) {
    return dual && hz == 160 && issued && issued == sample && current && samples == 2 &&
           !seeded && now >= sample && until > now && until - now >= 2000000ull;
}
// Physical DP links, independent of the translated engine view.
constexpr bool dp_pair(unsigned primary,unsigned second) {
    return primary<3 && second<3 && primary!=second;
}
enum class Mixed { None, SlotD, AdoptedB, AdoptedC, BootD };
constexpr Mixed mixed(unsigned primary,unsigned phy,bool slot,bool adopted,bool dpLive,bool hdmiLive,bool allowed) {
    if(primary>=3 || primary==phy || dpLive || !hdmiLive || !allowed || slot==adopted) return Mixed::None;
    if(slot) return phy==3 ? Mixed::SlotD : Mixed::None;
    return phy==1 ? Mixed::AdoptedB : phy==2 ? Mixed::AdoptedC : Mixed::None;
}
constexpr unsigned template_id(Mixed m,unsigned i){
    return i>=3 ? 0 : m==Mixed::AdoptedB ? 16+2*i : m==Mixed::AdoptedC ? 3+2*i : m==Mixed::BootD ? 8+2*i : 0;
}
// Three displays (two DisplayPort links and the HDMI monitor on pipe 2): the boot's three firmware commands, in the boot's order.
constexpr unsigned third_template(bool onC,unsigned i){ return i>=3 ? 0 : onC ? 21+i : 8+2*i; }
enum class ThirdSink { Wait, GiveUp, Go };
// The monitor may still be waking: its hot-plug pin and its EDID are only read, until both are there or the time is over. Another monitor is not lit.
constexpr ThirdSink third_sink(bool plugged,bool edidRead,bool sameEdid,unsigned waitedMs,unsigned limitMs){
    return plugged && edidRead ? (sameEdid ? ThirdSink::Go : ThirdSink::GiveUp) : waitedMs>=limitMs ? ThirdSink::GiveUp : ThirdSink::Wait;
}
constexpr bool second_layout(bool supported, bool foreign, unsigned primary, unsigned second,
                             bool live, bool generic4k, bool disabled) {
    return supported && foreign && dp_pair(primary,second) && live && !generic4k && !disabled;
}
constexpr bool second_replay(bool captured, bool validView, bool atRest, bool relit) {
    return captured && validView && atRest && relit;
}
enum class Arm : uint32_t { Yes = 0u, ForeignMain = 1u, ForeignNotReady = 2u, Dp4kOptIn = 3u, Dp4kNotReady = 4u };
constexpr Arm decide(bool mainForeign, uint32_t nvForeign, bool foreignReady) {
    return !mainForeign ? Arm::Yes : nvForeign != 1u ? Arm::ForeignMain : foreignReady ? Arm::Yes : Arm::ForeignNotReady;
}
constexpr Arm decide_dp4k(bool dp4kActive, bool dp4kPromoted, uint32_t nvDp4k, bool dp4kReady) {
    if (!dp4kActive && !dp4kPromoted) return Arm::Yes;
    if (nvDp4k != 1u) return Arm::Dp4kOptIn;
    return (dp4kActive && dp4kReady) ? Arm::Yes : Arm::Dp4kNotReady;
}
constexpr const char *why(Arm a) {
    return a == Arm::ForeignMain
        ? "NOT armed: the main display is not the reference monitor; the resume of a foreign monitor's own mode is still opt-in (NVRAM navi48-s3foreign=1); Sleep turns the displays off, the system stays awake"
        : a == Arm::ForeignNotReady
        ? "NOT armed: navi48-s3foreign=1, but this foreign main display cannot be lit again after a sleep (the reason is in Navi48,S3Foreign and the log); Sleep turns the displays off, the system stays awake"
        : a == Arm::Dp4kOptIn
        ? "NOT armed: generic 4K DP DSC mode (navi48-dp4k); sleep/wake is opt-in (NVRAM navi48-s3dp4k=1); Sleep turns the displays off, the system stays awake"
        : a == Arm::Dp4kNotReady
        ? "NOT armed: navi48-s3dp4k=1, but this 4K DP DSC layout is not ready to relight after sleep (see Navi48,Dp4k and the log); Sleep turns the displays off, the system stays awake"
        : "armed";
}
// DarkWake deferral gate for IOPMrootDomain notifications (kIOMessageSystemCapabilityChange / kIOMessageSystemHasPoweredOn).
// True only when capability notices were observed with CPU active and Graphics absent (e.g. 0x9 DarkWake).
// If no capability notice was seen yet, returns false so a real full wake is never stranded.
constexpr bool is_dark_wake(bool capsSeen, uint32_t capsNow, uint32_t cpuBit, uint32_t gfxBit) {
    return capsSeen && (capsNow & cpuBit) != 0u && (capsNow & gfxBit) == 0u;
}
constexpr bool should_schedule_on_power_on(bool capsSeen, uint32_t capsNow, uint32_t cpuBit, uint32_t gfxBit) {
    return !is_dark_wake(capsSeen, capsNow, cpuBit, gfxBit);
}
constexpr bool should_schedule_on_cap_change(bool poweredOn, bool alreadyQueued, uint32_t toCaps, uint32_t gfxBit) {
    return poweredOn && !alreadyQueued && (toCaps & gfxBit) != 0u;
}
// The dark-wake deferral (and the deferred boot-DPM invalidation that goes with it) belongs to the 4K DP DSC path armed via NVRAM
// navi48-s3dp4k=1. Every other armed boot (navi48-s3=1/2 on the reference monitor, navi48-s3foreign=1) resumes as it did before:
// 1 s after HasPoweredOn, dark wake or not. darkDefer = this boot was armed through the dp4k branch.
constexpr bool schedule_on_power_on(bool darkDefer, bool capsSeen, uint32_t capsNow, uint32_t cpuBit, uint32_t gfxBit) {
    return !darkDefer || should_schedule_on_power_on(capsSeen, capsNow, cpuBit, gfxBit);
}
// kIOMessageSystemWillNotSleep in phase 1 (saved, registers fenced). Before HasPoweredOn it is a sleep called off after the save: the
// card never slept, open the fence again. AFTER HasPoweredOn the card went through S3 and nobody brought it back yet (the resume is
// deferred through a dark wake, or its 1 s timer has not fired): a re-sleep that was called off must not open the fence on that
// card. The resume is scheduled instead (what a wake without the deferral does).
enum class NotSleep : uint32_t { Nothing = 0u, Reopen = 1u, Resume = 2u };
constexpr NotSleep will_not_sleep(uint32_t phase, bool poweredOn) {
    return phase != 1u ? NotSleep::Nothing : poweredOn ? NotSleep::Resume : NotSleep::Reopen;
}
}   // namespace n48s3arm
