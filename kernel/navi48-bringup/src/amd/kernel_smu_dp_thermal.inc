// Included after private704 and live telemetry implementations. Uses the same
// pinned driver-table slot and sequence lock. No new fan/power/table setter.
#include "smu_transport_trace.h"
static n48thermal::State gDpThermal;
static n48thermal::Sample gDpThermalSample;
static uint8_t gDpThermalRaw[n48board::RawBytes];
static n48smutrace::Record gDpThermalTrace;
static_assert(n48board::RawBytes==n48smutrace::Bytes,"trace buffer extent");
struct DpThermalCapture;
static DpThermalCapture *gDpThermalActive;
// roadmap-4k160 E8: copy of the boot post-engine record; flag 2 = published.
static Navi48PostEngineReport gDpBootThermalRecord;
static uint32_t gDpBootThermalRecordState;
void smu_dp_thermal_boot_record(const Navi48PostEngineReport&r){
    if(r.version!=2||r.bytes!=sizeof(r)||r.state!=N48PostComplete||r.count!=2)return;
    uint32_t expected=0;
    if(!__atomic_compare_exchange_n(&gDpBootThermalRecordState,&expected,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    gDpBootThermalRecord=r;
    __atomic_store_n(&gDpBootThermalRecordState,2u,__ATOMIC_RELEASE);
}
uint64_t smu_dp_thermal_boot_seed_age_us(){
    uint32_t v=0;const bool present=PE_parse_boot_argn("navi48-dp160-bootthermal",&v,sizeof(v));
    return n48thermal::bootSeedAgeUs(present,v);
}
struct DpThermalCapture {
    const DeviceContext&dev;uint32_t token;uint64_t epoch,generation,offset,end;
    const volatile uint8_t*pinnedBar=dev.bar0;
    const volatile uint32_t*pinnedMmio=dev.rmmio;
    const uint64_t pinnedBarBytes=dev.bar0Size,pinnedMmioBytes=dev.rmmioSize;
    bool beside=false,noted=false;      // 0.1.209: inside the video engine's bracket (vcn50Beside), where the messages together are one step of the serial
    bool tables() const { return beside?smu_boot_dpm_current_held(dev,epoch):smu_boot_dpm_current(dev,epoch); }      // 0.1.210
    bool otherOwner() const { return beside?vcnrtOtherSmuOwner()||!vcn50Owned(dev):smu_query_probe_owned(); }
    // After timeout the command epoch is invalid. Only the lifetime-pinned
    // mappings may still be read under the same sequence owner. This predicate
    // is exclusively for observation, NEVER for another firmware request.
    bool retained() const {
        return __atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)==current_thread()&&gSmuDepth&&
            __atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)==generation&&
            dev.smuMetrics.activeGeneration==generation&&
            gDriverTableBootAddress.acknowledged&&gDriverTableBootAddress.dev==&dev&&
            gDriverTableBootAddress.bar0==pinnedBar&&gDriverTableBootAddress.offset==offset&&
            dev.bar0==pinnedBar&&dev.bar0Size==pinnedBarBytes&&pinnedBar&&
            dev.rmmio==pinnedMmio&&dev.rmmioSize==pinnedMmioBytes&&pinnedMmio&&
            uint64_t(n48dal::kPpsmcResp)*4+4<=pinnedMmioBytes&&
            dev.vramMcBase&&dev.vramMcBase<=UINT64_MAX-offset&&
            gDriverTableBootAddress.mc==dev.vramMcBase+offset&&
            navi48_bar0_write_combined()&&!(offset&0xffffu)&&
            offset<=pinnedBarBytes&&kSMUDriverTableSize<=pinnedBarBytes-offset&&
            offset<=dev.vramLimit&&kSMUDriverTableSize<=dev.vramLimit-offset&&
            offset<=dev.vramSizeBytes&&kSMUDriverTableSize<=dev.vramSizeBytes-offset;
    }
    // (issue #27 diagnostics) the first term of owns() that is false, 0 = all hold. The terms in owns()'s own order.
    uint32_t why() const {
        if(probe_now_us()>=end)return 1;
        if(__atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)!=current_thread()||!gSmuDepth)return 2;
        if(!dal_dp_thermal_owned(dev,token))return 3;
        if(!tables())return 4;
        if(__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)!=generation)return 5;
        if(dev.smuMetrics.activeGeneration!=generation)return 6;
        if(!dev.smuOnline)return 7;
        if(!smu_boot_clock_policy_known(dev))return 8;
        if(otherOwner())return 9;
        if(!gDriverTableBootAddress.acknowledged||gDriverTableBootAddress.dev!=&dev)return 10;
        if(gDriverTableBootAddress.bar0!=dev.bar0||gDriverTableBootAddress.offset!=offset)return 11;
        if(!dev.vramMcBase||dev.vramMcBase>UINT64_MAX-offset||gDriverTableBootAddress.mc!=dev.vramMcBase+offset)return 12;
        if(!dev.bar0||!navi48_bar0_write_combined()||(offset&0xffffu))return 13;
        if(offset>dev.bar0Size||kSMUDriverTableSize>dev.bar0Size-offset)return 14;
        if(offset>dev.vramLimit||kSMUDriverTableSize>dev.vramLimit-offset)return 15;
        if(offset>dev.vramSizeBytes||kSMUDriverTableSize>dev.vramSizeBytes-offset)return 16;
        return 0;
    }
    bool owns() const {
        return probe_now_us()<end &&
            __atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)==current_thread() && gSmuDepth &&
            dal_dp_thermal_owned(dev,token) && tables() &&
            __atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)==generation &&
            dev.smuMetrics.activeGeneration==generation && dev.smuOnline &&
            smu_boot_clock_policy_known(dev) && !otherOwner() &&
            gDriverTableBootAddress.acknowledged && gDriverTableBootAddress.dev==&dev &&
            gDriverTableBootAddress.bar0==dev.bar0 && gDriverTableBootAddress.offset==offset &&
            dev.vramMcBase && dev.vramMcBase<=UINT64_MAX-offset &&
            gDriverTableBootAddress.mc==dev.vramMcBase+offset &&
            dev.bar0 && navi48_bar0_write_combined() && !(offset&0xffffu) &&
            offset<=dev.bar0Size && kSMUDriverTableSize<=dev.bar0Size-offset &&
            offset<=dev.vramLimit && kSMUDriverTableSize<=dev.vramLimit-offset &&
            offset<=dev.vramSizeBytes && kSMUDriverTableSize<=dev.vramSizeBytes-offset;
    }
};
static void smu_dp_thermal_trace_failure(const DpThermalCapture&capture){
    struct IO {
        const DpThermalCapture&c;
        uint64_t now(){return probe_now_us();}
        bool retained(){return c.retained();}
        uint32_t reg(unsigned i){
            const uint32_t regs[]={n48dal::kPpsmcMsg,n48dal::kPpsmcArg,n48dal::kPpsmcResp,
                                  n48dal::kRegMsg,n48dal::kRegArg,n48dal::kRegResp};
            return RREG32(c.dev,regs[i]);
        }
        uint8_t byte(unsigned i){return c.pinnedBar[c.offset+i];}
        void barrier(){__asm__ __volatile__("mfence" ::: "memory");}
    }io{capture};
    auto&r=gDpThermalTrace;
    r.returnUs=probe_now_us();r.serialEnd=smu_traffic_serial();
    n48smutrace::capture(io,r,gDpThermalRaw);
    SMU_LOG("DP-THERMAL-TRACE v1 seq=%u stage=%u msg=%x param=%x sent=%u rc=%x rc_known=%u export=%u poison_ok=%u mc=%llx request_us=%llu return_us=%llu traffic=%llu/%llu",
        r.sequence,static_cast<uint32_t>(r.stage),r.requestedMsg,r.requestedParam,r.sent,r.rc,r.rcKnown,r.exportSent,r.poisonVerified,
        (unsigned long long)r.mc,(unsigned long long)r.requestUs,(unsigned long long)r.returnUs,
        (unsigned long long)r.serialStart,(unsigned long long)r.serialEnd);
    SMU_LOG("DP-THERMAL-TRACE buffer seq=%u stop=%u first=%u second=%u complete=%u stable=%u prefix_changed=%u tail_changed=%u changed_end=%u differing=%u hash=%x/%x observe_us=%llu/%llu; diagnostic-only no-valid-sample",
        r.sequence,static_cast<uint32_t>(r.stop),r.firstBytes,r.secondBytes,r.bufferComplete,r.bufferStable,
        r.changedPrefix,r.changedTail,r.changedEnd,r.differingBytes,r.hashFirst,r.hashSecond,
        (unsigned long long)r.observationStartUs,(unsigned long long)r.observationEndUs);
    SMU_LOG("DP-THERMAL-TRACE mailbox seq=%u reads=%u stable=%u ppsmc=%x/%x/%x->%x/%x/%x dal=%x/%x/%x->%x/%x/%x; snapshots-after-failure",
        r.sequence,r.registersRead,r.mailboxStable,r.mailboxBefore[0],r.mailboxBefore[1],r.mailboxBefore[2],
        r.mailboxAfter[0],r.mailboxAfter[1],r.mailboxAfter[2],r.mailboxBefore[3],r.mailboxBefore[4],r.mailboxBefore[5],
        r.mailboxAfter[3],r.mailboxAfter[4],r.mailboxAfter[5]);
}
// roadmap-4k160 E3: after a TABLE5 export timeout, observe ONLY (no write, no new
// message) whether/when PMFW answers late. Same retained-mapping predicate as the
// failure trace. Bounded: LateWatchUs, 1 ms polls. The sticky fault/stop decision
// made before this watch is unchanged; a late answer never re-qualifies anything.
static constexpr uint64_t kDpThermalLateWatchUs=2000000;
static void smu_dp_thermal_watch_late(const DpThermalCapture&c,uint8_t poison,uint64_t requestUs){
    const uint64_t start=probe_now_us();
    uint64_t now=start,firstUs=0;uint32_t first=0,polls=0;bool kept=c.retained();
    while(kept&&now-start<kDpThermalLateWatchUs&&polls<2101){
        const uint32_t resp=RREG32(c.dev,n48dal::kPpsmcResp);++polls;
        if(resp){first=resp;firstUs=now;break;}
        IOSleep(1);const auto t=probe_now_us();if(t<now)break;now=t;kept=c.retained();
    }
    unsigned changed=0;
    if(c.retained()){__asm__ __volatile__("mfence" ::: "memory");
        for(unsigned i=0;i<n48board::RawBytes;++i)if(c.pinnedBar[c.offset+i]!=poison)++changed;}
    const uint32_t msg=c.retained()?RREG32(c.dev,n48dal::kPpsmcMsg):0xffffffffu;
    const uint32_t arg=c.retained()?RREG32(c.dev,n48dal::kPpsmcArg):0xffffffffu;
    SMU_LOG("DP-THERMAL-LATE v1 resp=%x first_us=%llu after_request_us=%llu watched_us=%llu polls=%u retained=%u msg/arg=%x/%x table_changed_bytes=%u; observe-only no-write no-retry",
        first,(unsigned long long)firstUs,(unsigned long long)(firstUs&&firstUs>=requestUs?firstUs-requestUs:0),
        (unsigned long long)(probe_now_us()-start),polls,kept,msg,arg,changed);
}
static bool smu_dp_thermal_beside() { return gDpThermalActive && gDpThermalActive->beside; }
// Whether this message moves the traffic serial: beside a video only the first one of a reading does.
static bool smu_dp_thermal_counts() {
    if(!smu_dp_thermal_beside())return true;
    const bool first=!gDpThermalActive->noted;gDpThermalActive->noted=true;return first;
}
static bool smu_dp_thermal_table_owned() {
    return gDpThermalActive && gDpThermalActive->owns();
}
bool smu_dp_thermal_channel_query_owned(const DeviceContext&dev,uint32_t token){
    return gDpThermalActive && &gDpThermalActive->dev==&dev &&
        gDpThermalActive->token==token && gDpThermalActive->owns();
}
static bool smu_dp_thermal_query_allowed(uint32_t msg,uint32_t param) {
    return smu_dp_thermal_table_owned() &&
        (((msg==PPSMC::GetRunningSmuFeaturesLow||msg==PPSMC::GetRunningSmuFeaturesHigh)&&!param)||
         (msg==PPSMC::TransferTableSmu2Dram&&param==kSMUTableMetrics));
}
bool smu_dp_thermal_current(const DeviceContext&dev,uint32_t token) {
    if(!dal_dp_thermal_owned(dev,token))return false;
    const auto generation=__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE);
    if(!smu_boot_dpm_current(dev,gDpThermal.owner.epoch)||!smu_boot_clock_policy_known(dev))return false;
    const n48thermal::Identity id{gDpThermal.owner.epoch,generation,token,0x685000,0x33};
    return n48thermal::current(gDpThermal,id,probe_now_us());
}
// (S3 resume) the thermal owner of round 1 belongs to the SMU before the sleep (see smu_s3_dp_policy_reset).
void smu_s3_dp_thermal_reset(){gDpThermal={};gDpThermalSample={};}
bool smu_dp_thermal_copy(const DeviceContext&dev,uint32_t token,n48thermal::State*out){
    if(!out||!smu_dp_thermal_current(dev,token))return false;
    *out=gDpThermal;return smu_dp_thermal_current(dev,token);
}
// 0.1.201: a start that asked for a higher memory clock and does not run at it gets no high refresh rate (uclkMeasured); the next one is a stock one.
static void smu_dp_thermal_memory_note(){
    static bool noted;
    if(noted||!n48thermalmodel::uclkRaised()||gDpThermal.reason!=n48thermal::Reason::Memory)return;
    noted=true;gTuneMemoryMissed=true;navi48_tune_note_hang();
    SMU_LOG("tune: the memory clock reads %u MHz, %u MHz was asked for: no high refresh rate in this session, stock values from the next start on",
        gDpThermal.memory.uclkMHz,n48thermalmodel::gUclkHold.raised);
}
bool smu_dp_thermal_capture(const DeviceContext&dev,uint32_t token,
                            n48thermal::State*out,uint64_t deadline) {
    if(!out)return false;
    *out=gDpThermal;
    if(gDpThermalActive||gDpThermal.stopped||!dal_dp_thermal_owned(dev,token))return false;
    if(__atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)!=current_thread()||!gSmuDepth)return false;
    N48LogQuiet quiet;   // (issue #27) the 100 ms window below must not wait for the verbose boot console (n48log.h)
    const uint64_t start=probe_now_us();
    // Calls made too early cause no IO and do not poison a healthy baseline.
    if(gDpThermal.samples && (start<gDpThermal.lastUs||start-gDpThermal.lastUs<n48thermal::MinSeparationUs))return false;
    n48dpmem::BootTables tables{};
    bool zeroOn=false;uint64_t fanEpoch=0;   // 886: this boot's fan policy (Zero RPM switched off at boot, or kept)
    if(!smu_boot_dpm_copy(dev,&tables)||tables.firmware!=0x685000||tables.driverIf!=0x33||!smu_zero_rpm_policy(&zeroOn,&fanEpoch)||
       fanEpoch!=__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)||
       dev.vramBase>UINT64_MAX-kSMUDriverTableVRAMOffset||
       start>=deadline||start>UINT64_MAX-n48thermal::MaxTransferUs)return false;
    const auto limit=start+n48thermal::MaxTransferUs;
    DpThermalCapture capture{dev,token,tables.epoch,fanEpoch,
        dev.vramBase+kSMUDriverTableVRAMOffset,deadline<limit?deadline:limit};
    if(!capture.owns()||!smu_table_hdp_available(dev)||!dev.rmmio||uint64_t(n48dal::kPpsmcResp)*4+4>dev.rmmioSize||
       !dev.ip.isVersion(IPBlock::MP1,14,0,3)||!dev.ip.isVersion(IPBlock::GC,12,0,1)||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_66)!=n48dal::kPpsmcMsg||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_90)!=n48dal::kPpsmcResp||
       RREG32(dev,n48dal::kPpsmcResp)!=1||RREG32(dev,n48dal::kRegResp)!=1)return false;
    gDpThermalSample={};auto&s=gDpThermalSample;
    gDpThermalTrace={};auto&trace=gDpThermalTrace;
    trace.sequence=gDpThermal.samples+1;trace.mc=gDriverTableBootAddress.mc;
    trace.serialStart=smu_traffic_serial();
    s.owner={tables.epoch,capture.generation,token,tables.firmware,tables.driverIf};
    s.sentUs=start;s.serialStart=smu_traffic_serial();
    s.knownBoardTable=true;s.zeroRpmOff=!zeroOn;s.idleClampMHz=smu_boot_idle_clamp_mhz(dev);s.clampWaived=smu_boot_idle_clamp_waived(dev);
    gDpThermalActive=&capture;
    struct Scope{~Scope(){gDpThermalActive=nullptr;}}scope;
    bool attempted=false;
    auto failed=[&](){
        gDpThermal.stopped=true;gDpThermal.qualified=false;gDpThermal.validUntil=0;
        gDpThermal.reason=n48thermal::Reason::Transport;*out=gDpThermal;
        // No reset/retry or freeing the slot after an uncertain export.
        if(attempted && RREG32(dev,n48dal::kPpsmcResp)!=1)
            __atomic_store_n(&gLiveMetricsFault,1u,__ATOMIC_RELEASE);
        smu_dp_thermal_trace_failure(capture);
        // (issue #27 diagnostics) ONE short line: the stage, the first false term of the capture's ownership (owns(): 1 time, 2 sequence owner, 3 the DP owner
        // (dal_dp_thermal_owned_why below it), 4 DPM tables, 5/6 metrics generation, 7 SMU offline, 8 clock policy, 9 probe owner, 10-16 the driver-table slot),
        // the last message's rc / sent and the traffic counter against the trace's start. (The word "serial" stays out of these lines: RDNA4 Report deletes every
        // line holding it, which hid them from the first hdmi3 report.)
        SMU_LOG("DP-THERMAL-WHY seq=%u stage=%u owns_why=%u dal_why=%u msg=0x%x rc=0x%x sent=%u traffic=%llu start=%llu left_us=%lld",
            trace.sequence,static_cast<uint32_t>(trace.stage),capture.why(),dal_dp_thermal_owned_why(dev,token),trace.requestedMsg,trace.rc,trace.sent,
            (unsigned long long)smu_traffic_serial(),(unsigned long long)trace.serialStart,(long long)capture.end-(long long)probe_now_us());
        // E3: only for the metrics export itself, and only after it was sent.
        if(trace.stage==n48smutrace::Stage::Export&&trace.exportSent&&RREG32(dev,n48dal::kPpsmcResp)==0)
            smu_dp_thermal_watch_late(capture,static_cast<uint8_t>(trace.poison&0xffu),trace.requestUs);
        return false;
    };
    uint64_t serial=s.serialStart;
    auto query=[&](uint32_t msg,uint32_t param,uint32_t&value){
        const auto now=probe_now_us();if(!capture.owns()||now>=capture.end||serial==UINT64_MAX)return false;
        trace.requestedMsg=msg;trace.requestedParam=param;trace.requestUs=now;trace.sent=0;
        bool sent=false;
        const auto rc=smu_dp_ppsmc_send(dev,msg,param,capture.end-now,&value,&sent);attempted|=sent;
        trace.rc=static_cast<uint32_t>(rc);trace.rcKnown=1;trace.sent=sent;
        if(msg==PPSMC::TransferTableSmu2Dram)trace.exportSent=sent;
        if(rc!=kIOReturnSuccess||!sent||smu_traffic_serial()!=serial+1)return false;
        ++serial;return capture.owns();
    };
    // DAL GetNumUmcChannels returns the effective count directly. An unknown
    // topology refuses the fixed DML program; VBIOS width is not substituted.
    attempted=true;
    trace.stage=n48smutrace::Stage::Channels;
    if(serial==UINT64_MAX||!dal_dp_thermal_channels(dev,token,&s.umcChannels,capture.end)||
       smu_traffic_serial()!=serial+1||!capture.owns())return failed();
    ++serial;
    trace.stage=n48smutrace::Stage::FeaturesLow;
    if(!query(PPSMC::GetRunningSmuFeaturesLow,0,s.featuresLo))return failed();
    trace.stage=n48smutrace::Stage::FeaturesHigh;
    if(!query(PPSMC::GetRunningSmuFeaturesHigh,0,s.featuresHi))return failed();
    s.automaticFan=(s.featuresLo&(1u<<29))!=0;
    if(const auto bootAge=smu_dp_thermal_boot_seed_age_us()){
        // E8: no TransferTableSmu2Dram. Metrics bytes come from boot entry N
        // (the driver's own completed export of this SMU lifetime).
        const auto index=gDpThermal.samples;
        if(index>1||__atomic_load_n(&gDpBootThermalRecordState,__ATOMIC_ACQUIRE)!=2u)return failed();
        const auto&e=gDpBootThermalRecord.entries[index];const auto&m=e.metrics;
        if(e.before.state!=N48MailboxComplete||e.after.state!=N48MailboxComplete||
           m.status!=N48LiveObserved||m.response!=1||m.changed_bytes!=n48board::ExternalBytes||
           m.firmware!=0x685000||m.driver_if!=0x33||m.generation!=capture.generation||
           m.capability_epoch!=tables.epoch||sizeof(m.raw)!=n48board::ExternalBytes)return failed();
        for(unsigned i=0;i<n48board::ExternalBytes;++i)s.raw[i]=m.raw[i];
        s.changedEnd=m.changed_bytes;s.bootSeeded=true;s.bootIndex=index;
        s.bootRequestedUs=m.requested_us;s.bootCopiedUs=m.copied_us;
        if(!capture.owns()||smu_traffic_serial()!=serial)return failed();
        s.serialEnd=serial;s.copiedUs=probe_now_us();s.response=1;s.coherent=true;
        trace.stage=n48smutrace::Stage::Validate;
        const bool ready=n48thermal::observe(gDpThermal,s,s.copiedUs,bootAge);*out=gDpThermal;
        smu_dp_thermal_memory_note();
        SMU_LOG("DP-THERMAL-BOOTSEED v1 seq=%u entry=%u boot_copied_us=%llu age_ms=%llu policy_s=%llu ready=%u reason=%u",
            trace.sequence,index,(unsigned long long)m.copied_us,
            (unsigned long long)((s.copiedUs-m.copied_us)/1000u),(unsigned long long)(bootAge/1000000u),
            (unsigned)ready,(unsigned)gDpThermal.reason);
        return ready;
    }
    const uint8_t poison=(gDpThermal.samples&1u)?0x5a:0xa5;
    trace.stage=n48smutrace::Stage::Poison;trace.poison=poison;
    if(!capture.owns())return failed();
    bar0_memset_vram(dev,capture.offset,uint32_t(poison)*0x01010101u,n48board::RawBytes);
    if(!smu_table_publish_cpu_writes(dev,[&]{return capture.owns();}))return failed();
    const volatile uint8_t*raw=dev.bar0+capture.offset;
    for(unsigned i=0;i<n48board::RawBytes;++i)if(raw[i]!=poison)return failed();
    trace.poisonVerified=1;trace.stage=n48smutrace::Stage::Export;
    uint32_t reply=0;
    if(!query(PPSMC::TransferTableSmu2Dram,kSMUTableMetrics,reply)||reply)return failed();
    trace.stage=n48smutrace::Stage::Copy;
    SMU_LOG("DP-THERMAL-OK v1 seq=%u export_us=%llu request_us=%llu",trace.sequence,
        (unsigned long long)(probe_now_us()-trace.requestUs),(unsigned long long)trace.requestUs);
    __asm__ __volatile__("mfence" ::: "memory");
    for(unsigned i=0;i<n48board::RawBytes;++i)gDpThermalRaw[i]=raw[i];
    __asm__ __volatile__("mfence" ::: "memory");
    for(unsigned i=0;i<n48board::RawBytes;++i){
        if(gDpThermalRaw[i]!=raw[i])return failed();
        if(gDpThermalRaw[i]!=poison)s.changedEnd=i+1;
    }
    if(!capture.owns()||smu_traffic_serial()!=serial)return failed();
    for(unsigned i=0;i<n48board::ExternalBytes;++i)s.raw[i]=gDpThermalRaw[i];
    s.serialEnd=serial;s.copiedUs=probe_now_us();s.response=1;s.coherent=true;
    trace.stage=n48smutrace::Stage::Validate;
    const bool ready=n48thermal::observe(gDpThermal,s,s.copiedUs);*out=gDpThermal;
    smu_dp_thermal_memory_note();
    return ready;
}
// roadmap-4k160 885: the temperature / fan READING on request (amd/n48_thermal_monitor_pure.h). The same owner, the same pinned
// table address and the same export as smu_dp_thermal_capture above, with three differences: it never touches the qualification
// state gDpThermal (a reading must not stop or extend a clock permit), it does not ask the channel count, and a refusal before the
// first message leaves everything as it was. A message that was SENT and not answered is handled exactly as above (the mailbox is
// uncertain: the qualification stops, nothing is retried).
static uint64_t gDpThermalMonitorLastUs;
static uint32_t gDpThermalMonitorCount;
bool smu_dp_thermal_monitor(const DeviceContext&dev,uint32_t token,n48tmon::Reading*out,uint64_t deadline,bool beside){
    if(!out)return false;
    *out={};
    auto refuse=[&](n48tmon::Refusal r){out->refusal=static_cast<uint32_t>(r);return false;};
    if(gDpThermalActive||!dal_dp_thermal_owned(dev,token)||
       __atomic_load_n(&gSmuOwner,__ATOMIC_ACQUIRE)!=current_thread()||!gSmuDepth)return refuse(n48tmon::Refusal::Owner);
    N48LogQuiet quiet;   // (issue #27) as in smu_dp_thermal_capture
    const uint64_t start=probe_now_us();
    n48dpmem::BootTables tables{};
    bool zeroOn=false;uint64_t fanEpoch=0;   // 886
    n48tmon::Gate g{};
    g.owner=token!=0;g.owned=true;g.phaseHeld=true;g.serialMatches=true;   // the phase and the receipt are dal_dp_thermal_monitor's checks
    g.samplerFaulted=(gDpThermal.stopped&&gDpThermal.reason==n48thermal::Reason::Transport)||
        __atomic_load_n(&gLiveMetricsFault,__ATOMIC_ACQUIRE)!=0u;
    g.policyKnown=smu_boot_dpm_copy(dev,&tables,beside)&&tables.firmware==0x685000&&tables.driverIf==0x33&&smu_zero_rpm_policy(&zeroOn,&fanEpoch)&&
        fanEpoch==__atomic_load_n(&dev.smuMetrics.generation,__ATOMIC_ACQUIRE)&&
        dev.vramBase<=UINT64_MAX-kSMUDriverTableVRAMOffset;
    out->zeroRpmOn=zeroOn?1u:0u;
    g.nowUs=start;g.lastReadUs=gDpThermalMonitorLastUs;g.lastSampleUs=gDpThermal.samples?gDpThermal.lastUs:0;
    const auto why=n48tmon::admit(g);
    if(why!=n48tmon::Refusal::None)return refuse(why);
    if(start>=deadline||start>UINT64_MAX-n48thermal::MaxTransferUs)return refuse(n48tmon::Refusal::Argument);
    const auto limit=start+n48thermal::MaxTransferUs;
    DpThermalCapture capture{dev,token,tables.epoch,fanEpoch,
        dev.vramBase+kSMUDriverTableVRAMOffset,deadline<limit?deadline:limit};
    capture.beside=beside;
    if(!capture.owns()||!smu_table_hdp_available(dev)||!dev.rmmio||uint64_t(n48dal::kPpsmcResp)*4+4>dev.rmmioSize||
       !dev.ip.isVersion(IPBlock::MP1,14,0,3)||!dev.ip.isVersion(IPBlock::GC,12,0,1)||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_66)!=n48dal::kPpsmcMsg||
       SOC15_REG_OFFSET_BIDX(dev,IPBlock::MP1,1,MP1Regs::C2PMSG_90)!=n48dal::kPpsmcResp||
       RREG32(dev,n48dal::kPpsmcResp)!=1||RREG32(dev,n48dal::kRegResp)!=1)return refuse(n48tmon::Refusal::Owner);
    gDpThermalTrace={};auto&trace=gDpThermalTrace;
    trace.sequence=0x1000u+(++gDpThermalMonitorCount);trace.mc=gDriverTableBootAddress.mc;
    trace.serialStart=smu_traffic_serial();
    out->sentUs=start;out->serialStart=smu_traffic_serial();
    gDpThermalMonitorLastUs=start;
    gDpThermalActive=&capture;
    struct Scope{~Scope(){gDpThermalActive=nullptr;}}scope;
    bool attempted=false;
    auto failed=[&](){
        // Nothing sent yet: nothing changed, nothing to distrust.
        if(!attempted)return refuse(n48tmon::Refusal::Owner);
        gDpThermal.stopped=true;gDpThermal.qualified=false;gDpThermal.validUntil=0;
        gDpThermal.reason=n48thermal::Reason::Transport;
        if(RREG32(dev,n48dal::kPpsmcResp)!=1)
            __atomic_store_n(&gLiveMetricsFault,1u,__ATOMIC_RELEASE);
        smu_dp_thermal_trace_failure(capture);
        if(trace.stage==n48smutrace::Stage::Export&&trace.exportSent&&RREG32(dev,n48dal::kPpsmcResp)==0)
            smu_dp_thermal_watch_late(capture,static_cast<uint8_t>(trace.poison&0xffu),trace.requestUs);
        return refuse(n48tmon::Refusal::Transport);
    };
    uint64_t serial=out->serialStart,step=1;      // 0.1.209: beside a video the serial moves with the first message alone
    auto query=[&](uint32_t msg,uint32_t param,uint32_t&value){
        const auto now=probe_now_us();if(!capture.owns()||now>=capture.end||serial==UINT64_MAX)return false;
        trace.requestedMsg=msg;trace.requestedParam=param;trace.requestUs=now;trace.sent=0;
        bool sent=false;
        const auto rc=smu_dp_ppsmc_send(dev,msg,param,capture.end-now,&value,&sent);attempted|=sent;
        trace.rc=static_cast<uint32_t>(rc);trace.rcKnown=1;trace.sent=sent;
        if(msg==PPSMC::TransferTableSmu2Dram)trace.exportSent=sent;
        if(rc!=kIOReturnSuccess||!sent||smu_traffic_serial()!=serial+step)return false;
        serial+=step;step=beside?0u:1u;return capture.owns();
    };
    trace.stage=n48smutrace::Stage::FeaturesLow;
    if(!query(PPSMC::GetRunningSmuFeaturesLow,0,out->featuresLo))return failed();
    trace.stage=n48smutrace::Stage::FeaturesHigh;
    if(!query(PPSMC::GetRunningSmuFeaturesHigh,0,out->featuresHi))return failed();
    const uint8_t poison=(gDpThermalMonitorCount&1u)?0x5a:0xa5;
    trace.stage=n48smutrace::Stage::Poison;trace.poison=poison;
    if(!capture.owns())return failed();
    bar0_memset_vram(dev,capture.offset,uint32_t(poison)*0x01010101u,n48board::RawBytes);
    if(!smu_table_publish_cpu_writes(dev,[&]{return capture.owns();}))return failed();
    const volatile uint8_t*raw=dev.bar0+capture.offset;
    for(unsigned i=0;i<n48board::RawBytes;++i)if(raw[i]!=poison)return failed();
    trace.poisonVerified=1;trace.stage=n48smutrace::Stage::Export;
    uint32_t reply=0;
    if(!query(PPSMC::TransferTableSmu2Dram,kSMUTableMetrics,reply)||reply)return failed();
    trace.stage=n48smutrace::Stage::Copy;
    out->exportUs=probe_now_us()-trace.requestUs;
    __asm__ __volatile__("mfence" ::: "memory");
    for(unsigned i=0;i<n48board::RawBytes;++i)gDpThermalRaw[i]=raw[i];
    __asm__ __volatile__("mfence" ::: "memory");
    for(unsigned i=0;i<n48board::RawBytes;++i){
        if(gDpThermalRaw[i]!=raw[i])return failed();
        if(gDpThermalRaw[i]!=poison)out->changedEnd=i+1;
    }
    if(!capture.owns()||smu_traffic_serial()!=serial)return failed();
    for(unsigned i=0;i<n48board::ExternalBytes;++i)out->raw[i]=gDpThermalRaw[i];
    out->serialEnd=serial;out->copiedUs=probe_now_us();
    const auto bad=n48tmon::decode(*out);
    if(bad!=n48tmon::Refusal::None)return refuse(bad);   // answered and copied; only the layout is not the known one
    return true;
}
