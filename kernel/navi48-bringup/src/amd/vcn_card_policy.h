#pragma once
#include "card_profile.h"
namespace amdgpu {
struct VcnCardPolicy {
 unsigned slots;
 uint64_t budget,gart,pdb;
 bool autoClocks;
 constexpr uint64_t ptBytes()const{return gart/4096u*8u;}
};
// Expanded layout is specific to the 16 GiB Navi 44 tested in PR 31.
constexpr VcnCardPolicy vcnPolicy(CardKind kind,uint64_t bytes){
 return kind==CardKind::Navi44 && bytes==(16ull<<30)
   ? VcnCardPolicy{16,8ull<<30,1ull<<30,0x900000,true}
   : VcnCardPolicy{8,4ull<<30,512ull<<20,0x800000,false};
}
constexpr bool validPolicy(VcnCardPolicy p){
 return p.slots<=16 && (uint64_t(p.slots)*40+16)*1048576<p.gart &&
   0x700000+p.ptBytes()<=p.pdb && p.pdb+4096<=0xe00000;
}
static_assert(validPolicy(vcnPolicy(CardKind::Navi44,16ull<<30)) &&
              validPolicy(vcnPolicy(CardKind::Navi48,16ull<<30)),"VCN memory ranges");
VcnCardPolicy activeVcnPolicy();
}
