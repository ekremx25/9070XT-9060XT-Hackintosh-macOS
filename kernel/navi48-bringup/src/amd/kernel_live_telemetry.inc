// Included within amdgpu after private704 setup and all SMU definitions.
// The diagnostic selector and the Navi 44 sensor publisher share the bounded TABLE5 transport.
#include "smu_board_reference.h"
// kernel_smu_table_hdp.inc is included earlier in smu_v14_0.cpp (E7c).
static n48live::State gLiveMetricsState;
struct LiveMetricsIO;
static LiveMetricsIO *gLiveMetricsActive;
static const char *smu_other_owner_why() {
    if(__atomic_load_n(&gQueryProbeOwned,__ATOMIC_ACQUIRE))return "query-probe-owned";
    if(__atomic_load_n(&gLiveMetricsFault,__ATOMIC_ACQUIRE))return "live-metrics-fault";
    if(__atomic_load_n(&gEarlyUclkBlocked,__ATOMIC_ACQUIRE))return "early-uclk-blocked";
    if(__atomic_load_n(&gClockCaptureBlocked,__ATOMIC_ACQUIRE))return "clock-capture-blocked";
    if(__atomic_load_n(&g704Blocked,__ATOMIC_ACQUIRE))return "704-blocked";
    if(__atomic_load_n(&gPpsmcEarlyPending,__ATOMIC_ACQUIRE))return "ppsmc-early-pending";
    if(smu_early_dal_blocked())return "early-dal-blocked";
    return nullptr;
}
void n44_sensor_log(const char *tag,uint32_t status,uint32_t reason) {
    static const char *lastTag;
    static uint32_t lastStatus,lastReason,seen;
    static uint64_t lastUs;
    const uint64_t now=probe_now_us();
    const char *wasTag=__atomic_load_n(&lastTag,__ATOMIC_ACQUIRE);
    const uint32_t wasStatus=__atomic_load_n(&lastStatus,__ATOMIC_ACQUIRE);
    const uint32_t wasReason=__atomic_load_n(&lastReason,__ATOMIC_ACQUIRE);
    const uint64_t wasUs=__atomic_load_n(&lastUs,__ATOMIC_ACQUIRE);
    const bool changed=!__atomic_load_n(&seen,__ATOMIC_ACQUIRE)||wasTag!=tag||wasStatus!=status||wasReason!=reason;
    if(!changed&&now>=wasUs&&now-wasUs<1500000ull)return;
    __atomic_store_n(&lastTag,tag,__ATOMIC_RELEASE);
    __atomic_store_n(&lastStatus,status,__ATOMIC_RELEASE);
    __atomic_store_n(&lastReason,reason,__ATOMIC_RELEASE);
    __atomic_store_n(&lastUs,now,__ATOMIC_RELEASE);
    __atomic_store_n(&seen,1u,__ATOMIC_RELEASE);
    SMU_LOG("N44 sensors: %s status=%u(%s) reason=%u(%s)",tag?tag:"?",status,
            n48live::statusName(status),reason,n48live::reasonName(reason));
}
struct LiveMetricsPstateGuard {
    uint32_t token;
    explicit LiveMetricsPstateGuard(bool enabled)
        : token(enabled?n48dcn::vcnrtPstateBegin():0u) {}
    ~LiveMetricsPstateGuard() { n48dcn::vcnrtPstateEnd(token); }
};
struct LiveMetricsIO {
    const DeviceContext &dev;
    const n48captureboot::ReadTicket &ticket;
    n48live::Binding binding;
    uint64_t offset{},deadline{};
    const volatile uint32_t *pinnedMmio=dev.rmmio;
    const uint64_t pinnedMmioBytes=dev.rmmioSize;
    uint32_t completedPpsmc[3]{},completedDal[3]{};
    const char *lastWhy{};
    // A deadline ends the request, not the lifetime-pinned mapping. This is
    // only for six final read-only mailbox dwords after polling has stopped.
    // Cancellation, a changed mapping or a foreign owner still permits no IO.
    bool retained_mailboxes() const {
        return ticket.current(&dev,reinterpret_cast<uintptr_t>(current_thread())) &&
            __atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)==current_thread() && gSmuDepth &&
            __atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)==binding.generation &&
            dev.smuMetrics.activeGeneration==binding.generation && pinnedMmio &&
            dev.rmmio==pinnedMmio && dev.rmmioSize==pinnedMmioBytes &&
            uint64_t(n48dal::kPpsmcResp)*4+4<=pinnedMmioBytes;
    }
    const char *sourceWhy(const n48live::Binding &b) const {
        if (!b.n44TableSerial) {
            if (!__atomic_load_n(&gSmuResumeLadder,__ATOMIC_ACQUIRE)) {
                if (n48vcnrt::powerReserved()) return "vcn-power-reserved";
                if (vcnrtOtherSmuOwner()) {
                    const char *why=smu_other_owner_why();
                    return why?why:"other-smu-owner";
                }
            }
            if (!__atomic_load_n(&gBootDpmReady,__ATOMIC_ACQUIRE)) return "boot-dpm-not-ready";
            if (__atomic_load_n(&gBootDpmPowerChanged,__ATOMIC_ACQUIRE)) return "boot-dpm-invalid";
            if (__atomic_load_n(&gBootDpmEpoch,__ATOMIC_ACQUIRE)!=b.capabilityEpoch) return "boot-dpm-epoch";
            if (!smu_boot_dpm_current(dev,b.capabilityEpoch)) return "boot-dpm";
            return nullptr;
        }
        // Only the private sampler runs under the VCN turn + DAL + SMU locks.
        // An ordinary video reservation can coexist with this read between frames.
        if (__atomic_load_n(&gSmuResumeLadder,__ATOMIC_ACQUIRE)) return "resume-ladder";
        if (vcnrtOtherSmuOwner()) {
            const char *why=smu_other_owner_why();
            return why?why:"other-smu-owner";
        }
        if (n48vcnrt::powerReserved()) {
            if (n48vcnrt::keptOwnerReservation()) return "vcn-kept-owner";
            if (!vcnrtOwnerHeld()) return "vcn-owner-not-held";
        }
        if (gDriverTableBootAddress.generation != b.generation) return "table-generation";
        if (gDriverTableBootAddress.serial != b.n44TableSerial) return "table-serial";
        return nullptr;
    }
    const char *retainedWhy(const n48live::Binding &b) const {
        if(__atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)!=current_thread())return "smu-owner";
        if(!gSmuDepth)return "smu-depth";
        if(!pinnedMmio)return "mmio-null";
        if(dev.rmmio!=pinnedMmio||dev.rmmioSize!=pinnedMmioBytes)return "mmio-mapping";
        if(uint64_t(n48dal::kPpsmcResp)*4u+4u>pinnedMmioBytes)return "mailbox-mapping";
        if(__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)!=b.generation)return "generation";
        if(dev.smuMetrics.activeGeneration!=b.generation)return "active-generation";
        if(!ticket.current(&dev,reinterpret_cast<uintptr_t>(current_thread())))return "ticket";
        return nullptr;
    }
    const char *ownsWhy(const n48live::Binding&b) const {
        if(!n48live::same(binding,b))return "binding-changed";
        if(const char *why=retainedWhy(b))return why;
        if(probe_now_us()>=deadline)return "deadline";
        if(!dev.smuOnline)return "smu-offline";
        if(smu_dp_policy_owned())return "dp-policy";
        if(const char *why=sourceWhy(b))return why;
        if(__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)!=b.generation)return "generation-late";
        if(dev.smuMetrics.activeGeneration!=b.generation)return "active-generation-late";
        if(!smu_boot_clock_policy_known(dev))return "clock-policy";
        if(!gDriverTableBootAddress.acknowledged)return "table-not-acked";
        if(gDriverTableBootAddress.dev!=&dev)return "table-device";
        if(gDriverTableBootAddress.bar0!=dev.bar0)return "table-bar0";
        if(!gDriverTableBootAddress.serial)return "table-serial-zero";
        if(gDriverTableBootAddress.serial>smu_traffic_serial())return "table-serial-future";
        if(gDriverTableBootAddress.offset!=offset)return "table-offset";
        if(!dev.vramMcBase)return "vram-mc-zero";
        if(!dev.bar0)return "bar0-null";
        if(!navi48_bar0_write_combined())return "bar0-not-wc";
        if(offset&0xffffu)return "offset-alignment";
        if(gDriverTableBootAddress.mc&0xffffu)return "mc-alignment";
        if(dev.vramMcBase>UINT64_MAX-offset)return "mc-overflow";
        if(gDriverTableBootAddress.mc!=dev.vramMcBase+offset)return "table-mc";
        if(offset>dev.bar0Size)return "offset-bar0";
        if(kSMUDriverTableSize>dev.bar0Size-offset)return "table-bar0";
        if(offset>dev.vramLimit)return "offset-vram-limit";
        if(kSMUDriverTableSize>dev.vramLimit-offset)return "table-vram-limit";
        if(offset>dev.vramSizeBytes)return "offset-vram-size";
        if(kSMUDriverTableSize>dev.vramSizeBytes-offset)return "table-vram-size";
        if(!ticket.current(&dev,reinterpret_cast<uintptr_t>(current_thread())))return "ticket-late";
        if(__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)!=b.generation)return "generation-final";
        return nullptr;
    }
    bool owns(const n48live::Binding&b) {
        const char *why=ownsWhy(b);
        if(why){lastWhy=why;return false;}
        return true;
    }
    uint64_t now(){return probe_now_us();}
    uint64_t serial(){return smu_traffic_serial();}
    bool idle(Navi48LiveTelemetry&r) {
        if(!owns(binding))return false;
        probe_mailbox_snapshot(dev,r.ppsmc_before,n48dal::kPpsmcMsg,n48dal::kPpsmcArg,n48dal::kPpsmcResp);
        probe_mailbox_snapshot(dev,r.dal_before,n48dal::kRegMsg,n48dal::kRegArg,n48dal::kRegResp);
        // A Navi 44 boot that never used DAL can still have its reset mailbox.
        const bool reset = binding.n44TableSerial && !r.dal_before[0] && !r.dal_before[1] && !r.dal_before[2];
        if(r.ppsmc_before[2]!=1){lastWhy="ppsmc-not-idle";return false;}
        if(r.dal_before[2]!=1&&!reset){lastWhy="dal-not-idle";return false;}
        return owns(binding);
    }
    bool prepare(uint8_t poison) {
        lastWhy=nullptr;
        if(!owns(binding))return false;
        if(!smu_table_hdp_available(dev)){lastWhy="hdp";return false;}
        bar0_memset_vram(dev,offset,uint32_t(poison)*0x01010101u,n48board::RawBytes);
        if(!smu_table_publish_cpu_writes(dev,[&]{return owns(binding);})){
            if(!lastWhy)lastWhy="prepare-publish";
            return false;
        }
        const volatile uint8_t *p=dev.bar0+offset;
        for(unsigned i=0;i<n48board::RawBytes;++i)if(p[i]!=poison){lastWhy="poison-readback";return false;}
        return owns(binding);
    }
    bool transfer(uint64_t end,Navi48LiveTelemetry&r) {
        lastWhy=nullptr;
        if(!owns(binding))return false;
        if(now()>=end){lastWhy="deadline";return false;}
        if(serial()!=r.serial_before){lastWhy="serial-before";return false;}
        uint32_t pp[3]{},dal[3]{};
        probe_mailbox_snapshot(dev,pp,n48dal::kPpsmcMsg,n48dal::kPpsmcArg,n48dal::kPpsmcResp);
        probe_mailbox_snapshot(dev,dal,n48dal::kRegMsg,n48dal::kRegArg,n48dal::kRegResp);
        for(unsigned i=0;i<3;++i){
            if(pp[i]!=r.ppsmc_before[i]){lastWhy="ppsmc-mailbox-changed";return false;}
            if(dal[i]!=r.dal_before[i]){lastWhy="dal-mailbox-changed";return false;}
        }
        if(!owns(binding))return false;
        if(now()>=end){lastWhy="deadline";return false;}
        smu_boot_dpm_before_ppsmc(PPSMC::TransferTableSmu2Dram,kSMUTableMetrics);
        // The narrow preservation rule above must not have changed the epoch.
        if(!owns(binding))return false;
        LiveMetricsPstateGuard pstate(binding.n44TableSerial != 0u);
        smu_note_traffic();
        WREG32(dev,n48dal::kPpsmcResp,0);
        WREG32(dev,n48dal::kPpsmcArg,kSMUTableMetrics);
        WREG32(dev,n48dal::kPpsmcMsg,PPSMC::TransferTableSmu2Dram);
        uint64_t last=now();
        for(unsigned i=0;i<101;++i){
            const auto t=now();
            if(t<last){lastWhy="time-nonmonotonic";break;}
            if(t>=end){lastWhy="deadline";break;}
            if(!owns(binding))break;
            last=t;
            ++r.polls;r.response=RREG32(dev,n48dal::kPpsmcResp);
            if(r.response)break;
            IOSleep(1);
        }
        if(!retained_mailboxes()){
            if(!lastWhy)lastWhy="retained-owner";
            return false;
        }
        probe_mailbox_snapshot(dev,r.ppsmc_after,n48dal::kPpsmcMsg,n48dal::kPpsmcArg,n48dal::kPpsmcResp);
        probe_mailbox_snapshot(dev,r.dal_after,n48dal::kRegMsg,n48dal::kRegArg,n48dal::kRegResp);
        r.response=r.ppsmc_after[2];
        r.observed_message=r.ppsmc_after[0];r.reply_value=r.ppsmc_after[1];
        if(!owns(binding))return false;
        if(now()<last){lastWhy="time-nonmonotonic";return false;}
        if(now()>=end){lastWhy="deadline";return false;}
        if(r.response!=1){lastWhy="no-response";return false;}
        if(r.ppsmc_after[0]!=PPSMC::TransferTableSmu2Dram){lastWhy="message-mismatch";return false;}
        if(r.ppsmc_after[2]!=1){lastWhy="response-register";return false;}
        for(unsigned i=0;i<3;++i){
            if(r.dal_before[i]!=r.dal_after[i]){lastWhy="dal-changed";return false;}
            completedPpsmc[i]=r.ppsmc_after[i];completedDal[i]=r.dal_after[i];
        }
        return true;
    }
    bool copy(uint8_t*out,uint32_t size) {
        lastWhy=nullptr;
        if(size!=n48board::RawBytes){lastWhy="copy-length";return false;}
        if(!owns(binding))return false;
        const volatile uint8_t*p=dev.bar0+offset;
        __asm__ __volatile__("mfence" ::: "memory");
        for(unsigned i=0;i<size;++i)out[i]=p[i];
        __asm__ __volatile__("mfence" ::: "memory");
        for(unsigned i=0;i<size;++i)if(out[i]!=p[i]){lastWhy="copy-readback";return false;}
        __asm__ __volatile__("mfence" ::: "memory");
        if(!owns(binding))return false;
        uint32_t pp[3]{},dal[3]{};
        probe_mailbox_snapshot(dev,pp,n48dal::kPpsmcMsg,n48dal::kPpsmcArg,n48dal::kPpsmcResp);
        probe_mailbox_snapshot(dev,dal,n48dal::kRegMsg,n48dal::kRegArg,n48dal::kRegResp);
        for(unsigned i=0;i<3;++i){
            if(pp[i]!=completedPpsmc[i]){lastWhy="copy-ppsmc-changed";return false;}
            if(dal[i]!=completedDal[i]){lastWhy="copy-dal-changed";return false;}
        }
        return owns(binding);
    }
    void quarantine() {
        __atomic_store_n(&gLiveMetricsFault,1u,__ATOMIC_RELEASE);
        smu_boot_dpm_invalidate(); // retain pinned mappings, never reset/retry
    }
};
static bool smu_live_metrics_table_owned() {
    if(__atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)!=current_thread() || !gSmuDepth)return false;
    return gLiveMetricsActive && gLiveMetricsActive->owns(gLiveMetricsActive->binding);
}

