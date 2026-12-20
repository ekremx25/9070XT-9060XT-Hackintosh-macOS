// S3 restore for a DP primary with a secondary HDMI output. Included in n48dcn.
static const n48dp2h::Route *s3BootHdmi=nullptr;
static uint8_t s3BootEdid[256];
static uint32_t s3BootLen;
// Static HDMI outputs are not published by the hotplug slot. Only replay
// the actual two-display boot route, with its pinned buffers and EDID.
void s3RememberHdmi(unsigned phy){
    using namespace dp2e;
    if(gUp || gHdmic || gLinkLive || gHdmiLive || phy<1 || phy>3 ||
       phy==amdgpu::main_aux_real() || amdgpu::main_aux_real()>=3 || !gDcn.armed)return;
    const auto &route=phy==3?n48dp2h::kRouteD:phy==2?n48dp2h::kRouteC:n48dp2h::kRouteB;
    const auto inst=phy==3?N48D2_INST_MONB:N48D2_INST_MONA;
    if (!amdgpu::n1c_d2_pinned(inst) || gD2Pl[d2i(inst)].stage!=N48D2_PL_HELD ||
        !n48dp2h::hpd_high(rd(abs2(n48port::kHpdY)),route))return;
    uint32_t len=0;
    if(hdmiEdidReadNow(s3BootEdid,&len,route.ddcLine)!=N48DR_OK || len<128 || len>sizeof s3BootEdid)return;
    s3BootLen=len;s3BootHdmi=&route;
}
static n48s3arm::Mixed s3MixedRoute(){
    using namespace dp2e;
    using n48s3arm::Mixed;
    if(s3BootHdmi && !gUp && !gHdmic && !gHdmiLive && !gLinkLive && !gDpView.on &&
       gDcn.dev && gDcn.armed && !amdgpu::gPortsIrregular && s3BootHdmi->phy!=amdgpu::main_aux_real()){
        if(s3BootHdmi->phy==3 && !::n48d2_monb_on_c)return Mixed::BootD;
        if(s3BootHdmi->phy==1 && n48d2_mona_route()==N48D2_ROUTE_B)return Mixed::AdoptedB;
        if(s3BootHdmi->phy==2 && n48d2_mona_route()!=N48D2_ROUTE_B)return Mixed::AdoptedC;
        return Mixed::None;
    }
    if(s3BootHdmi || !gHdmiLive || !gDcn.dev || !gDcn.armed || amdgpu::gPortsIrregular ||
       gDpView.on || disp2Held() || !dp2PlaneActive() ||
       gHdmiEdidLen<128 || gHdmiEdidLen>sizeof(gHdmiEdid)) return Mixed::None;
    const auto route=n48s3arm::mixed(amdgpu::main_aux_real(),hr().phy,gUp,gHdmic,gLinkLive,gHdmiLive,gHdmiAllowed);
    if(route==Mixed::SlotD && (!gIdleStart || !conn_allowed(gConnReal))) return Mixed::None;
    if(route==Mixed::AdoptedB && n48d2_mona_route()!=N48D2_ROUTE_B) return Mixed::None;
    if(route==Mixed::AdoptedC && n48d2_mona_route()==N48D2_ROUTE_B) return Mixed::None;
    return route;
}
bool s3MixedReady(){return s3MixedRoute()!=n48s3arm::Mixed::None;}

