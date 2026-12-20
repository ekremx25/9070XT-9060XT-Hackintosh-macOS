// Included inside amdgpu, after owner_cas. Retained across the entire bracket.
static uint32_t gVcnrtDalHeld;
static uint32_t borrowedDp;
uint32_t vcnDpBorrowed(){return __atomic_load_n(&borrowedDp,__ATOMIC_ACQUIRE);}
static bool borrowedIdentity(uint32_t t){
 return t&&smu_dp_policy_owned()&&__atomic_load_n(&gDpMemoryOwner,__ATOMIC_ACQUIRE)==t&&
   !__atomic_load_n(&gDpClockHealthFault,__ATOMIC_ACQUIRE)&&!gDal.latch.stopped&&
   dal_hdmi_owned(t)&&gDpMemory.token==t&&gDpMemory.ppsmc&&gDpMemory.capabilityEpoch&&
   gDpMemory.phase==n48dpmem::Phase::Held&&gDpMemory.first==n48dpmem::Fault::None&&
   dp_memory_capabilities_current();
}
bool vcnDpBorrow(const DeviceContext&dev){
 if(!n48psp::allowOuter(n48psp::Outer::Dal)||smu_query_probe_owned()||gDpMemoryDev!=&dev)return false;
 const auto t=n48dcn::vcnStaticDpToken();
 DpClockRead guard;
 if(!guard.held||!borrowedIdentity(t)||gDpMemory.receipt!=smu_traffic_serial())return false;
 uint32_t zero=0;
 return __atomic_compare_exchange_n(&borrowedDp,&zero,t,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
// Serialize with clock writers; commit the single acknowledged transaction to the
// existing policy receipt, never release or reprogram the DP clock floor.
n48vcnrt::Code vcnDpSend(const DeviceContext&dev,bool up,uint32_t&reply,uint32_t&sent){
 using n48vcnrt::Code;
 const auto t=vcnDpBorrowed();
 if(!t||gDpMemoryDev!=&dev||n48dcn::vcnStaticDpToken()!=t)return Code::Owner;
 DpClockOperation op(t);
 if(!op.held||!borrowedIdentity(t)||!n48dcn::vcnStaticDpClocks(true))return Code::Owner;
 const auto before=smu_traffic_serial();
 if(before!=gDpMemory.receipt)return Code::Owner;
 const auto result=vcnrtSend(dev,up,reply,sent);
 if(!sent)return result;
 const auto after=smu_traffic_serial();
 if(result!=Code::Ok||!n48dpvideo::advance(before,after,sent,reply)||
    !borrowedIdentity(t)||!n48dcn::vcnStaticDpClocks(false)){
  dp_clock_health_fault(n48dpclock::Readback);return Code::Transport;
 }
 gDpMemory.receipt=after;
 return Code::Ok;
}
bool vcnrtOwnerAcquire() {
// VCN45-BEGIN
 if (!n48psp::allowOuter(n48psp::Outer::Dal)) return false;
// VCN45-END
 if(!n48vcnrt::enabled()||smu_dp_policy_owned()||smu_query_probe_owned()||gDal.latch.stopped||
    !owner_cas(kOwnerIdle,kOwnerDal))return false;
 __atomic_store_n(&gVcnrtDalHeld,1u,__ATOMIC_RELEASE);
 // SC pairing with the mode-trial busy claim and its dal_busy() read.
 if(n48dcn::modeTrialBusy()){vcnrtOwnerRelease();return false;}
 return true;
}
bool vcnrtOwnerHeld() {
 if(auto t=vcnDpBorrowed())return borrowedIdentity(t);
// VCN50-BEGIN
 if(n48vcn50::window())return vcn50OwnerHeld();
// VCN50-END
 return __atomic_load_n(&gVcnrtDalHeld,__ATOMIC_ACQUIRE)&&
        __atomic_load_n(&gDalOwner,__ATOMIC_SEQ_CST)==kOwnerDal;
}
void vcnrtOwnerRelease() {
 if(__atomic_exchange_n(&borrowedDp,0u,__ATOMIC_ACQ_REL))return;
 if(!__atomic_exchange_n(&gVcnrtDalHeld,0u,__ATOMIC_ACQ_REL))return;
 (void)owner_cas(kOwnerDal,kOwnerIdle);
}
