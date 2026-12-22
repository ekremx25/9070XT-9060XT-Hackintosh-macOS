// navi48_s3_third_pure.h - three displays, after a system sleep: the idle words of pipe 2. Pure (host test: tests/s3arm_test.cpp).
// The power gating of the cold light resets pipes 1..3. For pipe 1 the cold light writes the firmware's idle words back (kIdle); pipe 2 got none, so the
// HDMI monitor's plane stopped at its read-only precheck and the test pattern stayed on (RX 9070 XT, 22 Dec 2026: HUBP2_HUBPREQ_DEBUG_DB read 0, wanted 0x100).
// The words are the precheck's own rows: each held at boot, or the plane would not have come up then. Only pipe 2's private blocks, only whole
// registers and the colour bypass bit; the state rows (clocks, blank, muxes) and the address translation are never written, and the precheck runs after this unchanged.
#ifndef NAVI48_S3_THIRD_PURE_H
#define NAVI48_S3_THIRD_PURE_H
#include "navi48_disp2.h"
namespace n48s3third {
struct Word { uint32_t abs, mask, val; };
constexpr uint32_t kMax = 32u;
constexpr bool vm(uint32_t a) { return a == 0x3c81u || a == 0x3ca4u || a == 0x3ca5u || a == 0x3cb2u; }      // the address translation's rows: judged by the precheck only
constexpr uint32_t kCmControl = 0x44fdu;      // DPP2 colour block, bit 0 = bypass (as pipe 1's row in kIdle)
constexpr bool own_block(uint32_t a) { return (a >= 0x3c5du && a <= 0x3d05u) || (a >= 0x445bu && a <= 0x455eu); }      // HUBP2 / HUBPREQ2 / HUBPRET2, DPP2
inline uint32_t words(Word *w) {
    n48d2_step s[N48D2_MAX_STEPS]; uint32_t k = 0u;
    for (uint32_t p = 0; p < n48d2_pre_pages(N48D2_INST_MONB); ++p) {
        const uint32_t n = n48d2_build_pre_i(N48D2_INST_MONB, p, s);
        for (uint32_t i = 0; i < n; ++i) 
            if ((s[i].mask == 0xffffffffu || s[i].abs == kCmControl) && own_block(s[i].abs) && !vm(s[i].abs) && k < kMax) w[k++] = Word { s[i].abs, s[i].mask, s[i].val };
    }
    return k;
}
}
#endif