void smu_n44_sensors_locked(const DeviceContext &dev, const n48captureboot::ReadTicket &ticket,
                            Navi48LiveTelemetry &out) {
    n48live::empty(out, N48LiveNotReady, N48LiveOwner);
    if (__atomic_load_n(&gSmuOwner, __ATOMIC_ACQUIRE) != current_thread() || !gSmuDepth) {
        n44_sensor_log("locked: smu-owner", out.status, out.reason);
        return;
    }
    if (gLiveMetricsActive) {
        n44_sensor_log("locked: active", out.status, out.reason);
        return;
    }
    if (!ticket.current(&dev)) {
        n44_sensor_log("locked: ticket", out.status, out.reason);
        return;
    }
    if (!dev.smuOnline) {
        n44_sensor_log("locked: smu-offline", out.status, out.reason);
        return;
    }
    if (smu_dp_policy_owned()) {
        n44_sensor_log("locked: dp-policy", out.status, out.reason);
        return;
    }
    auto &state = gLiveMetricsState;
    if (state.stopped) {
        out.status = N48LiveStopped;
        out.reason = state.stopReason;
        n44_sensor_log("locked: stopped", out.status, out.reason);
        return;
    }
    if (n48dcn::mainRateBusy()) {
        n48live::empty(out, N48LiveBusy, N48LiveOwner);
        n44_sensor_log("locked: main-rate-busy", out.status, out.reason);
        return;
    }
    const auto &table = gDriverTableBootAddress;
    const n48live::Binding binding{table.generation, 0, table.firmware, table.driverIf, table.scpm, table.serial};
    if (card().kind != CardKind::Navi44 || !dev.ip.isVersion(IPBlock::GC,12,0,0) ||
        !dev.ip.isVersion(IPBlock::MP1,14,0,2) || !dev.ip.isResolved(IPBlock::MP1,1)) {
        out.reason = N48LiveProfile;
        n44_sensor_log("locked: platform", out.status, out.reason);
        return;
    }
    if (!table.acknowledged || !table.serial || !n48live::validProfile(binding)) {
        out.reason = N48LiveProfile;
        n44_sensor_log("locked: binding-profile", out.status, out.reason);
        return;
    }
    if (dev.vramBase > UINT64_MAX - kSMUDriverTableVRAMOffset ||
        SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_66) != n48dal::kPpsmcMsg ||
        SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_82) != n48dal::kPpsmcArg ||
        SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_90) != n48dal::kPpsmcResp) {
        out.reason = N48LiveProfile;
        n44_sensor_log("locked: mailbox-profile", out.status, out.reason);
        return;
    }
    const auto begin = probe_now_us();
    if (begin > UINT64_MAX - n48live::BudgetUs) {
        out.reason = N48LiveTime;
        n44_sensor_log("locked: time-overflow", out.status, out.reason);
        return;
    }
    LiveMetricsIO io{dev, ticket, binding, dev.vramBase + kSMUDriverTableVRAMOffset, begin + n48live::BudgetUs};
    if (const char *why = io.ownsWhy(binding)) {
        io.lastWhy = why;
        n44_sensor_log(io.lastWhy, out.status, out.reason);
        return;
    }
    if (!smu_table_hdp_available(dev)) {
        io.lastWhy = "hdp";
        n44_sensor_log(io.lastWhy, out.status, out.reason);
        return;
    }
    // A successful resume reprograms both address halves on a new generation.
    // Preserve a terminal failure across resumes and never reuse a sample.
    if (state.sequence && state.binding.generation != binding.generation) {
        state.sequence = 0;
        state.baseline = false;
    }
    gLiveMetricsActive = &io;
    n48live::capture(io, state, binding, out);
    gLiveMetricsActive = nullptr;
    if (out.status != N48LiveObserved && out.status != N48LiveRateLimited)
        n44_sensor_log(io.lastWhy ? io.lastWhy : "capture", out.status, out.reason);
}

