// HDR10 on the 4K of the second DisplayPort port at 120 / 144 / 160 Hz (the DSC pair engine), d25. Host test, no hardware.
//   1. the VSC SDP's depth is understood on a DSC stream (log of 21 Dec 2026: "no VSC SDP: the stream's depth is not understood" at 160 Hz = pale colours);
//   2. the packet layer, moved to connector 2, touches connector 2 only and leaves the DSC PPS (GSP11) and the master enable alone;
//   3. a 60 Hz stream with the packet on fails the engine's 60 Hz profile (why the 160 Hz round never started with HDR on), and passes with it off;
//   4. the sources: every engine operation turns the second display's packet off too, and the boot round shortens both holds.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include "../../dcn41/dcn41_dp_hdr.c"
#include "../../dcn41/dcn41_dp_profile60.h"
#include "navi48_main_depth_pure.h"
#include "Navi48DpHdr.h"
static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
constexpr uint32_t kDelta = 0x124u;   // connector 1 -> 2
static std::map<uint32_t, uint32_t> reg;
static unsigned foreignWrites = 0;
static bool ior(void *, uint32_t a, uint32_t *v) { *v = reg[a + kDelta]; return true; }
static bool iow(void *, uint32_t a, uint32_t v) {
    a += kDelta;
    if (a < 0x2190u + kDelta - 0x10u || a > 0x2290u + kDelta) ++foreignWrites;
    reg[a] = v; return true;
}
static bool iowait(void *, uint32_t) { return true; }
static std::string slurp(const char *p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
int main() {
    using namespace n48maindepth;
    // 1. dcn41_dp_stream writes PIXEL_ENCODING_TYPE 1, component depth 2, MISC0 0x40
    CHECK(vsc_bpc(0x00000201u, 0x40000000u) == 10u);
    CHECK(vsc_bpc(0x00000101u, 0x20000000u) == 8u);
    CHECK(vsc_bpc(0x00000200u, 0x40000000u) == 10u && vsc_bpc(0x00000100u, 0x20000000u) == 8u && vsc_bpc(0x00000300u, 0x60000000u) == 12u);
    CHECK(vsc_bpc(0x00000201u, 0x20000000u) == kUnknown);                                          // MISC0 names another depth
    CHECK(vsc_bpc(0x00010201u, 0x40000000u) == kUnknown && vsc_bpc(0x00000211u, 0x40000000u) == kUnknown);   // DSC 4:2:2 / 4:2:0, not RGB
    CHECK(vsc_bpc(0x00000001u, 0x00000000u) == kUnknown);                                          // 6 bpc: never named
    CHECK(vsc_bpc(0xffffffffu, 0x40000000u) == kUnknown && vsc_bpc(0x201u, 0xffffffffu) == kUnknown);
    CHECK(stream_bpc(0x00000201u, 0x40000000u) == kUnknown);                                       // the bandwidth rule is unchanged

    // 2. a live DSC stream on connector 2: video on, GSP11 (PPS) on, master on
    const uint32_t sec = regDP1_DP_SEC_CNTL + kDelta, g11 = regDP1_DP_GSP11_CNTL + kDelta, misc = regDP1_DP_MSA_MISC + kDelta;
    const uint32_t master = DP1_DP_SEC_CNTL__DP_SEC_STREAM_ENABLE_MASK, pps = DP1_DP_GSP11_CNTL__DP_SEC_GSP11_ENABLE_MASK;
    reg[regDP1_DP_VID_STREAM_CNTL + kDelta] = DP1_DP_VID_STREAM_CNTL__DP_VID_STREAM_ENABLE_MASK;
    reg[regVPG1_VPG_MEM_PWR + kDelta] = VPG1_VPG_MEM_PWR__VPG_GSP_MEM_LIGHT_SLEEP_DIS_MASK;
    reg[sec] = master; reg[g11] = pps; reg[misc] = 0;
    const dcn41_dp_hdr_io io { nullptr, ior, iow, iowait };
    uint8_t sdp[n48dphdr::SdpBytes], vsc[n48dphdr::SdpBytes];
    n48dphdr::Meta m {}; m.maxLum = 486; n48dphdr::build(m, sdp); n48dphdr::build_vsc(vsc, vsc_bpc(0x201u, 0x40000000u));
    CHECK(vsc[1] == 0x07 && vsc[4 + 16] == 0x06 && vsc[4 + 17] == 0x02);                           // RGB BT.2020, full range, 10 bpc
    CHECK(dcn41_dp_hdr_on(&io, sdp, vsc) == 0);
    dcn41_dp_hdr_state st {};
    CHECK(dcn41_dp_hdr_read(&io, &st) == 0 && st.packet_on && st.vsc_on && (reg[misc] & 0x40u));
    CHECK(reg[g11] == pps && (reg[sec] & master));
    CHECK(dcn41_dp_hdr_off(&io) == 0);
    CHECK(reg[sec] == master && reg[g11] == pps && reg[misc] == 0u);                              // exactly the DSC stream of before
    CHECK(reg.count(regDP1_DP_SEC_CNTL) == 0u && foreignWrites == 0u);

    // 3. the engine's 60 Hz profile
    dcn41_dp_profile60 p {};
    p.value[DCN41_DP_P60_CONFIG] = 3u;
    p.value[DCN41_DP_P60_LINK_CNTL] = DP1_DP_LINK_CNTL__DP_LINK_TRAINING_COMPLETE_MASK;
    p.value[DCN41_DP_P60_PIXEL_FORMAT] = 0x200u;
    p.value[DCN41_DP_P60_VID_STREAM_CNTL] = DP1_DP_VID_STREAM_CNTL__DP_VID_STREAM_ENABLE_MASK | DP1_DP_VID_STREAM_CNTL__DP_VID_STREAM_STATUS_MASK;
    p.value[DCN41_DP_P60_VID_TIMING] = DP1_DP_VID_TIMING__DP_VID_M_N_GEN_EN_MASK;
    p.value[DCN41_DP_P60_LINK_FRAMING_CNTL] = 0x2000u | DP1_DP_LINK_FRAMING_CNTL__DP_VID_ENHANCED_FRAME_MODE_MASK;
    p.value[DCN41_DP_P60_MSA_TIMING_PARAM1] = (4000u << DP1_DP_MSA_TIMING_PARAM1__DP_MSA_HTOTAL__SHIFT) | (2222u << DP1_DP_MSA_TIMING_PARAM1__DP_MSA_VTOTAL__SHIFT);
    p.value[DCN41_DP_P60_MSA_TIMING_PARAM4] = (3840u << DP1_DP_MSA_TIMING_PARAM4__DP_MSA_HWIDTH__SHIFT) | (2160u << DP1_DP_MSA_TIMING_PARAM4__DP_MSA_VHEIGHT__SHIFT);
    p.value[DCN41_DP_P60_FIFO_CTRL0] = DIG1_DIG_FIFO_CTRL0__DIG_FIFO_READ_START_LEVEL_MASK;
    p.value[DCN41_DP_P60_VID_M] = 533250u; p.value[DCN41_DP_P60_VID_N] = 540000u;
    CHECK(dcn41_dp_profile60_check(&p));
    p.value[DCN41_DP_P60_SEC_CNTL] = master | DP1_DP_SEC_CNTL__DP_SEC_GSP3_ENABLE_MASK;             // HDR on: refused (pre 10)
    CHECK(!dcn41_dp_profile60_check(&p));
    p.value[DCN41_DP_P60_SEC_CNTL] = 0u;
    CHECK(dcn41_dp_profile60_check(&p));

    // 4. sources
    const std::string hdr = slurp("src/dcn/navi48_dp_hdr.inc"), hdr2 = slurp("src/dcn/navi48_dp2_hdr.inc"), want = slurp("src/dcn/navi48_dp_want_runtime.inc");
    const size_t fn = hdr.find("void dpHdrSuspend(const char *why, bool mayStart = false) {"), p0 = hdr.find("vrrSuspendPipe(0u, why);", fn), p1 = hdr.find("if (dp2EngineTarget()) vrrSuspendPipe(1u, why, mayStart);", fn),
                 early = hdr.find("return;", fn);
    CHECK(fn != std::string::npos && p0 != std::string::npos && p1 != std::string::npos && p0 < p1 && p1 < early);   // before any early return: also while the main display is SDR
    CHECK(hdr2.find("n48maindepth::vsc_bpc(fmt, col)") != std::string::npos && hdr2.find("stream_bpc(") == std::string::npos);
    const size_t boot = want.find("static void dpBootRun("), end = want.find("static void dpBootTick(", boot), h1 = want.find("gVrrP[1].holdUntilNs,back", boot);
    CHECK(boot != std::string::npos && h1 != std::string::npos && h1 < end);
    if (bad) { printf("%d check(s) failed\n", bad); return 1; }
    printf("hdr2_dsc_test: ok\n"); return 0;
}
