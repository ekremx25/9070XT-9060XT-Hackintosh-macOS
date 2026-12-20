// DP2 DSC on physical 1+3. Serialize with the ordinary DP transition gate
// and ScanX mutation lease. Never switch physical ports or rewrite clocks.
static uint32_t dualMainGen=0;
bool vcnDualView(){return gDpView.on && dpprod::second();}
static bool dualTimingHeld(){
 uint32_t h=0,v=0,h1=0,v1=0,h2=0,v2=0;
 if(!dp2EngineTarget()||!dpMainForeign()||!vcnDualView()||!gMain.ready||
    !dpOneDisplay()||!dpSecondPipe1()||dp4kActive()||
    !vcn55Raster(0,h,v)||!vcn55Raster(1,h1,v1)||!vcn55Raster(2,h2,v2)||h2||v2)return false;
 const auto rate=__atomic_load_n(&gMain.rate,__ATOMIC_ACQUIRE);
 const auto pix=n48dp2r::pix_hz_for_raster(gMain.tb,rate,h,v);
 return n48dpvideo::dualTiming(h,v,pix,h1,v1,gDpLiveHz);
}
static bool dualProducer(){
 const auto&c=gDp160ClockConnection;const auto&t=gDp160Trial;
 return dpprod::is2(c.session)&&c.session.id==t.producerRef.id&&
  c.session.slot==t.producerRef.slot&&c.producer.session==c.session.id&&
  c.producer.generation==c.lease.generation&&c.producer.epoch&&c.producer.request&&
  n48dp_token(&c.producer,&t.producerToken)&&!c.producer.fault&&
  c.fb==&t.framebuffer&&t.framebuffer.acquired&&!t.framebuffer.released60&&
  dpprod::frameLive2(c.producer);
}
static bool dualScans(){
 const auto&x=gSX[1];const auto&p=gD2Pl[0];
 if(!dp2EngineTarget()||!vcnDualView()||!gSXDescA.paired||gSXDescA.pInst!=3u||
    !gScan.acquired||gScan.restoring||gScan.wantRestore||gScan.restoreFailed||
    !dualMainGen||gScan.gen!=dualMainGen||gScan.width!=1920||gScan.height!=1080||
    gScan.pitchPx!=1920||gScan.dpPair.live||!gV55ScanSession||amdgpu::vcn55ScanOwner()!=gV55ScanSession||
    !vcn55Pipe1Retained()||!gV55Pipe1Mutators.ready(gV55MutationToken)||
    gV55MutationToken!=__atomic_load_n(&gV55SecondaryToken,__ATOMIC_ACQUIRE)||
    !x.acquired||x.revoked||x.restoring||x.wantRestore||x.restoreFailed||x.gen!=gV55ScanGeneration||
    x.descInst!=1||x.width!=3840||x.height!=2160||x.pitchPx!=3840||
    x.bufA!=gV55BufA||x.bufB!=gV55BufB||p.stage!=N48D2_PL_HELD||
    p.mc[0]!=gV55BufA||p.mc[1]!=gV55BufB||!amdgpu::n1c_d2_pinned(1)||
    !dp2e::gUp||!dp2e::gLinkLive||dp2e::gHdmiLive||dp2e::gConnReal!=gDpView.port||
    gDp2RateBusy||gDp2Resizing||(dp2e::gLiveSeq&1u)||!dualProducer())return false;
 for(unsigned i=0;i<3;++i)if(bool(x.tbl.s[i].used)!=gV55SlotUsed[i]||
  x.tbl.s[i].mc!=gV55SlotMc[i]||x.tbl.s[i].bytes!=gV55SlotBytes[i])return false;
 return true;
}
static bool dualRegisters(uint32_t ref){
 if(!dualTimingHeld())return false;
 const auto a=gDcn.seg[1],b=gDcn.seg[2];
 auto r=[](uint32_t addr){return dcn_rreg(&gDcn,addr);};
 const auto*m=n48dp2r::find(gMain.tb,gMain.rate);
 if(!m||!m->image.valid||m->t.hActive!=1920||m->t.vActive!=1080||
    (r(b+0x1b85)&1023u)!=(m->image.bits[19]&1023u)||
    (r(b+0x1c05)&1023u)!=69||r(a+0x81)!=389880000||r(a+0x82)!=720000000||
    !n48dpvideo::dualClock(ref,r(a+0x99)))return false;
 const unsigned det[]={3,7,0,7};
 for(unsigned i=0;i<4;++i)if((r(b+0x4bb+i)&0x1f00u)!=(det[i]<<8))return false;
 return true;
}