void smu_live_telemetry(const DeviceContext&dev,const n48captureboot::ReadTicket&ticket,
                      Navi48LiveTelemetry&out) {
    n48live::empty(out);
    if(!ticket.current(&dev,reinterpret_cast<uintptr_t>(current_thread()))) {out.reason=N48LiveOwner;return;}
    struct TrySequence {bool held=smu_lock_try_enter();~TrySequence(){if(held)smu_lock_exit();}} sequence;
    if(!sequence.held){out.status=N48LiveBusy;out.reason=N48LiveLock;return;}
    if(gLiveMetricsActive){out.status=N48LiveBusy;out.reason=N48LiveOwner;return;}
    if(gLiveMetricsState.stopped){out.status=N48LiveStopped;out.reason=gLiveMetricsState.stopReason;return;}
    if(!ticket.current(&dev,reinterpret_cast<uintptr_t>(current_thread())) || !dev.smuOnline || !dev.ip.isResolved(IPBlock::MP1,1) ||
       !smu_boot_clock_policy_known(dev) || smu_dp_policy_owned() || smu_query_probe_owned()){
        out.reason=N48LiveOwner;return;
    }
    const auto &gc=dev.ip.version[(int)IPBlock::GC];
    if(gc.major!=12 || gc.minor!=0 || gc.rev!=1 ||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_66)!=n48dal::kPpsmcMsg ||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_82)!=n48dal::kPpsmcArg ||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_90)!=n48dal::kPpsmcResp ||
       !dev.rmmio || uint64_t(n48dal::kPpsmcResp)*4+4>dev.rmmioSize){out.reason=N48LiveProfile;return;}
    n48dpmem::BootTables tables{};
    if(!smu_boot_dpm_copy(dev,&tables)){out.reason=N48LiveProfile;return;}
    const n48board::Profile *profile=nullptr;
    if(const auto *p=smu_board_boot_series_record()){
        if(n48boardref::diagnostic_reference(*p))profile=&p->profile;
    }else if(const auto *single=smu_board_boot_record()){
        if(n48boardref::diagnostic_reference(*single))profile=&single->profile;
    }
    const auto generation=__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE);
    if(!profile || profile->reserved || !(profile->featuresLo&2u) || generation!=profile->epoch ||
       dev.vramBase>UINT64_MAX-kSMUDriverTableVRAMOffset){out.reason=N48LiveProfile;return;}
    const auto begin=probe_now_us();if(begin>UINT64_MAX-n48live::BudgetUs){out.reason=N48LiveTime;return;}
    const n48live::Binding binding{generation,tables.epoch,profile->firmware,profile->driverIf,profile->scpm};
    LiveMetricsIO io{dev,ticket,binding,dev.vramBase+kSMUDriverTableVRAMOffset,begin+n48live::BudgetUs};
    // Private pointer is visible only to this thread under the shared lock.
    gLiveMetricsActive=&io;
    n48live::capture(io,gLiveMetricsState,binding,out);
    gLiveMetricsActive=nullptr;
}
