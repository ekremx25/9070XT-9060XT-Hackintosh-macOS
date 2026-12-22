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

// Three displays: the HDMI monitor on pipe 2 beside two DisplayPort links. The routes above know one HDMI output beside ONE DisplayPort
// display, so after a sleep this monitor stayed without a signal (RX 9070 XT, 22 Dec 2026). Lit again by the boot's own steps, after the
// second display, on the plane pair it holds since the boot. The firmware commands go through the sender the boot used for them.
static const n48dp2h::Route *s3Third=nullptr;
static uint8_t s3ThirdEdid[256];
static uint32_t s3ThirdLen;
constexpr unsigned kS3ThirdWaitMs=3000u;
void s3RememberThird(){
    const auto &route=::n48d2_monb_on_c?n48dp2h::kRouteC:n48dp2h::kRouteD;
    uint32_t len=0;
    if(!gDcn.armed || !amdgpu::n1c_d2_pinned(N48D2_INST_MONB) || gD2Pl[d2i(N48D2_INST_MONB)].stage!=N48D2_PL_HELD)return;
    if(hdmiEdidReadNow(s3ThirdEdid,&len,route.ddcLine)!=N48DR_OK || len<128 || len>sizeof s3ThirdEdid){
        N48LOG("s3resume: third display: EDID not read at boot, it will not be lit after a sleep");return;
    }
    s3ThirdLen=len;s3Third=&route;
    N48LOG("s3resume: third display (HDMI %s) will be lit again after a sleep",route.name);
}
// Pipe 2's idle words back (navi48_s3_third_pure.h). false = a word did not take: the plane is not tried.
static bool s3ThirdIdle(){
    auto *w=static_cast<n48s3third::Word*>(IOMalloc(sizeof(n48s3third::Word)*n48s3third::kMax));
    if(!w)return false;
    const uint32_t n=n48s3third::words(w);
    uint32_t wrote=0,bad=0;
    for(uint32_t i=0;i<n;++i){
        const uint32_t v=dp2e::cold::R32(w[i].abs);
        if((v&w[i].mask)==w[i].val)continue;
        if(v!=0xffffffffu)dp2e::cold::W32(w[i].abs,(v&~w[i].mask)|w[i].val);
        ++wrote;
        const uint32_t now=dp2e::cold::R32(w[i].abs);
        if(now==0xffffffffu || (now&w[i].mask)!=w[i].val)++bad;
        N48LOG("s3resume: third display: idle word 0x%x: 0x%08x -> 0x%08x (wanted 0x%08x under 0x%08x)",w[i].abs,v,now,w[i].val,w[i].mask);
    }
    IOFree(w,sizeof(n48s3third::Word)*n48s3third::kMax);
    N48LOG("s3resume: third display: %u idle words of pipe 2, %u written back, %u did not take",n,wrote,bad);
    return n!=0u && bad==0u;
}
bool s3ThirdReady(){return s3Third!=nullptr;}
uint32_t s3ThirdRelight(amdgpu::BringupContext *ctx,char *note,size_t cap){
    using namespace dp2e;
    using n48s3arm::ThirdSink;
    const uint64_t t0=::now_ns();
    unsigned waited=0;
    auto result=[&](uint32_t rc,const char *step,unsigned st){
        if(note&&cap)snprintf(note,cap,"%s: %s (status %u), monitor awake after %u ms, %llu ms in all",rc?"NOT lit":"LIT",step,st,waited,(unsigned long long)((::now_ns()-t0)/1000000ull));
        N48LOG("s3resume: third display: %s",note?note:step);return rc;
    };
    constexpr uint32_t inst=N48D2_INST_MONB;
    auto &pl=gD2Pl[d2i(inst)];
    if(!s3Third || !ctx || !amdgpu::n1c_d2_pinned(inst) || pl.stage!=N48D2_PL_HELD || !pl.mc[0] || !pl.mc[1] || pl.mc[0]==pl.mc[1])return result(6,"no held plane",pl.stage);
    for(;;){
        uint8_t edid[256]={};uint32_t len=0;
        const bool plugged=n48dp2h::hpd_high(rd(abs2(n48port::kHpdY)),*s3Third);
        const bool got=plugged && hdmiEdidReadNow(edid,&len,s3Third->ddcLine)==N48DR_OK && len>=128 && len<=sizeof edid;
        const auto v=n48s3arm::third_sink(plugged,got,got&&len==s3ThirdLen&&!memcmp(edid,s3ThirdEdid,len),waited,kS3ThirdWaitMs);
        if(v==ThirdSink::Go)break;
        if(v==ThirdSink::GiveUp)return result(7,!plugged?"hot-plug pin low":!got?"no EDID":"another monitor",len);
        IOSleep(100);waited+=100;
    }
    auto *report=IONew(Navi48Dp2Report,1);
    if(!report)return result(4,"no memory",0);
    const uint64_t a=pl.mc[0],b=pl.mc[1];
    uint64_t words[13]={};
    const char *step="";unsigned st=0;
    auto command=[&](unsigned i,const char *name){      // busy = nothing was sent yet: asked again; any other answer ends it
        step=name;
        for(unsigned t=0;t<10u;++t){
            const uint32_t bad=dp2ThirdTemplate(n48s3arm::third_template(::n48d2_monb_on_c!=0u,i),report,ctx);
            st=bad?99u:report->rc;
            if(st!=N48DP2_BUSY)break;
            IOSleep(100);
        }
        return st==N48DP2_OK;
    };
    auto stage=[&](uint32_t op,const char *name){step=name;st=disp2((uint64_t(inst)<<8)|op,words,13,ctx);return st==N48D2_OK;};
    auto idle=[&](){step="idle words";st=0;return s3ThirdIdle();};
    __atomic_store_n(&s3HdmiOwner,reinterpret_cast<uintptr_t>(current_thread()),__ATOMIC_RELEASE);
    __atomic_store_n(&gD2S3Relight,inst,__ATOMIC_RELEASE);
    __atomic_store_n(&pl.stage,(uint32_t)N48D2_PL_NONE,__ATOMIC_RELEASE);
    const bool ok=command(0,"pixel clock") && stage(N48D2_OP_TIMING,"timing") && command(1,"PHY") && command(2,"stream setup") &&
                  stage(N48D2_OP_CONNECT,"connect") && idle() && stage(N48D2_OP_PLANE,"plane") && stage(N48D2_OP_SHOW,"show");
    const bool same=pl.mc[0]==a&&pl.mc[1]==b;
    pl.mc[0]=a;pl.mc[1]=b;pl.cur=0;
    __atomic_store_n(&pl.stage,(uint32_t)N48D2_PL_HELD,__ATOMIC_RELEASE);
    __atomic_store_n(&gD2S3Relight,0u,__ATOMIC_RELEASE);
    __atomic_store_n(&s3HdmiOwner,uintptr_t(0),__ATOMIC_RELEASE);
    IODelete(report,Navi48Dp2Report,1);
    return ok&&same?result(0,"restored",0):result(8,ok?"buffers changed":step,st);
}
