#include <initializer_list>
#include "../src/amd/vcn_dp4k_pure.h"
#include "../src/amd/vcn_admission.h"
#include <cassert>
#include <cstdio>
using namespace n48dpvideo;
using namespace n48vcnrt;
struct Mock {
 int sends=0,locks=0;
 bool bad=false,alone=false;
 Code acquire(){++locks;return Code::Ok;}
 Code displayAcquire(){return Code::Ok;}
 void displayRelease(){}
 void release(){--locks;}
 uint64_t now(){return 100;}
 Code snapshot(Snapshot&s,bool){
  s.activity=4;s.mainMilliHz=165002;s.lit=alone?(bad&&sends?0u:1u):bad&&sends?1:3;s.staticDpLease=true;s.leaseAlone=alone;s.dfsF=25;s.pll=45;s.dfsD=sends==1?10:24;return Code::Ok;
 }
 Code send(bool,uint32_t &reply,uint32_t &sent){++sends;reply=sent=1;return Code::Ok;}
};
int main(){
 assert(dualTiming(2080,1136,389880000,3936,2230,160));
 assert(!dualTiming(3936,2230,1404370000,2080,1136,160));
 assert(!dualTiming(2080,1136,389880001,3936,2230,160));
 assert(!dualTiming(2080,1136,389880000,3936,2230,144));
 assert(!dualTiming(2080,1136,389880000,3936,2229,160));
 assert(dualClock(750000,0x00ff00ffu));
 assert(!dualClock(720000,0x00ff00ffu));
 assert(!dualClock(750000,0xffffffffu));
 for(unsigned owners=0;owners<16;++owners)for(unsigned pair=0;pair<16;++pair)
  assert(dualPlan(owners,pair,0,0)==(owners==11&&pair==10));
 assert(!dualPlan(11,10,1,0)&&!dualPlan(11,10,0,1));
 Snapshot x{};x.dfsD=24;x.dfsF=25;x.pll=45;x.lit=3;x.activity=4;
 assert(!idleDivider(x));x.staticDpLease=true;assert(idleDivider(x));
 x.lit=1;assert(!idleDivider(x));x.lit=3;
 x.pll=44;assert(!idleDivider(x));x.pll=45;
 x.dfsF=24;assert(!idleDivider(x));x.dfsF=25;
 x.dfsD=25;assert(!idleDivider(x));x.staticDpLease=false;assert(idleDivider(x));
 for(unsigned b=0;b<32;b++)
  assert(eligible(b&1,b&2,b&4,b&8,b&16,3840,2160,533250,1)==(b==7));
 assert(!eligible(1,1,1,0,0,3840,2160,533250,0));
 assert(!eligible(1,1,1,0,0,1920,1080,148500,1));
 assert(!eligible(1,1,1,0,0,3840,2160,594000,1));
 assert(floors(750000,750000,750000,3));
 assert(!floors(719999,750000,750000,3));
 assert(!floors(750000,719999,750000,3));
 assert(!floors(750000,750000,749999,3));
 assert(!floors(750000,750000,750000,7));
 assert(advance(82,83,1,1)&&!advance(82,84,1,1)&&!advance(82,83,0,1)&&!advance(82,83,1,0)&&!advance(UINT64_MAX,0,1,1));
 // 0.1.191: a foreign main display alone
 for(unsigned b=0;b<64;b++)assert(eligibleAlone(b&1,b&2,b&4,b&8,b&16,b&32,1,1)==(b==7));
 for(unsigned lit=0;lit<16;lit++)assert(eligibleAlone(1,1,1,0,0,0,lit,1)==(lit==1));
 assert(!eligibleAlone(1,1,1,0,0,0,1,0));
 assert(floors(750000,750000,750000,1,1)&&!floors(750000,750000,750000,3,1)&&!floors(750000,750000,750000,1)&&!floors(562500,750000,750000,1,1)&&!floors(750000,750000,750000,7,7));
 // 0.1.192: 2560x1440 at 144 Hz (604.25 MHz) without a boot-arg, for a display alone; not above the 720 MHz clock floor's margin, and the old limit on request
 assert(maxPixHz(true,0)==610000000&&maxPixHz(true,0)>=604250000&&maxPixHz(true,0)*10u<=720000000ull*9u);
 assert(maxPixHz(false,0)==533250000&&maxPixHz(false,610)==533250000&&maxPixHz(false,620)==533250000);
 assert(maxPixHz(true,1)==533250000&&maxPixHz(true,533)==533250000&&maxPixHz(true,534)==534000000&&maxPixHz(true,620)==620000000&&maxPixHz(true,621)==610000000);
 x={};x.dfsD=24;x.dfsF=25;x.pll=45;x.lit=1;x.activity=4;x.staticDpLease=x.leaseAlone=true;assert(idleDivider(x));x.lit=3;assert(!idleDivider(x));
 for(bool alone:{false,true})for(bool bad:{false,true}){
  State s{};s.enabled=true;Mock m;m.bad=bad;m.alone=alone;Report r{};
  auto c=executePower48(s,Op::Up,m,r);
  if(bad){assert(c==Code::Frames&&s.quarantined);continue;}
  assert(c==Code::Ok&&s.powered&&m.locks==1);
  assert(executePower48(s,Op::Down,m,r)==Code::Ok&&!s.powered&&m.locks==0&&m.sends==2);
 }
 puts("DP 4K: eligibility, clock floors, receipts, up/down and lost display OK");
}
