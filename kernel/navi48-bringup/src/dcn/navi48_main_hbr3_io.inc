// Included in n48dcn, after the common rate executor and main display state.
// No global connector swap. All paths run under gMainBusy + the DP/AUX owner.
// The DMUB lock is separate. Nothing borrows a 4K session or an idle display.
namespace hbr3io {
using namespace dp2e;
constexpr auto B=n48dp2::regs(1);
static_assert(B.kAuxDelta==0 && B.conn==1,"native AUX1");
inline bool field(uint32_t reg,uint32_t mask,uint32_t value) {
    const uint32_t v=rd(reg);
    return v!=UINT32_MAX && (v&mask)==value;
}
// The checks below return a bit per failed condition (0 = pass). The boolean
// forms are exactly the old conditions; the bits only feed the preflight log.
inline uint32_t directBits() {
    if (!gDcn.dev || !gDcn.armed) return 1u;
    uint32_t b=0;
    if (amdgpu::gPortsIrregular) b|=2u;
    if (amdgpu::gPortSwap.on) b|=4u;
    if (__atomic_load_n(&gMainS3Hold,__ATOMIC_ACQUIRE)) b|=8u;
    if (__atomic_load_n(&gMainClosing,__ATOMIC_ACQUIRE)) b|=0x10u;
    if (slot_up()) b|=0x20u;
    if (dpSecondPipe1()) b|=0x40u;
    if (dp4kActive()) b|=0x80u;
    if (!field(abs2(n48port::kHpdY),UINT32_MAX,0x100u)) b|=0x100u;
    if (!field(abs2(B.kHpdStatus),2,2)) b|=0x200u;
    return b;
}
inline bool direct() { return directBits()==0u; }
inline uint32_t steadyBits() {
    if (const uint32_t d=directBits()) return 1u|(d<<20);
    uint32_t b=0;
    if (!gFclkIO.hbr3Trial) b|=2u;
    if (!gFclkIO.token) b|=4u;
    if (gFclkSeq.receipt().result!=n48fclk::Result::Held) b|=8u;
    if (b) return b;
    const n48shared::Registers regs{nullptr,gDcn.seg[1],gDcn.dev->rmmioSize/4,mRegOwned,mRegRead,nullptr};
    n48shared::Snapshot s{};
    const auto &h=gFclkSeq.receipt().after;
    if (!regs.snapshot(s)) return 0x10u;
    if (!s.clock.ok) b|=0x20u;
    if (!s.clock.dentAgree) b|=0x40u;
    if (!s.clock.chgDone) b|=0x80u;
    if (!n48hbr3::clocks(s.clock.dispKhz,s.clock.dppKhz)) b|=0x100u;
    if (s.clock.dispKhz!=gMain.dispKhz) b|=0x200u;
    if (s.clock.dppKhz!=gMain.dppKhz) b|=0x400u;
    if (s.clock.vcoKhz!=h.vcoKhz) b|=0x800u;
    if (s.dcfKHz!=h.dcfKhz) b|=0x1000u;
    if (s.dtbKHz!=h.dtbKhz) b|=0x2000u;
    if (s.dprefKHz!=h.dprefKhz) b|=0x4000u;
    if (s.enabledMask!=1) b|=0x8000u;
    if (s.dto[0]!=h.dto[0]) b|=0x10000u;
    if (!field(abs1(kDto0Modulo),UINT32_MAX,720000000u)) b|=0x20000u;
    if (b) N48LOG("main HBR3: steady: disp %u dpp %u (boot %u/%u) vco %u/%u dcf %u/%u dtb %u/%u dpref %u/%u mask %u dto 0x%x/0x%x",
                  s.clock.dispKhz,s.clock.dppKhz,gMain.dispKhz,gMain.dppKhz,s.clock.vcoKhz,h.vcoKhz,s.dcfKHz,h.dcfKhz,
                  s.dtbKHz,h.dtbKhz,s.dprefKHz,h.dprefKhz,s.enabledMask,s.dto[0],h.dto[0]);
    return b;
}
inline bool steady() { return steadyBits()==0u; }
bool auxRead(void *,uint32_t off,uint32_t *v) {
    *v=rd(abs2(off)); return *v!=UINT32_MAX;
}
bool auxWrite(void *p,uint32_t off,uint32_t v) {
    return wr(*static_cast<Ctx *>(p),abs2(off),v);
}
struct Job {
    Ctx c{};
    Navi48Dp2Report ioReport{},undo{};
    n48hbr3::Sink sink{};
    n48hbr3::LinkTrace up{},down{};
    unsigned cut=0,backCut=0;
    // The routing open() verified, captured before the first write. Linux
    // (link_set_dpms_off/on) undoes and redoes it around a transmitter
    // DISABLE/ENABLE (reset/setup_dio_stream_encoder, enable_symclk_se);
    // 15 Dec live trial: after ENABLE the DIG FIFO reset never completed and
    // the stream status never rose, in both directions.
    struct Routing { uint32_t symclk=0,mapper=0,feCntl=0,beCntl=0,beClk=0,feClk=0,feEn=0,config=0; bool ok=false; } snap{};
    Routing readRouting() {
        Routing r{};
        r.symclk=rd(abs1(B.kSymclk)); r.mapper=rd(abs2(B.kMapper)); r.feCntl=rd(abs2(B.kFeCntl));
        r.beCntl=rd(abs2(B.kBeCntl)); r.beClk=rd(abs2(B.kBeClk)); r.feClk=rd(abs2(B.kFeClk));
        r.feEn=rd(abs2(B.kFeEn)); r.config=rd(abs2(B.kConfig));
        r.ok=r.symclk!=UINT32_MAX && r.mapper!=UINT32_MAX && r.feCntl!=UINT32_MAX && r.beCntl!=UINT32_MAX &&
             r.beClk!=UINT32_MAX && r.feClk!=UINT32_MAX && r.feEn!=UINT32_MAX && r.config!=UINT32_MAX;
        return r;
    }
    void logRouting(const char *when) {
        const Routing r=readRouting();
        N48LOG("main HBR3: routing %s: symclk 0x%08x mapper 0x%08x feCntl 0x%08x beCntl 0x%08x beClk 0x%08x feClk 0x%08x feEn 0x%08x config 0x%08x beEn 0x%08x digfifo 0x%08x stream 0x%08x physymB 0x%08x",
               when,r.symclk,r.mapper,r.feCntl,r.beCntl,r.beClk,r.feClk,r.feEn,r.config,rd(abs2(B.kBeEn)),rd(abs2(B.kFifo0)),
               rd(abs2(B.kVidStream)),rd(abs2(0x0053u)));   // PHYBSYMCLK_CLOCK_CNTL (navi48_dispread.h), read only
    }
    // The fields Linux changes at the DPREFCLK threshold (DIG input mode, M/N
    // interval), decoded, with the sink's status (DPCD 200h..205h; 205h bit 0 =
    // receive port 0 synchronized). Read only. An AUX failure is logged, not fatal.
    void logPixel(const char *when) {
        const uint32_t f0=rd(abs2(B.kFifo0)), f1=rd(abs2(B.kFifo0+1u)), vt=rd(abs2(B.kVidTiming)), vs=rd(abs2(B.kVidStream));
        uint8_t s[6]{};
        const bool got=read(0x200,s,6);
        N48LOG("main HBR3: pixel path %s: DIG_FIFO_CTRL0 0x%08x (level %u, input code %u, error %u, enable %u) FIFO_CTRL1 0x%08x VID_TIMING 0x%08x (N interval %u, M/N gen %u) stream 0x%08x; DPCD 200h %s %02x %02x %02x %02x %02x %02x",
               when,f0,(f0>>2)&0x1fu,(f0>>8)&3u,(f0>>28)&3u,f0&1u,f1,vt,(vt>>14)&3u,(vt>>8)&1u,vs,got?"=":"unread",s[0],s[1],s[2],s[3],s[4],s[5]);
    }
    // Put back exactly the fields open() verified (symclk FE on + source, FE->link
    // mapper, FE source OTG, BE hot-plug + FE select, BE/FE mode + clock, FE enable).
    // Each update reads back; values equal to the live ones write nothing new.
    bool reroute(const char *when) {
        if (!snap.ok) return false;
        const bool ok=upd(c,abs1(B.kSymclk),0x710u,snap.symclk&0x710u) &&
            upd(c,abs2(B.kMapper),7u,snap.mapper&7u) &&
            upd(c,abs2(B.kFeCntl),7u,snap.feCntl&7u) &&
            upd(c,abs2(B.kBeCntl),0x70007f00u,snap.beCntl&0x70007f00u) &&
            upd(c,abs2(B.kBeClk),0x17u,snap.beClk&0x17u) &&
            upd(c,abs2(B.kFeClk),0x17u,snap.feClk&0x17u) &&
            upd(c,abs2(B.kFeEn),1u,snap.feEn&1u);
        logRouting(when);
        return ok;
    }
    bool healthy() {
        return alive(c) && !c.link.aux.poisoned && direct() && mainRateBusy() &&
               __atomic_load_n(&gDpLtBusy,__ATOMIC_ACQUIRE) &&
               __atomic_load_n(&gDmBusy,__ATOMIC_ACQUIRE);
    }
    uint32_t healthBits() {
        uint32_t b=0;
        if (c.faulted) b|=1u;
        if (us_now()>=c.deadline) b|=2u;
        if (!gDcn.dev || !__atomic_load_n(&gDcn.armed,__ATOMIC_ACQUIRE)) b|=4u;
        if (c.link.aux.poisoned) b|=8u;
        if (const uint32_t d=directBits()) b|=0x10u|(d<<20);
        if (!mainRateBusy()) b|=0x20u;
        if (!__atomic_load_n(&gDpLtBusy,__ATOMIC_ACQUIRE)) b|=0x40u;
        if (!__atomic_load_n(&gDmBusy,__ATOMIC_ACQUIRE)) b|=0x80u;
        return b;
    }
    bool idle() { return field(abs2(B.kVidStream),0x10001,0); }
    bool pause(unsigned us) { pause_us(us);return healthy(); }
    bool read(uint32_t a,uint8_t *buf,unsigned n) {
        return healthy() && dpcd_read(c,a,buf,n);
    }
    bool writeByte(uint32_t a,uint8_t b) {
        return healthy() && dpcd_write(c,a,b);
    }
    bool set(uint32_t a,uint8_t b) {
        return healthy() && dpcd_set(c,a,b);
    }
    bool write(uint32_t a,const uint8_t *buf,unsigned n) {
        if (!healthy() || !((a==0x102 && n==5) || (a==0x103 && n==4))) return false;
        uint8_t data[5]{};
        memcpy(data,buf,n);
        const auto rc=dcn41_aux1_transfer(&c.link.aux_io,&c.link.aux,true,true,a,data,n);
        return rc==DCN41_AUX_OK || stop(c,N48DP2_AUX,120u+(uint32_t)rc,0x80000000u|a);
    }
    bool command(uint32_t link,unsigned action,n48hbr3::Drive d={}) {
        dcn41_dmub_cmd cmd{};
        return healthy() && c.r->commands<n48hbr3::PairBudget &&
               n48hbr3::packet(cmd,link,action,d) && send(c,cmd,710+action);
    }
    bool disable(uint32_t link) {
        const bool ok=idle() && command(link,0) && wait_field(c,abs2(B.kBeEn),1,0,100,100,722);
        logRouting("after DISABLE");
        return ok;
    }
    bool enable(uint32_t link) {
        return idle() && reroute("before ENABLE") && upd(c,abs2(B.kScram),0x10,0x10) &&
               command(link,1) && wait_field(c,abs2(B.kBeEn),1,1,100,100,723) &&
               (field(abs1(B.kSymclk),1,1) || upd(c,abs1(B.kSymclk),1,1)) &&
               reroute("after ENABLE") &&
               field(abs2(B.kConfig),3,3) && field(abs2(B.kMapper),7,1);
    }
    bool lanes(uint32_t link,n48hbr3::Drive d) {
        for (unsigned lane=0;lane<4;++lane) if (!command(link,11,d)) return false;
        return true;
    }
    bool pattern(unsigned tps) {
        auto sel=n48dp2::pattern_sel(tps);
        return (tps==1 || tps==4) && idle() && wr(c,abs2(B.kPatternSel),sel) &&
               upd(c,abs2(B.kLinkCntl),0x10,0) && upd(c,abs2(B.kDphyCntl),0x10000,0) &&
               upd(c,abs2(B.kPrbs),1,0);
    }
    bool video() {
        return idle() && wr(c,abs2(B.kDphyInternal),0) &&
               upd(c,abs2(B.kFraming),0x1103ffff,0x10002000) &&
               upd(c,abs2(B.kScram),0x3ff00,0x1ff00) &&
               upd(c,abs2(B.kLinkCntl),0x10,0x10) &&
               upd(c,abs2(B.kDphyCntl),0x10000,0) && upd(c,abs2(B.kPrbs),1,0);
    }
    uint32_t routeBits() {
        if (!steady()) return 1u;
        uint32_t b=0;
        if (!field(abs2(B.kMapper),7,1)) b|=2u;
        if (!field(abs2(B.kFeCntl),7,0)) b|=4u;
        if (!field(abs2(B.kBeCntl),0x70007f00,0x10000200)) b|=8u;
        if (!field(abs2(B.kFeEn),1,1)) b|=0x10u;
        if (!field(abs2(B.kBeEn),1,1)) b|=0x20u;
        if (!field(abs2(B.kConfig),3,3)) b|=0x40u;
        if (!field(abs2(B.kDdcMask),n48dp2::kPadAuxMode,n48dp2::kPadAuxMode)) b|=0x80u;
        if (!field(abs2(n48dp2::kAuxCtrl5),B.kPadI2cBit,0)) b|=0x100u;
        if (!field(abs2(B.kAuxControl),0x00700101,0x00100101)) b|=0x200u;
        if (n48maindepth::stream_bpc(rd(abs2(B.kPixelFormat)),rd(abs2(B.kMsaColorimetry)))!=gMain.hbr3Bpc) b|=0x400u;
        return b;
    }
    bool route() { return routeBits()==0u; }
    // Linux hw_ddc.c, GPIO_DDC_CONFIG_TYPE_MODE_AUX, and this driver's stage_pad /
    // DP120 route_ready: a pad already in AUX mode may still carry DDC_PADn_I2CMODE
    // (live 15 Dec: AUX_CTRL_5 0x0001f2aa, every pad's I2C bit set). Clear this
    // connector's bit, read back, before the first AUX transfer. A pad not in AUX
    // mode is still refused (route bit 0x80).
    bool padReady() {
        const uint32_t a=abs2(n48dp2::kAuxCtrl5);
        const uint32_t mask=rd(abs2(B.kDdcMask)), ctl=rd(a);
        if (mask==UINT32_MAX || ctl==UINT32_MAX || !(mask&n48dp2::kPadAuxMode)) return true;   // route() refuses it
        if (!(ctl&B.kPadI2cBit)) return true;
        if (!upd(c,a,B.kPadI2cBit,0u)) return false;
        N48LOG("main HBR3: AUX pad 1: DDC_PAD1_I2CMODE 1 -> 0 (AUX_CTRL_5 0x%08x -> 0x%08x)",ctl,rd(a));
        return true;
    }
    void logRoute() {
        N48LOG("main HBR3: route regs mapper 0x%08x fe 0x%08x be 0x%08x feEn 0x%08x beEn 0x%08x config 0x%08x ddc 0x%08x auxc5 0x%08x aux 0x%08x fmt 0x%08x col 0x%08x",
               rd(abs2(B.kMapper)),rd(abs2(B.kFeCntl)),rd(abs2(B.kBeCntl)),rd(abs2(B.kFeEn)),rd(abs2(B.kBeEn)),rd(abs2(B.kConfig)),
               rd(abs2(B.kDdcMask)),rd(abs2(n48dp2::kAuxCtrl5)),rd(abs2(B.kAuxControl)),rd(abs2(B.kPixelFormat)),rd(abs2(B.kMsaColorimetry)));
    }
    bool open(uint32_t from,n48dp2r::Plan &p,n48dp2r::Plan &back,uint64_t until,bool relink=false) {
        c.r=&ioReport; c.start=us_now(); c.deadline=until;
        c.link.aux_io={&c,hbr3io::auxRead,hbr3io::auxWrite,auxGuard,auxDelay};
        // Each refusal below is the one it always was; it now says which check
        // refused (reason 731..754, value = the failed bits) before anything is written.
        auto no=[&](uint32_t why,uint32_t v){
            if (!ioReport.reason) { ioReport.rc=N48DP2_STATE; ioReport.reason=why; ioReport.value=v; }
            N48LOG("main HBR3: preflight check %u failed, value 0x%08x",why,v);
            return false;
        };
        cut=n48hbr3::split(p); backCut=n48hbr3::split(back);
        if (!cut || !backCut) return no(731,(cut<<16)|backCut);
        if (!healthy()) return no(732,healthBits());
        if (!padReady()) return no(738,c.r->reason);
        if (const uint32_t b=routeBits()) {
            if (b==1u) return no(733,steadyBits());
            logRoute(); return no(734,b);
        }
        snap=readRouting();
        if (!snap.ok) return no(739,0);
        logRouting("verified before blank");
        const uint32_t regs[]={abs2(B.kScram),abs2(B.kPatternSel),abs2(B.kLinkCntl),
            abs2(B.kDphyCntl),abs2(B.kPrbs),abs2(B.kFraming),abs2(B.kDphyInternal),
            abs1(B.kSymclk),abs2(DCN41_DMCUB_INBOX1_WPTR),abs2(B.kMapper),abs2(B.kFeCntl),
            abs2(B.kBeCntl),abs2(B.kBeClk),abs2(B.kFeClk),abs2(B.kFeEn)};
        for(auto a:regs)
            if (dcn41_allow_classify(a,gDcn.allow.mmio_dwords,nullptr,nullptr)!=DCN41_ALLOW_OK) return no(735,a);
        const EdidAux::Transport aux{&c,edidXfer,edidDelay};
        uint8_t ed[128]{};
        const auto es=EdidAux::readBlock(aux,0,ed);
        if (es!=EdidAux::Status::Ok) return no(736,(uint32_t)es);
        for (unsigned i=0;i<sizeof(ed);++i)
            if (gMain.hbr3Edid[i]!=ed[i]) return no(737,(i<<16)|(uint32_t(gMain.hbr3Edid[i])<<8)|ed[i]);
        const bool entering=!relink && !n48hbr3::liveMode(from,gMain.hbr3Mask);
        unsigned at=0;
        if (!n48hbr3::probe(*this,sink,entering?n48hbr3::Band2:n48hbr3::Band3,entering,&at,relink)) {
            const uint8_t *b=sink.base,*e=sink.ext,*g=sink.cfg,*t=sink.status;
            N48LOG("main HBR3: probe step %u: base %02x %02x %02x %02x .. %02x; ext %02x %02x %02x %02x .. %02x; power %02x mst %02x",
                   at,b[0],b[1],b[2],b[3],b[14],e[0],e[1],e[2],e[3],e[14],sink.power,sink.mst);
            N48LOG("main HBR3: probe cfg 100h: %02x %02x %02x %02x %02x %02x %02x %02x %02x; status 202h: %02x %02x %02x %02x %02x %02x",
                   g[0],g[1],g[2],g[3],g[4],g[5],g[6],g[7],g[8],t[0],t[1],t[2],t[3],t[4],t[5]);
            return no(740+at,at);
        }
        // relink: the downspread the first training of this boot used (the sink's 00107h was reset with it).
        if (relink) { if (!gMain.hbr3SpreadOk) return no(756,0); sink.spread=gMain.hbr3Spread; }
        if (!ring_reserve(c,n48hbr3::PairBudget,730,0xffffffffu)) return false;   // reason 730 and its own log; carried from anywhere (navi48_dmub_mode.h)
        if (!healthy()) return no(755,healthBits());
        return true;
    }
    bool run(RateRun &x,const n48dp2r::Plan &p,uint32_t stage,bool rollback) {
        const auto link=n48hbr3::clockFor(p.mode,gMain.hbr3Mask,gMain.linkKhz);
        auto &trace=rollback?down:up;
        const unsigned split=rollback?backCut:cut;
        if (!healthy() || !steady()) return rate_stop(x,stage,740);
        if (!rate_execute(x,p,stage,0,split)) return false;
        const auto result=n48hbr3::train(*this,sink,link,trace);
        N48LOG("main HBR3: link %u result %u CR %u EQ %u VS %u PE %u lanes %02x %02x align %02x DMUB %u AUX %u fault %u",
            link,(uint32_t)result,trace.cr,trace.eq,trace.drive.v,trace.drive.p,trace.status[0],trace.status[1],
            trace.status[2],c.r->commands,c.link.aux.transfers,c.r->reason);
        if (result!=n48hbr3::Result::Ok || !steady())
            return rate_stop(x,stage,750+(uint32_t)result,c.r->reg,c.r->value,c.r->expect);
        logRouting(rollback?"trained, back":"trained");
        logPixel(rollback?"trained, back":"trained");
        const bool ok=rate_execute(x,p,stage,split);
        if (!ok) logRouting(rollback?"stream FAILED, back":"stream FAILED");
        logPixel(rollback?(ok?"stream on, back":"stream FAILED, back"):(ok?"stream on":"stream FAILED"));
        return ok;
    }
    bool verify(RateRun &x,const n48dp2r::Plan &p) {
        const auto link=n48hbr3::clockFor(p.mode,gMain.hbr3Mask,gMain.linkKhz);
        const uint32_t m=rd(abs2(B.kVidM))&0xffffff, n=rd(abs2(B.kVidN))&0xffffff;
        uint8_t status[6]{};
        // The DIG input mode and the M/N interval of this plan's pixel rate, as
        // Linux leaves them (0x11d / 0x4100 at 157 Hz, 0x1d / 0x100 below), and
        // no DIG FIFO error. A mismatch takes the way back.
        const uint32_t code=n48hbr3::ppcCode(n48hbr3::pixPerCycle(p.pix_khz,rd(abs1(kDto0Modulo))/1000u));
        logPixel("verify");
        const bool ok=healthy() && route() && m && n && m!=0xffffff && n!=0xffffff &&
            field(abs2(B.kFifo0),n48hbr3::FifoPpcMask|n48hbr3::FifoErrorMask|1u,(code<<8)|1u) &&
            field(abs2(B.kVidTiming),n48hbr3::NIntervalMask|n48hbr3::MnGen,(code<<14)|n48hbr3::MnGen) &&
            n48dp2m::std_link_khz(uint64_t(p.pix_khz)*n/m)==link &&
            field(abs1(0x81),UINT32_MAX,p.dto_phase) &&
            field(abs1(0x6f),0x1e,link==n48hbr3::H3?2:0) &&
            field(abs2(B.kMsa1),UINT32_MAX,(p.htotal<<16)|p.vtotal) &&
            field(abs2(B.kMsa4),UINT32_MAX,(uint32_t(gMain.base.hActive)<<16)|gMain.base.vActive) &&
            field(abs2(B.kLinkCntl),0x10,0x10) &&
            n48hbr3::checkLink(*this,link,sink.spread,status);
        N48LOG("main HBR3: readback %u link %u M %u N %u frames %u/%u us (%u mHz) lanes %02x %02x %02x",
               ok,link,m,n,x.r->rate_frames,x.r->rate_window_us,x.r->rate_mhz,status[0],status[1],status[2]);
        return ok || rate_stop(x,59,780,abs2(B.kVidM),m,p.vid_m);
    }
};
// The keeper's look (navi48_main_hbr3_keep.h): DPCD 00100h-00101h, 00202h-00205h, 00600h. AUX reads only, under the
// same locks as a rate change (the caller holds gMainBusy and the DP operation). Nothing is written.
inline bool look(Job &j,uint8_t *cfg,uint8_t *st,uint8_t *power) {
    j.c.r=&j.ioReport; j.c.start=us_now(); j.c.deadline=j.c.start+300000ull;
    j.c.link.aux_io={&j.c,hbr3io::auxRead,hbr3io::auxWrite,auxGuard,auxDelay};
    return j.read(0x100,cfg,2) && j.read(0x202,st,4) && j.read(0x600,power,1);
}
struct Guard {
    Job *j=nullptr;
    bool acquire() {
        if (__atomic_exchange_n(&gDmBusy,1u,__ATOMIC_ACQ_REL)) return false;
        j=(Job *)IOMalloc(sizeof(Job));
        if (!j) {__atomic_store_n(&gDmBusy,0u,__ATOMIC_RELEASE);return false;}
        memset(j,0,sizeof(*j));
        return true;
    }
    ~Guard() {
        if (j) {IOFree(j,sizeof(Job));__atomic_store_n(&gDmBusy,0u,__ATOMIC_RELEASE);}
    }
};
} // namespace hbr3io
