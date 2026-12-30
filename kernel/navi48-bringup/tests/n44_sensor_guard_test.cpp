// RX 9060 XT TABLE5 sensor transport: pause during main-rate changes, use the
// Navi 44 p-state guard before the SMU transfer, and log concrete failures.
#include "source_text.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static std::string slurp(const std::string &p) {
    std::ifstream f(p); std::stringstream b; b << f.rdbuf(); return b.str();
}

int main(int argc, char **argv) {
    if (argc < 2) { std::printf("FAIL no source directory argument\n"); return 1; }
    const std::string src = argv[1];
    const std::string vcn = slurp(src + "/amd/vcn_runtime.cpp");
    const std::string dal = slurp(src + "/amd/smu_dal.cpp");
    const std::string live = slurp(src + "/amd/kernel_live_telemetry.inc");
    const std::string tlm = slurp(src + "/amd/smu_live_telemetry.h");
    const std::string sensors = slurp(src + "/Navi48BringupSensors.inc");
    const std::string smu = slurp(src + "/amd/smu_v14_0.cpp");
    const std::string api = slurp(src + "/amd/smu_live_telemetry_api.h");
    const std::string rt = slurp(src + "/amd/vcn_runtime.h");
    const std::string dcn = slurp(src + "/amd/vcn_runtime_dcn.inc");
    const std::string ring = slurp(src + "/amd/vcn_ring.cpp");
    const std::string ringh = slurp(src + "/amd/vcn_ring.h");
    const std::string be = slurp(src + "/amd/vcn_service_backend.inc");
    const std::string rt45 = slurp(src + "/amd/vcn_runtime45.cpp");
    const std::string rt46 = slurp(src + "/amd/vcn_runtime46_backend.inc");
    const std::string stage = slurp(src + "/amd/vcn_stage.cpp");
    const size_t np = std::string::npos;
    auto at = [&](const std::string &s, const char *t, size_t from = 0) { return s.find(t, from); };
    auto count = [&](const std::string &s, const char *t) {
        unsigned n = 0;
        for (size_t i = at(s, t); i != np; i = at(s, t, i + 1)) ++n;
        return n;
    };

    CHECK(!vcn.empty() && !dal.empty() && !live.empty() && !tlm.empty() && !sensors.empty());
    CHECK(!smu.empty() && !api.empty() && !rt.empty());
    CHECK(!dcn.empty() && !ring.empty() && !ringh.empty() && !be.empty() && !rt45.empty() && !rt46.empty() && !stage.empty());

    // Refresh-rate changes are a pause, not a failure: check before and after
    // taking the VCN turn and before the TABLE5 transaction.
    const size_t sample = at(vcn, "void sampleN44Sensors(");
    const size_t sampleEnd = at(vcn, "\n}\n", sample);
    const std::string sampleBody = sample == np || sampleEnd == np ? std::string() : vcn.substr(sample, sampleEnd - sample);
    const size_t rate1 = at(sampleBody, "n48dcn::mainRateBusy()");
    const size_t turn = at(sampleBody, "if (!enter())");
    const size_t rate2 = at(sampleBody, "n48dcn::mainRateBusy()", rate1 == np ? 0 : rate1 + 1);
    CHECK(sample != np && rate1 != np && turn != np && rate1 < turn);
    CHECK(rate2 != np && turn < rate2 && at(sampleBody, "amdgpu::dal_n44_sensors(", rate2) != np);
    CHECK(sampleBody.find("n44_sensor_log") != np);

    const size_t dalFn = at(dal, "void dal_n44_sensors(");
    const size_t dalEnd = at(dal, "\n}\n", dalFn);
    const std::string dalBody = dalFn == np || dalEnd == np ? std::string() : dal.substr(dalFn, dalEnd - dalFn);
    const size_t dalRate = at(dalBody, "n48dcn::mainRateBusy()");
    const size_t dalLock = at(dalBody, "SmuTrySeq sequence;");
    const size_t dalCall = at(dalBody, "smu_n44_sensors_locked(");
    CHECK(dalRate != np && dalLock != np && dalRate < dalLock && dalCall != np);
    CHECK(dalBody.find("n44_sensor_log") != np);

    const size_t locked = at(live, "void smu_n44_sensors_locked(");
    const size_t lockedEnd = at(live, "\n}\n", locked);
    const std::string lockedBody = locked == np || lockedEnd == np ? std::string() : live.substr(locked, lockedEnd - locked);
    const size_t liveRate = at(lockedBody, "n48dcn::mainRateBusy()");
    const size_t capture = at(lockedBody, "n48live::capture(");
    CHECK(liveRate != np && capture != np && liveRate < capture);
    CHECK(lockedBody.find("ownsWhy") != np);
    CHECK(lockedBody.find("n44_sensor_log") != np);

    // Navi 44 TABLE5 transfer: vcnrtPstateBegin before the mailbox write and
    // a paired vcnrtPstateEnd in the RAII destructor.
    const size_t transfer = at(live, "bool transfer(uint64_t end,Navi48LiveTelemetry&r)");
    const size_t transferEnd = at(live, "\n    }\n", transfer);
    const std::string transferBody = transfer == np || transferEnd == np ? std::string() : live.substr(transfer, transferEnd - transfer);
    const size_t guardUse = at(transferBody, "LiveMetricsPstateGuard pstate(binding.n44TableSerial != 0u)");
    const size_t mailboxWrite = at(transferBody, "WREG32(dev,n48dal::kPpsmcMsg,PPSMC::TransferTableSmu2Dram)");
    CHECK(guardUse != np && mailboxWrite != np && guardUse < mailboxWrite);
    CHECK(count(live, "n48dcn::vcnrtPstateBegin()") == 1u);
    CHECK(count(live, "n48dcn::vcnrtPstateEnd(token)") == 1u);
    CHECK(live.find("~LiveMetricsPstateGuard()") != np);
    CHECK(transferBody.find("lastWhy") != np);

    // Failures that reach the driver log keep the sticky fault, never clear it,
    // and still quarantine an uncertain TABLE5 transfer with no automatic retry.
    CHECK(live.find("__atomic_store_n(&gLiveMetricsFault,1u,__ATOMIC_RELEASE)") != np);
    CHECK(live.find("__atomic_store_n(&gLiveMetricsFault,0u") == np);
    CHECK(smu.find("__atomic_store_n(&gLiveMetricsFault,0u") == np);
    CHECK(tlm.find("if(!io.transfer(end,r)){fail(N48LiveTransport,true);return;}") != np);
    CHECK(tlm.find("if(uncertain && r.attempted)io.quarantine();") != np);
    CHECK(sensors.find("N48LOG(\"sensors: Navi48,N44Sensors = %s\", status)") != np);
    CHECK(api.find("void n44_sensor_log(") != np);
    CHECK(rt.find("bool mainRateBusy();") != np);
    CHECK(live.find("smu_other_owner_why") != np);

    // 75 Hz: the VCN ring start itself needs the p-state allow guard, before
    // the firmware test, with the guard released before any failure stop.
    CHECK(ringh.find("pstateBegin") != np && ringh.find("pstateEnd") != np);
    const size_t pbegin = at(ring, "pstate.begin()");
    const size_t prelease = at(ring, "pstate.release()");
    const size_t stopAt = at(ring, "// Evidence, then vcn_v5_0_0_stop");
    CHECK(pbegin != np && prelease != np && pbegin < prelease);
    CHECK(stopAt == np || prelease < stopAt);

    // CREATE and ringRestart wire the guard; stop() and the boot stage do not.
    CHECK(count(be, "ringIO(b,true)") == 2u);
    CHECK(count(be, "auto io=ringIO(b);") == 1u);
    CHECK(be.find("if(pstateGuard){io.pstateBegin=pstateBegin;io.pstateEnd=pstateEnd;}") != np);
    CHECK(rt45.find("io.pstateBegin=pstateBegin;io.pstateEnd=pstateEnd;") != np);
    CHECK(rt46.find("io.pstateBegin=pstateBegin;io.pstateEnd=pstateEnd;") != np);
    CHECK(stage.find("pstateBegin") == np && stage.find("vcnrtPstate") == np);

    // A failed ring start records the p-state state (blank/watermark, force,
    // register values, refusals) alongside the existing failure evidence.
    const size_t failedLog = at(be, "\"ring start FAILED at CREATE");
    CHECK(failedLog != np);
    CHECK(at(be, "n48dcn::vcnrtPstateBrief(ps", failedLog) != np);
    CHECK(at(be, "p-state %s", failedLog) != np);
    CHECK(rt.find("void vcnrtPstateBrief(char *out,size_t n);") != np);
    CHECK(dcn.find("void vcnrtPstateBrief(char*out,size_t n)") != np);

    std::printf("n44_sensor_guard_test: %d checks, %d failed\n", checks, bad);
    return bad ? 1 : 0;
}