// Restore the HDMI output already owned by pipe 1 or 2. Do not publish another
// framebuffer or apply a previous sink's rate table after an EDID change.
static uint32_t s3MixedRelight(amdgpu::BringupContext *ctx,char *note,size_t cap,n48s3arm::Mixed route){
    using namespace dp2e;
    using n48s3arm::Mixed;
    const bool fixed=s3BootHdmi!=nullptr;
    const auto &sink=fixed?*s3BootHdmi:hr();
    const unsigned inst=route==Mixed::BootD?N48D2_INST_MONB:N48D2_INST_MONA;
    const uint64_t base=uint64_t(inst)<<8;
    const uint32_t expectedLen=fixed?s3BootLen:gHdmiEdidLen;
    const auto *expected=fixed?s3BootEdid:gHdmiEdid;
    auto result=[&](unsigned rc,const char*step){
        if(note&&cap)snprintf(note,cap,"DP AUX%u + HDMI PHY %u: %s rc=%u",amdgpu::main_aux_real(),sink.phy,step,rc);
        N48LOG("s3resume: HDMI %s %s rc=%u",sink.name,step,rc);return rc;
    };
    const bool slot=route==Mixed::SlotD;
    auto &pl=gD2Pl[d2i(inst)];
    if(!ctx || !n48dp2h::hpd_high(rd(abs2(n48port::kHpdY)),sink) || !amdgpu::n1c_d2_pinned(inst) ||
       pl.stage!=N48D2_PL_HELD || !pl.mc[0] || !pl.mc[1] || pl.mc[0]==pl.mc[1] ||
       (!fixed && (!gRateMode || !n48dp2r::find(gModes,gRateMode))))return result(6,"plane or sink unavailable");
    uint8_t edid[256]={};uint32_t length=0;
    if(hdmiEdidReadNow(edid,&length,sink.ddcLine)!=N48DR_OK || length!=expectedLen ||
       length>sizeof edid || memcmp(edid,expected,length)!=0)return result(7,"EDID changed");
    auto *report=IONew(Navi48Dp2Report,1);
    if(!report)return result(4,"allocation");
    const uint32_t mode=fixed?1u:gRateMode;
    const uint64_t a=pl.mc[0],b=pl.mc[1];
    uint64_t words[13]={};
    auto slotOp=[&](uint32_t op){
        memset(report,0,sizeof(*report));report->version=1;report->connector=gConnReal;
        return !dp2(op,N48DP2_MAGIC,report,ctx)&&report->rc==N48DP2_OK;
    };
    auto command=[&](unsigned i){
        const uint64_t id=n48s3arm::template_id(route,i);
        return id && dmubSend((id<<32)|0x314c5054ull,words,13)==N48DR_OK && (words[0]&0x1ffull)==0x100ull;
    };
    __atomic_store_n(&s3HdmiOwner,reinterpret_cast<uintptr_t>(current_thread()),__ATOMIC_RELEASE);
    __atomic_store_n(&gD2S3Relight,inst,__ATOMIC_RELEASE);
    __atomic_store_n(&pl.stage,(uint32_t)N48D2_PL_NONE,__ATOMIC_RELEASE);
    bool ok=false;
    if(slot){
        ok=slotOp(N48DP2_OP_UPIDLE) && disp2DpPlane(N48D2_OP_PLANE,words,ctx)==N48D2_OK;
        if(ok){IOSleep(50);ok=disp2DpPlane(N48D2_OP_SHOW,words,ctx)==N48D2_OK;}
        if(ok)ok=slotOp(N48DP2_OP_HDMIUP) && gHdmiEdidLen==length && !memcmp(gHdmiEdid,edid,length);
    }else{
        ok=command(0) && disp2(base|1u,words,13,ctx)==N48D2_OK && command(1) && command(2) &&
           disp2(base|2u,words,13,ctx)==N48D2_OK && disp2(base|8u,words,13,ctx)==N48D2_OK &&
           disp2(base|9u,words,13,ctx)==N48D2_OK;
        if(ok&&!fixed){gRateMode=1;gHdmiMode=n48dp2h::kDviMode;}
    }
    const bool same=pl.mc[0]==a&&pl.mc[1]==b;
    pl.mc[0]=a;pl.mc[1]=b;pl.cur=0;
    __atomic_store_n(&pl.stage,(uint32_t)N48D2_PL_HELD,__ATOMIC_RELEASE);
    __atomic_store_n(&gD2S3Relight,0u,__ATOMIC_RELEASE);
    __atomic_store_n(&s3HdmiOwner,uintptr_t(0),__ATOMIC_RELEASE);
    if(ok&&same&&mode>1){
        memset(report,0,sizeof(*report));report->version=1;report->connector=gConnReal;
        dp2RateSet(mode,3000u,report);ok=report->rc==N48DP2_OK && gRateMode==mode;
    }
    IODelete(report,Navi48Dp2Report,1);
    return ok&&same?result(0,"restored"):result(8,"restore incomplete");
}
