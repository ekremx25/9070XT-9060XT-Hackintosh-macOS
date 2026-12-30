// Main HBR3 (dcn/navi48_main_hbr3.h, issue #46): the link training, the look before it, the link keeper and the clock policy, against a
// made-up monitor. Written by natsukiro with the first version of this feature. Pure: no register, no display call.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "navi48_main_hbr3_link.h"
#include "navi48_main_hbr3_keep.h"
#include "navi48_dmub_mode.h"
#include "smu_dp_shared_policy.h"
#include "n48_foreign_clock_pure.h"
using namespace n48hbr3;
// Public capability bytes only, no serial. Live configuration and responses
// below are synthetic. Never call a physical register or an OS display API.
static const uint8_t base[]={0x12,0x14,0xc4,0x81,1,0,1,0xc0,2,0,6,0,0,0,0x82,0};
static const uint8_t ext[]={0x14,0x1e,0xc4,0x81,1,0,1,0xc0,2,0,6,0,0,0,0x82,0};
enum Fail { None, Cr, Eq, Drop, Aux, Missing, Unplug, Bogus, Exit, BadBw, Stuck, InvalidRoute };
struct Fake {
    Fail fail=None;
    uint8_t cfg[9]{0x14,0x84,0,0,0,0,0,0x10,1};
    unsigned tx=0,steps=0,abortAt=0,patternNow=0,requests=0;
    bool stopped=false,linkOn=true,normal=true;
    std::vector<unsigned> patterns,delays;
    bool op(){
        assert(!stopped);
        if (++steps==abortAt) {stopped=true;return false;}
        return true;
    }
    bool healthy(){return op() && !(fail==Unplug && tx>2);}
    bool idle(){return op() && fail!=Stuck;}
    bool read(unsigned a,uint8_t *p,unsigned n){
        if(!op()) return false;
        if (a==0 && n==16){memcpy(p,base,n);return true;}
        if (a==0x2200 && n==16){memcpy(p,ext,n); if(fail==Missing)p[1]=0x14;return true;}
        if (a==0x21 && n==1){*p=fail==InvalidRoute;return true;}
        if (a==0x600 && n==1){*p=1;return true;}
        if (a==0x100 && n==9){memcpy(p,cfg,n);if(fail==BadBw && tx)p[0]=0x14;return true;}
        assert(a==0x202 && n==6);memset(p,0,n);
        if (normal) {p[0]=p[1]=0x77;p[2]=1;return true;}
        if (fail==Aux)return false;
        if (fail==Bogus){memset(p,255,n);return true;}
        if (fail==Cr || (patternNow==4 && fail==Drop)) return true;
        if (patternNow==1 && requests==1){p[4]=0x21;p[5]=0x14;return true;}
        p[0]=p[1]=0x11;
        if(patternNow==4 && fail!=Eq){p[0]=p[1]=0x77;p[2]=1;}
        return true;
    }
    bool command(unsigned clock,unsigned action,Drive d={}) {
        if(!op())return false;
        dcn41_dmub_cmd cmd{};assert(packet(cmd,clock,action,d));
        dcn41_dmub_transmitter_control_v1_7 body{};
        memcpy(&body,cmd.payload,sizeof(body));
        assert(body.phyid==1 && body.hpdsel==2 && body.action==action);
        assert(body.symclk==(action?clock/10:0) && body.lanenum==(action?4:0));
        assert(body.mode_laneset==(action==11?(d.v|(d.p<<3)):0));
        ++tx;return true;
    }
    bool disable(unsigned k) {assert(linkOn);linkOn=false;return command(k,0);}
    bool enable(unsigned k) {assert(!linkOn);linkOn=true;return command(k,1);}
    bool set(unsigned a,uint8_t b){
        if (!op())return false;
        assert(linkOn && (a==0x100||a==0x101||a==0x102||a==0x107||a==0x108));
        cfg[a-0x100]=b;return true;
    }
    bool writeByte(unsigned a,uint8_t b) {
        assert(a==0x102 && !b);
        return fail!=Exit && set(a,b);
    }
    bool pattern(unsigned p){
        if(!op())return false;
        assert(p==1||p==4);patterns.push_back(p);normal=false;patternNow=p;requests=0;return true;
    }
    bool lanes(unsigned k,Drive d){
        assert(d.v+d.p<=3);
        for(unsigned i=0;i<4;i++)if(!command(k,11,d))return false;
        return true;
    }
    bool write(unsigned a,const uint8_t *p,unsigned n) {
        if (!op())return false;
        if(!requests++) {
            assert(a==0x102 && n==5 && *p==(patternNow==1?0x21:7));
            cfg[2]=*p++;--n;
        }else assert(a==0x103 && n==4);
        for(unsigned i=0;i<4;++i)assert(p[i]==p[0]);
        if(patternNow==1 && requests==2 && fail!=Cr)assert(p[0]==10);
        return true;
    }
    bool pause(unsigned us) {if(!op())return false;delays.push_back(us);return true;}
    bool video(){if(!op())return false;assert(!cfg[2]);normal=true;patternNow=0;return true;}
};
static void testLink() {
    assert(qualifiedDpcd(base,ext) && !qualifiedDpcd(base,nullptr));
    Fake io;Sink s{};assert(probe(io,s,Band2,true));
    assert(s.crUs==100 && s.eqUs==8000);
    LinkTrace t{};assert(train(io,s,H3,t)==Result::Ok);
    assert(t.normal && t.cr==2 && t.eq==1 && io.tx==14 && io.cfg[0]==0x1e);
    assert(io.patterns==std::vector<unsigned>({1,4}));
    assert(io.delays==std::vector<unsigned>({100,100,8000,5000}));
    const auto ops=io.steps;
    assert(train(io,s,H3,t)==Result::Precondition && io.steps==ops);
    LinkTrace back{};assert(probe(io,s,Band3,true));
    assert(train(io,s,H2,back)==Result::Ok && io.cfg[0]==0x14 && io.tx<=PairBudget);
    for(unsigned i=1;i<=ops;++i) {
        Fake bad;bad.abortAt=i;Sink local{};LinkTrace x{};
        assert(!probe(bad,local,Band2,true)||train(bad,local,H3,x)!=Result::Ok);
        assert(bad.stopped && bad.steps==i);
    }
    for(Fail f:{Cr,Eq,Drop,Aux,Missing,Unplug,Bogus,Exit,BadBw,Stuck,InvalidRoute}) {
        Fake bad;bad.fail=f;LinkTrace x{};Sink z{};
        if(f==Missing || f==InvalidRoute){assert(!probe(bad,z,Band2,true) && !bad.tx);continue;}
        assert(probe(bad,z,Band2,true));
        assert(train(bad,z,H3,x)!=Result::Ok && bad.tx<=TxBudget);
        if(f==Cr || f==Eq || f==Drop || f==BadBw){
            assert(x.normal && bad.normal && !bad.cfg[2]);
            bad.fail=None;LinkTrace y{};assert(train(bad,z,H2,y)==Result::Ok && bad.cfg[0]==Band2);
        } else assert(!x.normal);
    }
    for(unsigned req=0;req<65536;++req){
        uint8_t st[6]={0,0,0,0,uint8_t(req),uint8_t(req>>8)};
        const auto d=adjust(st);assert(d.v+d.p<=3 && (laneByte(d)&3)==d.v);
    }
    assert(n48dmubmode::reserve(n48dmubmode::PreOs,8192,0,PairBudget*64)==n48dmubmode::Reserve::Fits);
    assert(n48dmubmode::reserve(n48dmubmode::Dal,4096,0,PairBudget*64)==n48dmubmode::Reserve::Refuse);
    printf("PHY B / HPD2, DPCD ext, TPS1/TPS4, HBR3 -> HBR2: PASS. %u fault positions, 11 scenarios, 65536 receiver adjustments\n",ops);
}
static void clockTests();
static void probeSteps(){
    // The probe names the first check that refused; the decision is unchanged.
    struct Case{unsigned idx;uint8_t v;unsigned at;} cases[]={
        {8,0,11},      // 00108h channel coding not written by the firmware
        {1,0x04,11},   // 00101h without enhanced framing
        {0,0x0a,11},   // 00100h at another rate
        {7,0,0},       // no downspread: still accepted
    };
    for(const auto &k:cases){
        Fake io; io.cfg[k.idx]=k.v; Sink s{}; unsigned at=99;
        const bool ok=probe(io,s,Band2,true,&at);
        assert(at==k.at && ok==(k.at==0));
        assert(s.power==1 && s.cfg[k.idx]==k.v);
    }
    Fake io; Sink s{}; unsigned at=99; assert(probe(io,s,Band2,true,&at) && at==0);
    printf("Probe diagnostics: %zu refusal positions named: PASS\n",sizeof(cases)/sizeof(cases[0]));
}
// 17 Dec: the monitor switched off and on at HBR3 comes back with its link settings reset and no lock. The first crossing's
// probe refuses it (check 11); the keeper's relink probe accepts it, and the training writes HBR3, 4 lanes and the saved downspread.
static void relinkTests(){
    Fake io; memset(io.cfg,0,sizeof(io.cfg)); io.normal=false;
    Sink s{}; unsigned at=99;
    assert(!probe(io,s,Band3,false,&at) && at==11);
    Fake io2; memset(io2.cfg,0,sizeof(io2.cfg)); io2.normal=false;
    Sink r{}; at=99;
    assert(probe(io2,r,Band3,false,&at,true) && at==0 && r.spread==0);
    r.spread=0x10;      // the downspread of this boot's first verified training (gMain.hbr3Spread)
    LinkTrace t{}; assert(train(io2,r,H3,t)==Result::Ok);
    assert(io2.cfg[0]==Band3 && io2.cfg[1]==0x84 && io2.cfg[7]==0x10 && io2.cfg[8]==1 && io2.tx<=PairBudget);
    // A sink in D3 is still refused by the relink probe (check 6), before anything is written.
    struct Asleep : Fake { bool read(unsigned a,uint8_t *p,unsigned n){ if(a==0x600&&n==1){if(!op())return false;*p=2;return true;} return Fake::read(a,p,n);} };
    Asleep z; Sink zs{}; at=99; assert(!probe(z,zs,Band3,false,&at,true) && at==6 && !z.tx);
    // The keeper's judgement of the looks this test's sink gives.
    const uint8_t cfgOk[2]={Band3,0x84}, stOk[4]={0x77,0x77,0x01,0x01}, cfgReset[2]={0,0}, stNone[4]={0,0,0,0};
    assert(n48hbr3keep::judge(true,cfgOk,stOk,1)==n48hbr3keep::Look::Trained);
    assert(n48hbr3keep::judge(true,cfgReset,stNone,1)==n48hbr3keep::Look::Untrained);
    assert(n48hbr3keep::selfTest());
    printf("Keeper: relink probe after a monitor power cycle, D3 refused, keeper rules: PASS\n");
}
int main(){testLink();clockTests();probeSteps();relinkTests();}
struct ClockIO {
    n48fclk::Clocks sample{};
    unsigned reply=900000,calls=0,n=0,dead=0;
    bool heat=true,frames=true,desktop=false,drift=false,badReply=false;
    ClockIO() {
        sample.ok=true;sample.vcoKhz=4500000;sample.dcfKhz=750000;
        sample.dispKhz=sample.dppKhz=360000;sample.dprefKhz=sample.dtbKhz=720000;
        sample.dto[0]=0xff00ff;sample.enabledMask=1;
    }
    uint64_t now(){return ++n;}
    bool abort(){return false;}
    bool desktopNotStarted(){return !desktop;}
    bool admitted(){return true;}
    bool memoryQuery(uint64_t,uint32_t&m){m=1;return true;}
    bool memoryAcquire(uint64_t,uint32_t&m){m=1;return true;}
    bool thermal(bool,uint64_t,uint32_t&m){m=1;return heat;}
    bool separate(uint64_t){return true;}
    bool pinDcf(uint64_t,uint32_t&m){m=1;return true;}
    bool readClocks(n48fclk::Clocks &c){c=sample;return true;}
    bool framesOk(uint64_t){return frames;}
    bool floor(uint32_t clk,uint64_t,uint32_t &raw,uint32_t&m,bool&attempt){
        assert(clk==(calls?7:6));
        ++calls;attempt=true;m=2;raw=badReply?reply-1:reply;
        if(clk==6)sample.dispKhz=reply;else sample.dppKhz=reply;
        if(drift)sample.dto[0]++;
        return true;
    }
    void retain(const n48fclk::Receipt&){++dead;}
};
static void clockTests(){
    using namespace n48dal;
    auto allow=[](uint32_t clock,uint32_t mhz,bool hbr3,uint32_t max=2000,uint32_t fw=0x685000,
                  uint32_t version=0x33,bool tables=true){
        return n48sharedpolicy::allow(1,kMsgSetHardMinByFreq,(clock<<16)|mhz,max,max,tables,fw,version,false,hbr3)==kAllow;
    };
    for(unsigned clk=0;clk<16;clk++)for(unsigned mhz=0;mhz<2100;mhz++){
        bool valid=clk==6||clk==7;
        assert(allow(clk,mhz,false)==(valid&&(mhz==720||mhz==600)));
        assert(allow(clk,mhz,true)==(valid&&mhz==900));
    }
    assert(!allow(6,900,true,947) && !allow(6,900,true,2000,0x684000) &&
           !allow(7,900,true,2000,0x685000,0x32) && !allow(7,900,true,2000,0x685000,0x33,false));
    assert(did_khz(4500000,20)==900000 && did_khz(4500000,19)==947368);
    for(unsigned i=0;i<13;++i){
        ClockIO c;
        switch(i){
            case 1:c.reply=947368;break;
            case 2:c.reply=750000;break;
            case 3:c.heat=false;break;
            case 4:c.frames=false;break;
            case 5:c.desktop=true;break;
            case 6:c.drift=true;break;
            case 7:c.badReply=true;break;
            case 8:c.sample.dprefKhz=710000;break;
            case 9:c.sample.enabledMask=3;break;
            case 10:c.sample.dto[0]--;break;
            case 11:c.reply=1000000;break;
            case 12:c.reply=750000;break;
        }
        n48fclk::Sequencer<ClockIO> seq(c);
        const bool ok=seq.run(i!=2);
        assert(ok==(i<=2));
        if(ok)assert(c.calls==2 && !c.dead && seq.receipt().result==n48fclk::Result::Held);
        else assert(c.calls<=1 && c.dead<=1);
        assert(!seq.run(true));
    }
    puts("Clock policy: 67,200 command cases, IF33, table ceilings, 13 sequencer cases: PASS");
}
