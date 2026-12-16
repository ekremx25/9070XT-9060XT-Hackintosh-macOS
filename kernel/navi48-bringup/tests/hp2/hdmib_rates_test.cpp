// 0.1.176 (issue #15): the HDMI row's rates and sizes on ROUTE B, the HDMI connector on PHY B of the Sapphire RX 9060 XT, which instance 1 drives
// through the port exchange (1 <-> 0 on port 0). Host test. Proven: the firmware fields of kRouteB are the proven route-B templates 16 / 18 / 20
// (what lit the tester's monitor in 0.1.175), the register fields are the driver-side instance 0 of the route-B connect list, the rate plan writes
// DIG0 / mapper 0 / link 0 and never DIG1 / DIG2 / DIG3, its SCDC step names DDC line 1, the hot-plug byte is the exchanged one, and the DDC / SCDC
// transports take line 1 only when the caller says route B drives it. Routes C and D are unchanged (reg_dig = their dig).
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "navi48_dp2_hdmi_rate_pure.h"
#include "navi48_dmubcmd.h"
#include "navi48_dispread.h"
#include "navi48_scdc_trial.h"
#include "n48_portswap_pure.h"
static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; if (bad < 40) std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace n48dp2h;
static ModeSet::Plan scratch; static n48dp2r::Plan pb, pc;
static bool in(uint32_t a, uint32_t lo, uint32_t hi) { return a >= lo && a <= hi; }
int main() {
    // ---- 1. the route's shape; C and D keep their register instance
    CHECK(route_b_ok(kRouteB) && !route_ok(kRouteB) && route_ok(kRouteC) && route_ok(kRouteD));
    CHECK(reg_dig(kRouteB) == 0u && reg_dig(kRouteC) == kRouteC.dig && reg_dig(kRouteD) == kRouteD.dig && kRouteC.regDig == 0xffu && kRouteD.regDig == 0xffu);
    CHECK(kRouteB.encObjFull == 0x221eu && kRouteB.connObjFull == 0x320cu && kRouteB.ddcLine == 1u);      // the tester's VBIOS: connector 1 HDMI on PHY B
    // ---- 2. the register fields = the route-B connect list (navi48_disp2.h n48d1b_build_connect)
    {   Step s[kConnectSteps]; connect_steps(s, kRouteB);
        CHECK(s[0].abs == N48D2_SYMCLKA_CLOCK_ENABLE && s[0].val == ((N48D2_LINK_UNIPHY_A << 8) | N48D2_SYMCLK_FE_EN_MASK));
        CHECK(s[1].abs == N48D2_DIG0_FE_CNTL && s[5].abs == N48D2_DIG0_CLOCK_PATTERN && s[6].abs == N48D2_DIG0_HDMI_CONTROL);
        CHECK(s[8].abs == N48D2_DIG0_BE_CNTL && s[8].mask == N48D2_BE_FE0_BIT && s[8].val == N48D2_BE_FE0_BIT);
        CHECK(s[12].abs == N48D2_DIG0_STREAM_MAPPER && s[12].val == N48D2_LINK_UNIPHY_A && s[13].abs == N48D2_DIG0_FIFO_CTRL0);
        n48d2_step l[N48D2_MAX_STEPS]; const uint32_t n = n48d1b_build_connect(l);
        uint32_t k = 0;
        for (uint32_t i = 0; i < n; ++i) {
            if (l[i].kind != N48D2_K_UPD) continue;
            if (k < kConnectSteps) { CHECK(l[i].abs == s[k].abs && l[i].mask == s[k].mask && l[i].val == s[k].val); }
            ++k;
        }
        CHECK(k == kConnectSteps);
        Step o[kOffSteps]; off_steps(o, kRouteB);
        CHECK(o[6].abs == N48D2_DIG0_BE_CNTL && o[7].abs == N48D2_SYMCLKA_CLOCK_ENABLE && o[8].abs == N48D2_DIG0_STREAM_MAPPER);
        CHECK(kRouteB.beEnCntl == N48D2_DIG0_BE_EN_CNTL);
    }
    // ---- 3. the hot-plug byte: the engine reads DC_GPIO_HPD_Y through the exchange (bytes 1 <-> 0); hardware pin 2 is driver-side byte 0
    {   const uint32_t hwHdmiOnly = 0x00000100u, hwMainOnly = 0x00000001u;      // hardware: byte 1 = pin 2 (PHY B), byte 0 = pin 1 (PHY A, the main display)
        const uint32_t seg1 = 0x100u, seg2 = 0x34c0u, a = seg2 + n48port::kHpdY;
        const uint32_t seenHdmi = n48port::value(0u, 0u, seg1, seg2, a, hwHdmiOnly), seenMain = n48port::value(0u, 0u, seg1, seg2, a, hwMainOnly);
        CHECK(hpd_high(seenHdmi, kRouteB) && !hpd_high(seenMain, kRouteB) && !hpd_high(0xffffffffu, kRouteB));
    }
    // ---- 4. the firmware fields = templates 16 (pclk-otg1b-on), 18 (phyb-enable-dvi), 20 (digb-setup-dvi)
    {   const n48dm_tpl *p16 = n48dm_tpl_get(N48DM_TPL_PCLK_OTG1B_ON), *t18 = n48dm_tpl_get(N48DM_TPL_PHYB_ENABLE_DVI), *d20 = n48dm_tpl_get(N48DM_TPL_DIGB_SETUP_DVI);
        CHECK(p16 && t18 && d20);
        if (p16 && t18 && d20) {
            CHECK((p16->dw[2] & 0xffu) == kRouteB.pll); CHECK(((p16->dw[2] >> 8) & 0xffu) == kRouteB.encObj); CHECK(p16->dw[3] == kRouteB.crtc);
            CHECK((t18->dw[1] & 0xffu) == kRouteB.phy); CHECK((t18->dw[3] & 0xffu) == kRouteB.hpdSel); CHECK(((t18->dw[3] >> 16) & 0xffu) == kRouteB.connObj);
            CHECK((d20->dw[1] & 0xffu) == kRouteB.dig);
        }
    }
    // ---- 5. the rate plan: route B writes DIG0 / mapper 0 / link 0 (driver side), never DIG1 / 2 / 3; the same shape as route C; SCDC on line 1
    {   using namespace n48dp2r;
        Table tb{}; fixed_table(tb);
        struct Case { uint32_t to, from; bool scdc; uint32_t limit; };
        for (const Case &c : { Case{ 3u, 2u, false, 340000u }, Case{ 4u, 3u, true, 600000u }, Case{ 3u, 4u, true, 600000u } }) {
            CHECK(n48dp2hr::build(tb, c.to, c.from, nullptr, c.scdc, c.limit, scratch, pb, nullptr, 0u, kRouteB) == Why::Ok);
            CHECK(n48dp2hr::build(tb, c.to, c.from, nullptr, c.scdc, c.limit, scratch, pc, nullptr, 0u, kRouteC) == Why::Ok);
            CHECK(pb.count == pc.count && pb.pix_khz == pc.pix_khz);
            bool dig0 = false, other = false, mapper0 = false, mapperOther = false, beFe0 = false; uint32_t scdcLine = 0;
            for (unsigned i = 0; i < pb.count && i < pc.count; ++i) {
                const ModeSet::Step &b = pb.steps[i].op, &x = pc.steps[i].op;
                CHECK(b.op == x.op);
                if (b.op == ModeSet::Op::Scdc) { scdcLine = b.arg; continue; }
                if (b.op == ModeSet::Op::Dmub || b.op == ModeSet::Op::Delay || b.op == ModeSet::Op::WaitFrames) continue;
                const uint32_t a = address(b);
                if (in(a, 0x5540u, 0x5590u)) dig0 = true;
                if (in(a, 0x5660u, 0x56b4u) || in(a, 0x5784u, 0x57d8u) || in(a, 0x58a8u, 0x58fcu)) other = true;      // DIG1 / DIG2 / DIG3
                if (a == N48D2_DIG0_STREAM_MAPPER) { mapper0 = true; CHECK((b.value & b.mask & 7u) == N48D2_LINK_UNIPHY_A); }
                if (in(a, N48D2_DIG0_STREAM_MAPPER + 1u, N48D2_DIG0_STREAM_MAPPER + 3u)) mapperOther = true;
                if (a == N48D2_DIG0_BE_CNTL && (b.mask & 0x0f00u)) { beFe0 = true; CHECK((b.mask & 0x0f00u) == N48D2_BE_FE0_BIT); }
            }
            CHECK(dig0 && !other && mapper0 && !mapperOther && beFe0);
            if (c.scdc && pb.pix_khz > 340000u) CHECK(scdcLine == 1u);
        }
    }
    // ---- 6. DDC / SCDC transport: line 1 only with the caller's route-B flag
    {   n48dr_plan a, b;
        CHECK(n48scdc::write_plan(3u, 0x20u, 3u, &a) == N48DR_OK);
        CHECK(n48scdc::write_plan_route(1u, 0x20u, 3u, &b) != N48DR_OK);
        CHECK(n48scdc::write_plan_route(1u, 0x20u, 3u, &b, true) == N48DR_OK && std::memcmp(&a, &b, sizeof(a)) == 0);
        CHECK(n48scdc::write_plan_route(0u, 0x20u, 3u, &b, true) != N48DR_OK && n48scdc::write_plan_route(1u, 0x21u, 3u, &b, true) != N48DR_OK);
        CHECK(n48scdc::write_plan_route(2u, 0x20u, 3u, &b, false) == N48DR_OK);
        CHECK(n48dr_plan_ddc_ex(1u, 0u, &a, 1) == 0u && n48dr_plan_ddc(1u, 0u, &a) != 0u && n48dr_plan_ddc_ex(0u, 0u, &a, 1) != 0u);
    }
    std::printf("hdmi route B rates: %d checks, %d failed\n", checks, bad);
    return bad ? 1 : 0;
}
