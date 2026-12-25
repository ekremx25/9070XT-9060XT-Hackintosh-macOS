// VCN50-BEGIN
#pragma once
#include "smu_dal_pure.h"
namespace n48vcn50 {
// DID25 is the entry/exit baseline. No other intermediate divider is admitted.
constexpr bool did(uint32_t raw){return (raw>=0x0au&&raw<=0x16u)||raw==25u;}
inline bool khz(uint32_t k){
 for(uint32_t d=10;d<=25;++d)if(did(d)&&n48dal::did_khz(4500000u,d)==k)return true;
 return false;
}
constexpr uint64_t FenceUs=2000000, DrainUs=2100000, DownUs=1000000; // 100ms cooperative exit allowance
enum class Emergency:uint32_t {Idle,Requested,Draining,Down,Restored,Retained};
// Caller supplies the real locks/owner and the ONE existing message transport.
// This helper never grants ownership, clears a fault, or manufactures a receipt.
template<class E> bool transaction(E&e,bool up){
 if(!e.owns())return e.fault();
 const uint64_t before=e.serial();e.before(before,e.receipt());
 if(before==UINT64_MAX||before!=e.receipt())return e.fault();
 const bool ack=e.send(up);
 const uint64_t after=e.serial();e.after(after);
 if(!ack||after!=before+1||!e.owns())return e.fault();
 e.receipt(after);return true;
}
// 0.1.208: a few ordinary messages of the power firmware beside a running video (an application's profile). The bracket and its clocks stay; the bundle
// counts as ONE step of the traffic serial, announced before the first message and committed before the announcement ends, exactly as the power message
// above: every reader of the display clocks that runs meanwhile finds either the old receipt or the announced step. Refused = nothing was sent.
enum class Bundle:uint32_t {Refused,Unsent,Done,Fault};
template<class E> Bundle bundle(E&e){
 if(!e.ready()||!e.owns())return Bundle::Refused;
 const uint64_t before=e.serial();
 if(before==UINT64_MAX||before!=e.receipt())return Bundle::Refused;
 e.announce(before);
 const bool clean=e.messages();
 const uint64_t after=e.serial();
 const bool good=after==before?clean:clean&&after==before+1&&e.owns();
 if(good&&after!=before)e.commit(after);
 e.retire();
 if(!good){e.fault();return Bundle::Fault;}
 return after==before?Bundle::Unsent:Bundle::Done;
}
inline bool expired(uint64_t start,uint64_t now,uint64_t budget){return now<start||now-start>=budget;}
}
// VCN50-END
