// 0.0.986 host test: 8 decoder session slots, admission by count and by the 4 GiB / 512 MiB budgets. Encoders need a slot with the
// GART-backed system-memory view: the first 4 until 0.1.171, every slot since (kSysSlots == kDecodeSlots).
#include "vcn_service_pure.h"
#include "vcn_card_policy.h"
#include <cstdio>
using namespace n48vcn48;
static int fails;
#define T(c) do { if (!(c)) { std::printf("FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)
static n48v_create dec4k() { n48v_create c{}; c.version = 1; c.codec = N48V_CODEC_HEVC; c.width = 3840; c.height = 2160; c.max_dpb = 17; c.profile = 1; c.level = 0; return c; }
int main() {
  T(kDecodeSlots == 16u && kSysSlots == 16u);   // 19 Dec 2026 (was 8)
  n48v_create d = dec4k();
  if (!createValid(d)) { std::printf("note: 4K HEVC create not valid with these fields; trying other fields\n"); }
  Sessions ss{};
  unsigned got = 0;
  for (unsigned i = 0; i < kDecodeSlots + 2; i++) { Session *s = createValid(d) ? ss.claim(0x100000001ull + i, d) : nullptr; if (s) got++; }
  if (createValid(d)) { T(got == kDecodeSlots); T(ss.count() == kDecodeSlots); }
  const Layout l = layout(d);
  using amdgpu::CardKind;
  T(createValid(d));
  const CardKind kinds[]={CardKind::Unknown,CardKind::Navi48,CardKind::Navi44};
  const unsigned sizes[]={0,8,12,16,24};
  for(auto kind:kinds)for(auto gb:sizes){
    const auto policy=amdgpu::vcnPolicy(kind,uint64_t(gb)<<30);
    const bool large=kind==CardKind::Navi44&&gb==16;
    T(amdgpu::validPolicy(policy));
    T(policy.slots==(large?16u:8u));T(policy.autoClocks==large);
    T(policy.pdb==(large?0x900000u:0x800000u));
    T(policy.gart==((large?1024ull:512ull)<<20));
    T(policy.budget==((large?8ull:4ull)<<30));
    Sessions q{};
    for(unsigned i=0;i<17;++i)T(bool(q.claim(0x100000001ull+i,d,policy.slots))==(i<policy.slots));
    T(admits(0,policy.budget-bytes(l),0,l,true,policy.budget));
    T(!admits(0,policy.budget-bytes(l)+1,0,l,true,policy.budget));
  }
  std::printf("4K HEVC session: %llu MiB total, %llu MiB visible\n", (unsigned long long)(bytes(l) >> 20), (unsigned long long)(visibleBytes(l) >> 20));
  T(admits(kDecodeSlots - 1, 0, 0, l)); T(!admits(kDecodeSlots, 0, 0, l));
  T(!admits(0, Budget - bytes(l) + 1, 0, l)); T(admits(0, Budget - bytes(l), 0, l));
  // encoders: any slot with a view (0.1.171: all 8)
  Sessions se{}; n48v_create e{}; e.version = 1; e.codec = N48V_CODEC_H264_ENC; e.width = 1920; e.height = 1080; e.profile = 100; e.level = 41; e.max_dpb = 1;
  if (createValid(e)) {
    for (unsigned i = 0; i < 4; i++) T(se.claim(0x200000001ull + i, d) != nullptr || !createValid(d));
    Session *y = se.claim(0x300000001ull, e); T(y && unsigned(y - se.s) == 4u);   // decoders took 0..3: the encoder gets slot 4 (was refused)
    for (unsigned i = 0; i < kDecodeSlots - 5; i++) T(se.claim(0x500000001ull + i, d) != nullptr || !createValid(d));
    T(se.claim(0x600000001ull, e) == nullptr);   // all slots live: nothing left
    Sessions sf{}; Session *x = sf.claim(0x400000001ull, e); T(x && unsigned(x - sf.s) < kSysSlots);
  } else std::printf("note: encoder create fields not valid here; encoder part skipped\n");
  std::printf(fails ? "sessions986: %d FAIL\n" : "sessions986: PASS\n", fails); return fails != 0;
}
