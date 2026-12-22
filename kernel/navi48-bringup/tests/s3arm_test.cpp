// s3arm_test.cpp - host test of amd/n48_s3_arm_pure.h (kernel 0.1.119: no S3 resume on a foreign main display; 0.1.152: opt-in foreign
// resume, only when the foreign path is ready).
// Build: clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Isrc/amd tests/s3arm_test.cpp -o /tmp/s3arm_test && /tmp/s3arm_test
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../src/dcn/navi48_s3_third_pure.h"
#include "n48_s3_arm_pure.h"
#include "smu_early_dal.h"
#include "source_text.h"
#include <string>
using namespace n48s3arm;
static int checks = 0, failed = 0;
static void expect(bool ok, const char *what) { checks++; if (!ok) { failed++; std::printf("FAIL: %s\n", what); } }
int main() {
    for(unsigned bits=0;bits<64;++bits){
        n48earlydal::DeferredDisplay ticket{};
        ticket.capture(bits&1,bits>>2,bits&2,48);
        expect(ticket.take()==(bits==3?48u:0u),"only dark readable S3 can defer DAL");
        expect(ticket.take()==0,"never replay a notification twice");
    }
    for (unsigned b=0;b<16;b++) {
        expect(wait_for_pair(b&1?20:0,b&2?19:20,b&4,b&8?160000:60000)==(b==15),"S3 must wait only for selected secondary DP 160");
        expect(pair_complete(b&1,b&2?0:3,b&4,b&8?160:60)==(b==15),"release on real live pair only");
        expect(retry_primary(b&1,b&2?2:4,!(b&4),b&8?19:20)==(b==15),"retry only bounded, unmodified busy requests");
    }
    unsigned attempts=0;
    for (unsigned tick=0;tick<32;tick++)
        if (!wait_for_pair(20000,tick*100,true,160000)) ++attempts;
    expect(attempts==0 && !wait_for_pair(0,3200,true,160000),"long 160 Hz round leaves all primary tries available");
    const auto dal=n48test::read_file("src/amd/smu_dal.cpp");
    const auto trial=n48test::read_file("src/dcn/navi48_dp160_trial.inc");
    const auto begin=dal.find("bool dal_dp_wake_thermal_copy(");
    const auto writer=dal.find("DpClockOperation operation(token)",begin);
    const auto seq=dal.find("SmuSeq sequence",writer);
    const auto read=dal.find("smu_dp_thermal_copy(dev,token,&snapshot)",seq);
    const auto end=dal.find("bool dal_dp_thermal_observe(",begin);
    expect(begin<writer && writer<seq && seq<read && read<end && end!=std::string::npos,
           "wake sample must be read inside DAL clock writer and SMU sequence");
    expect(trial.find("amdgpu::dal_dp_wake_thermal_copy(")!=std::string::npos &&
           trial.find("amdgpu::smu_dp_thermal_copy(")==std::string::npos &&
           trial.find("amdgpu::smu_dp_thermal_current(")==std::string::npos,
           "display code never reads the thermal owner outside DAL locks");
    expect(trial.find("if(!t.wakeThermal(issued,t.thermal))") <
           trial.find("__atomic_compare_exchange_n(&gWakeSampleUs"),
           "a busy wake check does not consume the timestamp");
    for(unsigned b=0;b<256;++b){
        const bool allow=wake_permit(b&1,(b&2)?160:144,(b&4)?100:99,100,
            (b&8)?101:90,(b&16)?2000101:2000100,b&32,(b&64)?2:1,b&128);
        expect(allow==(b==127),"S3 two fresh samples, second DP only, time left for clock transition");
    }
    expect(!wake_permit(true,160,0,0,1,5000000,true,2,false),"no wake token");
    expect(!wake_permit(true,160,10,10,5000011,5000010,true,2,false),"expired wake permit");
    for (unsigned a=0;a<5;++a) for(unsigned b=0;b<5;++b){
        for(unsigned flags=0;flags<32;flags++){
            const bool permit=a<3&&b<3&&a!=b&&flags==7;
            expect(second_layout(flags&1,flags&2,a,b,flags&4,flags&8,flags&16)==permit,
                   "distinct DP pair, valid card and live routes only");
            const auto route=mixed(a,b,flags&1,flags&2,flags&4,flags&8,flags&16);
            Mixed expected=Mixed::None;
            if(a<3&&a!=b){
                if(flags==25&&b==3)expected=Mixed::SlotD;
                if(flags==26&&b==1)expected=Mixed::AdoptedB;
                if(flags==26&&b==2)expected=Mixed::AdoptedC;
            }
            expect(route==expected,"HDMI must belong to a single distinct live route");
        }
    }
    for(unsigned i=0;i<4;++i){
        expect(template_id(Mixed::AdoptedB,i)==(i<3?16+2*i:0),"PHY B commands");
        expect(template_id(Mixed::AdoptedC,i)==(i<3?3+2*i:0),"PHY C commands");
        expect(template_id(Mixed::BootD,i)==(i<3?8+2*i:0),"boot PHY D commands");
        expect(!template_id(Mixed::SlotD,i)&&!template_id(Mixed::None,i),"no template on slot or inactive route");
    }
    for (unsigned bits = 0; bits < 16; ++bits)
        expect(second_replay(bits & 1, bits & 2, bits & 4, bits & 8) == (bits == 15), "no replay on partial resume");
    for (int ready = 0; ready < 2; ready++) {
        expect(decide(false, 0u, ready) == Arm::Yes, "the reference monitor arms the resume");
        expect(decide(false, 1u, ready) == Arm::Yes, "the trial switch changes nothing for the reference monitor");
        expect(decide(true, 0u, ready) == Arm::ForeignMain, "a foreign main display does not arm the resume by default");
        expect(decide(true, 2u, ready) == Arm::ForeignMain, "only the value 1 is the trial switch");
        expect(decide(true, 0xffffffffu, ready) == Arm::ForeignMain, "an unreadable switch is not the trial switch");
    }
    expect(decide(true, 1u, true) == Arm::Yes, "navi48-s3foreign=1 arms it on a foreign main display whose path is ready");
    expect(decide(true, 1u, false) == Arm::ForeignNotReady, "navi48-s3foreign=1 does not arm a foreign main display without boot timing (HDMI, no rate engine)");
    // Generic 4K DP DSC (navi48-dp4k) S3 opt-in gate
    expect(decide_dp4k(false, false, 0u, false) == Arm::Yes, "dp4k inactive: gate passes");
    expect(decide_dp4k(true, false, 0u, true) == Arm::Dp4kOptIn, "dp4k active without navi48-s3dp4k=1 is vetoed");
    expect(decide_dp4k(true, true, 2u, true) == Arm::Dp4kOptIn, "dp4k requires exact value 1");
    expect(decide_dp4k(false, true, 0u, false) == Arm::Dp4kOptIn, "promoted without active dp4k is vetoed without opt-in");
    expect(decide_dp4k(false, true, 1u, true) == Arm::Dp4kNotReady, "promoted without active dp4k is not ready even with opt-in");
    expect(decide_dp4k(true, false, 1u, false) == Arm::Dp4kNotReady, "dp4k with opt-in but not ready is vetoed");
    expect(decide_dp4k(true, false, 1u, true) == Arm::Yes, "dp4k active + opt-in + ready arms S3");
    expect(decide_dp4k(true, true, 1u, true) == Arm::Yes, "dp4k promoted + active + opt-in + ready arms S3");
    for (Arm a : { Arm::ForeignMain, Arm::ForeignNotReady, Arm::Dp4kOptIn, Arm::Dp4kNotReady }) {
        expect(std::strstr(why(a), "NOT armed") != nullptr, "the refusal names itself");
        expect(std::strlen(why(a)) < 240u, "the note fits a registry property line");
    }
    expect(std::strcmp(why(Arm::Yes), "armed") == 0, "the yes is plain");
    // DarkWake deferral gate (CPU=1, GFX=2, 0x9=DarkWake, 0xf=FullWake, 0x0=Sleep)
    constexpr uint32_t CPU = 1u, GFX = 2u;
    expect(should_schedule_on_power_on(false, 0u, CPU, GFX), "no cap notice seen: fail-safe schedules on power on");
    expect(should_schedule_on_power_on(true, 0xfu, CPU, GFX), "full wake (0xf): schedules on power on");
    expect(should_schedule_on_power_on(true, 0x0u, CPU, GFX), "zero caps before wake cap notice: fail-safe schedules");
    expect(!should_schedule_on_power_on(true, 0x9u, CPU, GFX), "dark wake (0x9: CPU+NET, no GFX): defers GPU resume");
    expect(!should_schedule_on_power_on(true, 0x1u, CPU, GFX), "dark wake (0x1: CPU only, no GFX): defers GPU resume");
    expect(should_schedule_on_cap_change(true, false, 0xfu, GFX), "dark wake -> full wake (0xf): schedules GPU resume");
    expect(!should_schedule_on_cap_change(true, true, 0xfu, GFX), "already queued: does not double-schedule");
    expect(!should_schedule_on_cap_change(false, false, 0xfu, GFX), "not yet powered on: waits for HasPoweredOn");
    expect(!should_schedule_on_cap_change(true, false, 0x9u, GFX), "stays dark wake (0x9): does not schedule");
    expect(!should_schedule_on_cap_change(true, false, 0x0u, GFX), "dark wake -> sleep (0x0): does not schedule");
    // Maintainer fix to #11 (12 Dec 2026): the deferral is the dp4k path's only; every other armed boot schedules on power on as before
    expect(schedule_on_power_on(false, true, 0x9u, CPU, GFX), "not dp4k-armed: a dark wake still schedules the resume on power on (as before)");
    expect(schedule_on_power_on(false, false, 0u, CPU, GFX) && schedule_on_power_on(false, true, 0xfu, CPU, GFX), "not dp4k-armed: always schedules");
    expect(!schedule_on_power_on(true, true, 0x9u, CPU, GFX) && schedule_on_power_on(true, true, 0xfu, CPU, GFX), "dp4k-armed: the deferral as #11 wrote it");
    // WillNotSleep: before the wake a called-off sleep reopens the fence; after it the card is resumed, never reopened
    expect(will_not_sleep(1u, false) == NotSleep::Reopen, "phase 1, no wake yet: the sleep was called off after the save: reopen");
    expect(will_not_sleep(1u, true) == NotSleep::Resume, "phase 1 after HasPoweredOn (dark wake, re-sleep vetoed): resume, do not reopen");
    for (uint32_t ph : { 0u, 2u, 3u, 9u }) for (int on = 0; on < 2; on++) expect(will_not_sleep(ph, on != 0) == NotSleep::Nothing, "other phases: nothing");
    for (unsigned i = 0; i < 4; ++i) {
        expect(third_template(false, i) == (i < 3 ? 8 + 2 * i : 0), "third display on PHY D: pclk-otg2-on, phyd-enable, digd-setup");
        expect(third_template(true, i) == (i < 3 ? 21 + i : 0), "third display on PHY C: pclk-otg2c-on, phyc2-enable, digc2-setup");
    }
    {
        n48s3third::Word w[n48s3third::kMax]; const uint32_t n = n48s3third::words(w);
        auto has = [&](uint32_t a, uint32_t v) { for (uint32_t i = 0; i < n; ++i) if (w[i].abs == a) return w[i].val == v; return false; };
        expect(n > 10u && n < n48s3third::kMax, "pipe 2's idle words fit");
        for (const auto &r : { n48s3third::Word { 0x3c74u, ~0u, 0x100u }, { 0x3cbau, ~0u, 0x1a4u }, { 0x3cbcu, ~0u, 0x1a4u }, { 0x3cc1u, ~0u, 0x200u }, { 0x3cc2u, ~0u, 0xd249u }, { 0x3cc5u, ~0u, 0x20u }, { 0x3cc6u, ~0u, 0xd24u } })
            expect(has(r.abs, r.val), "a word the wake of 22 Dec 2026 lost");
        expect(has(n48s3third::kCmControl, 1u), "the colour bypass bit, as on pipe 1");
        for (uint32_t i = 0; i < n; ++i) expect(n48s3third::own_block(w[i].abs) && w[i].abs != 0x3c6cu && w[i].abs != 0x3c6du && w[i].abs != 0x3c82u && w[i].abs != 0x3c83u && !n48s3third::vm(w[i].abs), "pipe 2's private blocks only, never its clock, blank, address or translation");
    }
    expect(third_sink(true, true, true, 0, 3000) == ThirdSink::Go && third_sink(true, true, true, 3000, 3000) == ThirdSink::Go, "the boot's monitor answers: lit");
    expect(third_sink(true, true, false, 0, 3000) == ThirdSink::GiveUp, "another monitor: not lit");
    expect(third_sink(false, false, false, 0, 3000) == ThirdSink::Wait && third_sink(true, false, false, 2900, 3000) == ThirdSink::Wait, "still waking: asked again");
    expect(third_sink(false, false, false, 3000, 3000) == ThirdSink::GiveUp && third_sink(true, false, false, 3000, 3000) == ThirdSink::GiveUp, "bounded");
    {
        const std::string r = n48test::read_file("src/s3_resume.inc");
        const size_t two = r.find("n48dcn::s3SecondRelight("), three = r.find("n48dcn::s3ThirdRelight("), open = r.find("n48dcn::scanS3Hold(false);", two);
        expect(two != std::string::npos && two < three && three < open, "the third display after the second, before the scan watchdogs run");
    }
    {   // wiring
        const std::string s = n48test::read_file("src/s3_resume.inc");
        expect(!s.empty(), "s3_resume.inc is readable (run from kernel/navi48-bringup)");
        const size_t wns = s.find("case kIOMessageSystemWillNotSleep: {"), ns = s.find("n48s3arm::will_not_sleep(self->s3Phase, __atomic_load_n(&self->s3PoweredOn, __ATOMIC_ACQUIRE) != 0u)", wns),
                     res = s.find("if (ns == n48s3arm::NotSleep::Resume) {", wns), clr = s.find("__atomic_store_n(&self->s3PoweredOn, 0u, __ATOMIC_RELEASE);", wns),
                     reo = s.find("if (ns == n48s3arm::NotSleep::Reopen) {", wns), hpo = s.find("case kIOMessageSystemHasPoweredOn:", wns);
        expect(wns != std::string::npos && ns < res && res < clr && clr < reo && reo < hpo, "WillNotSleep reads the wake flag before clearing it, resumes before it may reopen");
        expect(s.find("n48s3arm::schedule_on_power_on(gS3DarkDefer, capsSeen, capsNow,") != std::string::npos, "HasPoweredOn defers only when dp4k-armed");
        const size_t stageVCN=s.find("n48vcn::preloadS3(");
        expect(stageVCN!=std::string::npos && s.find("n48dcn::s3SecondRelight(")<stageVCN &&
               stageVCN<s.find("n48dcn::dpWantS3Hold(false)",stageVCN) &&
               s.find("n48dcn::dpWantS3Hold(false)",stageVCN)<s.find("n48dcn::vcnDisplayYield(false)",stageVCN),
               "S3 VCN image precedes rate ticks and video release");
        const size_t arm = s.find("void Navi48Bringup::s3ResumeArm() {"), dk = s.find("gS3DarkDefer = true;", arm), rsv = s.find("if (!s3_save_reserve(used))", arm),
                     dfr = s.find("if (gS3DarkDefer) amdgpu::smu_boot_dpm_set_s3_defer(true);", arm);
        expect(arm != std::string::npos && dk != std::string::npos && rsv < dfr && dfr != std::string::npos, "the boot-DPM deferral is set only when dp4k-armed, after the last veto");
        size_t n = 0; for (size_t at = s.find("smu_boot_dpm_set_s3_defer(true)"); at != std::string::npos; at = s.find("smu_boot_dpm_set_s3_defer(true)", at + 1)) n++;
        expect(n == 1u, "one place sets the boot-DPM deferral");
    }
    std::printf("s3arm: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
