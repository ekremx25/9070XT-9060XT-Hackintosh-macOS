#pragma once
#include "navi48_main_hbr3.h"
#include "navi48_dp2_pure.h"
#include "dcn41_dmub.h"
namespace n48hbr3 {
// One SST link. Independent of the UHD/DSC one-shot transaction and of
// the secondary connector's mutable register map. No MST, LTTPR or FEC.
constexpr unsigned CrTries=5, EqTries=5;
constexpr unsigned TxBudget=2+4*(CrTries+EqTries);
constexpr unsigned PairBudget=2*TxBudget;
struct Sink {
    uint8_t base[16]{},ext[16]{},cfg[9]{},status[6]{};
    uint32_t crUs=0,eqUs=0;
    uint8_t spread=0;
    uint8_t power=0,mst=0;      // 00600h and 00021h as read by probe (diagnostic only)
};
constexpr bool config(const uint8_t *cfg,uint8_t band,uint8_t spread) {
    return cfg && (band==Band2 || band==Band3) && cfg[0]==band &&
           cfg[1]==0x84 && cfg[2]==0 && !(spread & ~0x10) &&
           cfg[7]==spread && cfg[8]==1;
}
template<class IO>
// Same checks in the same order as before. `at` (optional) names the first
// one that failed: 1..14, 0 = all passed. It changes no decision.
// relink (17 Dec, navi48_main_hbr3_keep.h): the monitor was switched off and on at HBR3. It forgot its link settings
// (00100h/00107h back to its defaults), so they are read but not asked for (checks 11 and 12); train() writes them again.
bool probe(IO &io, Sink &s, uint8_t band, bool requireLock, unsigned *at = nullptr, bool relink = false) {
    unsigned scratch=0; unsigned &k=at?*at:scratch;
    uint8_t power=0, mst=0;
    k=1;  if (!io.healthy()) return false;
    k=2;  if (!io.read(0,s.base,16)) return false;
    k=3;  if ((s.base[14]&0x80) && !io.read(0x2200,s.ext,16)) return false;
    k=4;  if (!qualifiedDpcd(s.base,s.ext)) return false;
    const auto caps=n48dp2::decode((s.base[14]&0x80)?s.ext:s.base);
    k=5;  if (!io.read(0x600,&power,1)) return false;
    s.power=power;
    k=6;  if ((power&7)!=1) return false;
    k=7;  if (!io.read(0x21,&mst,1)) return false;
    s.mst=mst;
    k=8;  if (mst&1) return false;
    k=9;  if (!io.read(0x100,s.cfg,9)) return false;
    k=10; if (!io.read(0x202,s.status,6)) return false;
    k=11; if (!relink && !config(s.cfg,band,s.cfg[7])) return false;
    k=12; if (!relink && s.cfg[7] && !caps.downspread) return false;
    k=13; if (requireLock && !lanesOk(s.status)) return false;
    s.crUs=caps.cr_us; s.eqUs=caps.eq_us; s.spread=s.cfg[7];
    k=14; if (!io.healthy()) return false;
    k=0;  return true;
}
struct Drive { uint8_t v=0,p=0; };
constexpr Drive adjust(const uint8_t *st) {
    Drive d{};
    for (unsigned i=0;i<4;i++) {
        const unsigned nibble=(st[4+i/2]>>(4*(i%2)))&15;
        if ((nibble&3)>d.v) d.v=nibble&3;
        if ((nibble>>2)>d.p) d.p=uint8_t(nibble>>2);
    }
    if (d.v+d.p>3) d.p=3-d.v;
    return d;
}
constexpr uint8_t laneByte(Drive d) {
    return uint8_t(d.v|(d.p<<3)|(d.v==3?4:0)|(d.p==3?32:0));
}
// Same VBIOS v1.7 encoder packets as the driver's cold light for PHY B.
// Every command must be consumed before the next AUX transaction.
inline bool packet(dcn41_dmub_cmd &cmd,uint32_t link,unsigned action,Drive d={}) {
    if ((link!=H2 && link!=H3) || (action!=0 && action!=1 && action!=11) ||
        unsigned(d.v)+d.p>3) return false;
    dcn41_dmub_build_transmitter_control_raw(&cmd,1,uint8_t(action),
        action==11?uint8_t(d.v|(d.p<<3)):0,action?4:0,action?link:0,2,
        0,action==1?0:0x13,action==11?0xf6:0xf4,0);
    return true;
}
enum class Result : uint32_t {
    Ok=0, Precondition, Disable, Enable, Configure, Source, Transfer, Lost,
    ClockRecovery, Equalization, Exit, Readback, Invalid
};
struct LinkTrace {
    Result result=Result::Precondition;
    uint32_t link=0,cr=0,eq=0;
    Drive drive{};
    uint8_t status[6]{};
    bool attempted=false, normal=false;
};
template<class IO>
bool checkLink(IO &io, uint32_t link, uint8_t spread, uint8_t *status) {
    uint8_t cfg[9]{};
    return (link==H3 || link==H2) && io.healthy() &&
           io.read(0x100,cfg,9) && config(cfg,link==H3?Band3:Band2,spread) &&
           io.read(0x202,status,6) && lanesOk(status) && io.healthy();
}
// A failed source command, AUX fault or lost HPD is terminal. Only a
// complete, acknowledged exit can qualify an independent HBR2 recovery.
template<class IO>
Result train(IO &io, const Sink &s,uint32_t link,LinkTrace &x) {
    auto finish=[&](Result r){x.result=r;return r;};
    if (x.attempted || !qualifiedDpcd(s.base,s.ext) || (link!=H2 && link!=H3) ||
        s.crUs!=100 || s.eqUs<400 || s.eqUs>16000 || (s.spread&~0x10) ||
        !io.healthy() || !io.idle()) return finish(Result::Precondition);
    x.attempted=true; x.link=link;
    if (!io.disable(link)) return finish(Result::Disable);
    if (!io.enable(link)) return finish(Result::Enable);
    if (!io.set(0x102,0) || !io.set(0x108,1) || !io.set(0x107,s.spread) ||
        !io.set(0x101,0x84) || !io.set(0x100,link==H3?Band3:Band2))
        return finish(Result::Configure);
    Result outcome=Result::ClockRecovery;
    for (unsigned phase=0;phase<2;++phase) {
        if (!io.healthy() || !io.pattern(phase?4:1)) return finish(Result::Source);
        bool done=false;
        for (unsigned i=0;i<(phase?EqTries:CrTries);++i) {
            ++(phase?x.eq:x.cr);
            if (!io.healthy() || !io.lanes(link,x.drive)) return finish(Result::Source);
            const uint8_t b=laneByte(x.drive);
            const uint8_t packet[5]={uint8_t(phase?7:0x21),b,b,b,b};
            if (!io.write(i?0x103:0x102,packet+(i?1:0),i?4:5) ||
                !io.pause(phase?s.eqUs:s.crUs) || !io.healthy() ||
                !io.read(0x202,x.status,6)) return finish(Result::Transfer);
            const auto *v=x.status;
            if ((v[0]&0x88) || (v[1]&0x88) || v[2]==255) return finish(Result::Invalid);
            const bool recovered=(v[0]&0x11)==0x11 && (v[1]&0x11)==0x11;
            if (phase && !recovered) {outcome=Result::Lost;break;}
            if (phase?lanesOk(v):recovered) {done=true;break;}
            if (!phase && x.drive.v==3) break;
            x.drive=adjust(v);
        }
        if (!done) break;
        outcome=phase?Result::Ok:Result::Equalization;
    }
    if (!io.healthy() || !io.writeByte(0x102,0) || !io.video() ||
        !io.pause(5000) || !io.healthy()) return finish(Result::Exit);
    x.normal=true;
    if (outcome!=Result::Ok) return finish(outcome);
    return finish(checkLink(io,link,s.spread,x.status)?Result::Ok:Result::Readback);
}
} // namespace n48hbr3
