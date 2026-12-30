#pragma once
#include "navi48_main_depth_pure.h"
#include "navi48_dp2_modes_pure.h"
#include "navi48_main_why_pure.h"
namespace n48hbr3 {
// The display model for one row of this display, at the clocks the card runs. The surface keeps the firmware's 64-pixel aligned pitch (the DML
// wrapper checks it); active width and raster timing are never rounded.
inline bool model(const Edid::DetailedTiming &t, uint32_t bpc, uint32_t disp, uint32_t dpp,
                  const n48dml_mem &mem, n48dml_out &out, n48dp2r::Image &img) {
    const bool high=needs(t.pixelClockKHz,bpc);
    if (t.interlaced || !t.hActive || t.hActive>4096 || !depthOk(bpc) || !disp || !dpp ||
        (high ? !clocks(disp,dpp) : t.pixelClockKHz>linkMax(H2,bpc))) return false;
    const n48dml_stream s{t.hActive,t.vActive,t.hTotal(),t.vTotal(),t.hSyncOffset,t.vSyncOffset,
                          t.hSyncWidth,t.pixelClockKHz,1,0,0,bpc,high?3u:2u};
    n48dml_clocks c{disp,{dpp,0},{0,0}};
    for(unsigned pass=0;pass<2;++pass) {
        if (n48dml_run_pitch(pitch(t.hActive),&s,1,&c,&mem,&out)!=N48DML_OK ||
            !out.dispclk_khz || out.dispclk_khz>disp || out.dcfclk_khz>750000u ||
            !n48dp2r::top_ok(out.stream[0],dpp)) return false;
        if (!pass && (!n48dp2r::image_from_model(out.stream[0],t,img,dpp) ||
                      !n48dp2r::image_matches(img,t))) return false;
        c.det_kb[0]=192;
    }
    return true;
}
// Before the clock floors are raised: does the EDID list a rate of the preferred size that could need HBR3 at 8 or at 10 bpc?
inline unsigned candidates(const uint8_t *e, uint32_t len) {
    Edid::DetailedTiming b{};
    if (!edidOk(e,len) || !Edid::preferredTiming(e,len,b)) return 0;
    unsigned n=aw3423dwf(e,len) ? 1 : 0;
    n48mainwhy::for_each_size_timing(e,len,b.hActive,b.vActive,true,[&](const Edid::DetailedTiming &t) {
        if (needs(t.pixelClockKHz,8) || needs(t.pixelClockKHz,10)) ++n;
    });
    return n;
}
// The table holds what HBR2 carries at 24 bits. Adds the monitor's own rates of the boot size above that, each planned by the model, and
// returns the ids of every row that needs HBR3 at the stream's depth (0 = none: nothing changes for this monitor).
template<class PlanFn>
inline uint32_t append(n48dp2r::Table &tb, uint32_t maxRows, const uint8_t *e, uint32_t len, uint32_t bpc, PlanFn plan) {
    if (!tb.n || tb.n>n48dp2r::kMaxModes || tb.m[0].id!=1u || !depthOk(bpc) || tb.m[0].t.pixelClockKHz>linkMax(H2,bpc)) return 0;
    for (unsigned i=0;i<tb.n;++i) if (tb.m[i].id!=i+1) return 0;
    const uint32_t w=tb.m[0].t.hActive, h=tb.m[0].t.vActive;
    auto add=[&](const Edid::DetailedTiming &t) {
        const uint32_t mhz=t.refreshMilliHz();
        if (tb.n>=n48dp2r::kMaxModes || tb.n>=maxRows || !needs(t.pixelClockKHz,bpc) || t.interlaced || t.hActive!=w || t.vActive!=h || mhz<23000u || mhz>500000u ||
            t.hBlank<=t.hSyncOffset+t.hSyncWidth || t.vBlank<=t.vSyncOffset+t.vSyncWidth) return;
        for (unsigned i=0;i<tb.n;++i) if (n48dp2r::same_raster(tb.m[i].t,t)) return;
        n48dp2r::Mode &m=tb.m[tb.n];
        m={}; m.id=tb.n+1; m.t=t; m.source=n48dp2r::kSrcDetailed;
        if (!plan(m.t,m.image) || !n48dp2r::image_matches(m.image,m.t)) { m={}; return; }
        ++tb.n;
    };
    n48mainwhy::for_each_size_timing(e,len,w,h,true,add);
    if (aw3423dwf(e,len)) add(aw157());
    uint32_t mask=0;
    for (unsigned i=0;i<tb.n && tb.m[i].id<=maxRows && tb.m[i].id<32u;++i) if (needs(tb.m[i].t.pixelClockKHz,bpc)) mask|=1u<<tb.m[i].id;
    return mask;
}
// Refuse a changed builder sequence. Hold the timing generator on while the
// stream is stopped and in idle. Do not ignore a timeout on the idle bit.
inline unsigned split(n48dp2r::Plan &p) {
    using ModeSet::Op;
    const auto r=n48dp2::regs(1);
    if (p.count<6 || p.count>n48dp2r::kMaxSteps) return 0;
    for(unsigned i=3;i+1<p.count;++i) {
        const auto &off=p.steps[i-3].op;
        auto &wait=p.steps[i-2].op;
        const auto &fifo=p.steps[i-1].op;
        const auto &delay=p.steps[i].op;
        if (off.op!=Op::Update || off.seg!=2 || off.dword!=r.kVidStream || off.mask!=1 || off.value) continue;
        if (wait.op!=Op::WaitClear || wait.seg!=2 || wait.dword!=r.kVidStream || wait.mask!=0x10000 ||
            fifo.op!=Op::Update || fifo.seg!=2 || fifo.dword!=r.kSteerFifo || fifo.mask!=2 || fifo.value!=2 ||
            delay.op!=Op::Delay || delay.arg!=60000) return 0;
        wait.optional=false;
        return i+1;
    }
    return 0;
}
// DCN401 dcn401_build_pipe_pix_clk_params, DisplayPort branch: the pixels the
// OTG hands the DIG per cycle, from DPREFCLK (strictly greater: 720000 stays 1).
constexpr uint32_t pixPerCycle(uint32_t pixKhz, uint32_t refKhz) {
    return !refKhz ? 0u : pixKhz > 4u*refKhz ? 8u : pixKhz > 2u*refKhz ? 4u : pixKhz > refKhz ? 2u : 1u;
}
// enc401_set_dig_input_mode (DIG_FIFO_OUTPUT_PIXEL_PER_CYCLE) and
// enc401_stream_encoder_dp_unblank (DP_VID_N_INTERVAL) use the same code.
constexpr uint32_t ppcCode(uint32_t ppc) { return ppc==2u ? 1u : ppc==4u ? 2u : ppc==8u ? 3u : 0u; }
constexpr uint32_t FifoPpcMask = 0x300u, FifoLevelMask = 0x7cu, FifoErrorMask = 0x30000000u;
constexpr uint32_t NIntervalMask = 0xc000u, MnGen = 0x100u;
// 17 Dec Linux capture, same card, cable and monitor: at 157 Hz amdgpu reads
// DIG1_DIG_FIFO_CTRL0 0x11d (2 pixels/cycle, no error) and DP1_DP_VID_TIMING
// 0x4100; at 60/100 Hz 0x1d and 0x100. The 2A76BCDD trial left 0x2000001d
// (1 pixel/cycle, error 2) and the monitor reported no signal.
// For a crossing plan (either direction, the way back included): the
// builder's two "read start level" updates also set the DIG input mode, so it
// is in place before each FIFO reset and enable; the interval is set between
// M and the re-enable of M/N generation, as Linux does. Both fields are
// written in every crossing plan, so leaving 157 Hz clears them. Only 1 or 2
// pixels per cycle are handled here; anything else, or a builder sequence of
// another shape, refuses the plan (nothing written).
inline bool pixelMode(n48dp2r::Plan &p, uint32_t refKhz, uint32_t dig = 1u) {
    using ModeSet::Op;
    const uint32_t ppc=pixPerCycle(p.pix_khz,refKhz);
    if (ppc!=1u && ppc!=2u) return false;
    const uint32_t code=ppcCode(ppc);
    const auto r=n48dp2::regs(dig);
    unsigned levels=0, gens=0, at=0;
    for (unsigned i=0;i<p.count;++i) {
        const auto &s=p.steps[i].op;
        const bool upd=s.op==Op::Update && s.seg==2u;
        if (upd && s.dword==r.kFifo0) {
            if (s.mask==FifoLevelMask) ++levels;
            else if (s.mask&FifoPpcMask) return false;
        }
        if (s.seg==2u && s.dword==r.kVidTiming && (s.op==Op::Write || (s.mask&NIntervalMask))) return false;
        if (upd && s.dword==r.kVidTiming && s.mask==MnGen && s.value==MnGen) { ++gens; at=i; }
    }
    if (levels!=2u || gens!=1u || p.count>=n48dp2r::kMaxSteps) return false;
    for (unsigned i=0;i<p.count;++i) {
        auto &s=p.steps[i].op;
        if (s.op==Op::Update && s.seg==2u && s.dword==r.kFifo0 && s.mask==FifoLevelMask) {
            s.mask|=FifoPpcMask; s.value=(s.value&FifoLevelMask)|(code<<8);
            s.what=code ? "dig fifo start level 7, 2 pixels/cycle" : "dig fifo start level 7, 1 pixel/cycle";
        }
    }
    for (unsigned i=p.count;i>at;--i) p.steps[i]=p.steps[i-1];
    p.steps[at]={ ModeSet::Step{ Op::Update, 2, false, r.kVidTiming, NIntervalMask, code<<14, 0,
                                 code ? "dp vid n interval 1 (2 pixels/cycle)" : "dp vid n interval 0" }, 0u };
    ++p.count;
    return true;
}
} // namespace n48hbr3
