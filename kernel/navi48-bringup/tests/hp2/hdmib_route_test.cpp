// issue #15 (Sapphire RX 9060 XT Nitro+: DisplayPort on PHY A lit, the HDMI monitor on PHY B dark): instance 1 on ROUTE B. Host test.
// Proven here:
//   1. the route-B `connect` / `off` lists are the route-C lists with ONLY the back end renamed (DIG2 -> DIG0, SYMCLKC -> SYMCLKA, FE2 -> FE0, UNIPHY_C -> link 0);
//   2. through the port exchange 1<->0 (n48port, the layer every register access of this board goes through) every route-B write lands on the hardware's DIG1 /
//      SYMCLKB / stream mapper 1 with PHY B's values, and NONE lands on the hardware's DIG0 / SYMCLKA (the live DisplayPort);
//   3. the instance guard: route C refuses the driver-side DIG0 for instance 1; route B admits exactly its lists, refuses DIG2 and keeps DIG1 (the DP) forbidden;
//      the value rules follow the route; route B cannot be set without the exchange;
//   4. firmware templates 16..20 (PHY B), their route gate and the HELD refusal;
//   5. n48ports::route_b_ok on the tester's real VBIOS table and boot state.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <cstring>
#include "navi48_disp2.h"
#include "navi48_dmubcmd.h"
#include "navi48_dispread.h"
#include "n48_portswap_pure.h"
#include "n48_ports_pure.h"
static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; if (bad < 40) std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static uint32_t renameC2B(uint32_t a) {
    const uint32_t c[] = { N48D2_DIG2_STREAM_MAPPER, N48D2_DIG2_FE_CNTL, N48D2_DIG2_FE_CLK_CNTL, N48D2_DIG2_FE_EN_CNTL, N48D2_DIG2_CLOCK_PATTERN, N48D2_DIG2_FIFO_CTRL0,
                           N48D2_DIG2_HDMI_CONTROL, N48D2_DIG2_BE_CNTL, N48D2_SYMCLKC_CLOCK_ENABLE };
    const uint32_t b[] = { N48D2_DIG0_STREAM_MAPPER, N48D2_DIG0_FE_CNTL, N48D2_DIG0_FE_CLK_CNTL, N48D2_DIG0_FE_EN_CNTL, N48D2_DIG0_CLOCK_PATTERN, N48D2_DIG0_FIFO_CTRL0,
                           N48D2_DIG0_HDMI_CONTROL, N48D2_DIG0_BE_CNTL, N48D2_SYMCLKA_CLOCK_ENABLE };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; ++i) if (a == c[i]) return b[i];
    return a;
}
static const uint32_t kSeg1 = 0xc0u, kSeg2 = 0x34c0u;      // this card's DCN segments (n48port's host test uses the same)
static uint32_t hwAddr(uint32_t a) { return n48port::addr(0u, 0u, kSeg1, kSeg2, a); }
static uint32_t hwVal(uint32_t a, uint32_t v) { return n48port::value(0u, 0u, kSeg1, kSeg2, a, v); }

static std::string slurp(const std::string &p) { std::ifstream f(p); std::stringstream b; b << f.rdbuf(); return b.str(); }
static unsigned count(const std::string &s, const std::string &k) { unsigned n = 0; for (size_t i = s.find(k); i != std::string::npos; i = s.find(k, i + 1)) ++n; return n; }

int main(int argc, char **argv) {
    n48d2_step c[N48D2_MAX_STEPS + 2], b[N48D2_MAX_STEPS + 2];
    uint32_t badStep = 0;

    // ---- 0. the DIG0 twins are DIG2 two encoder strides down, and the exchange's own constants
    CHECK(N48D2_DIG2_FE_CNTL - N48D2_DIG0_FE_CNTL == 2u * n48port::kEncStride);
    CHECK(N48D2_DIG2_BE_CNTL - N48D2_DIG0_BE_CNTL == 2u * n48port::kEncStride && N48D2_DIG0_BE_CNTL == kSeg2 + n48port::kDigBeCntl0);
    CHECK(N48D2_DIG0_STREAM_MAPPER == kSeg2 + n48port::kMapper0 && N48D2_SYMCLKA_CLOCK_ENABLE == kSeg1 + n48port::kSymclkA);
    CHECK(N48D2_DIG1_FE_CNTL - N48D2_DIG0_FE_CNTL == n48port::kEncStride);
    CHECK(n48d2_allowed[N48D2_ALLOWED_DIG_FIRST] == N48D2_DIG2_STREAM_MAPPER && n48d2_allowed[N48D2_ALLOWED_COUNT - 1u] == N48D2_DIG2_BE_CNTL);

    // ---- 1. route C is the default and its lists are unchanged; route B's are the rename
    CHECK(n48d2_mona_route() == N48D2_ROUTE_C);
    const uint32_t ncC = n48d2_build_i(N48D2_INST_MONA, N48D2_OP_CONNECT, c);
    CHECK(ncC == n48d2_build_connect(b) && ncC > 0u);
    CHECK(!n48d2_mona_route_set(N48D2_ROUTE_B, false, 1u, 1u, false));       // no exchange: refused (DIG0 would be a real DisplayPort encoder)
    CHECK(!n48d2_mona_route_set(N48D2_ROUTE_B, true, 2u, 2u, false));        // the DP on PHY C: refused
    CHECK(!n48d2_mona_route_set(N48D2_ROUTE_B, true, 0u, 0u, true));         // irregular AUX lines: refused
    CHECK(!n48d2_mona_route_set(N48D2_ROUTE_B, true, 0u, 2u, false));        // AUX line not the transmitter's: refused
    CHECK(n48d2_mona_route() == N48D2_ROUTE_C);
    const uint32_t noC = n48d2_build_i(N48D2_INST_MONA, N48D2_OP_OFF, c + 0);
    n48d2_step offC[N48D2_MAX_STEPS + 2]; for (uint32_t i = 0; i < noC; ++i) offC[i] = c[i];
    n48d2_step conC[N48D2_MAX_STEPS + 2]; n48d2_build_connect(conC);
    // route C lists pass the guard on route C, and the driver-side DIG0 is refused
    CHECK(n48d2_guard_list_i(N48D2_INST_MONA, conC, ncC, &badStep) == 0u);
    CHECK(n48d2_guard_list_i(N48D2_INST_MONA, offC, noC, &badStep) == 0u);
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_DIG0_FE_CNTL, 0) != N48D2_G_OK);
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_SYMCLKA_CLOCK_ENABLE, 0) != N48D2_G_OK);
    CHECK(n48d2_inst_get(N48D2_INST_MONA)->fe_cntl == N48D2_DIG2_FE_CNTL);

    CHECK(n48d2_mona_route_set(N48D2_ROUTE_B, true, 0u, 0u, false));
    CHECK(n48d2_mona_route() == N48D2_ROUTE_B);
    const uint32_t ncB = n48d2_build_i(N48D2_INST_MONA, N48D2_OP_CONNECT, b);
    CHECK(ncB == ncC);
    for (uint32_t i = 0; i < ncB && i < ncC; ++i) {
        CHECK(b[i].kind == conC[i].kind && b[i].abs == renameC2B(conC[i].abs) && b[i].mask == (conC[i].mask == N48D2_BE_FE2_BIT ? N48D2_BE_FE0_BIT : conC[i].mask));
        CHECK(b[i].cond_abs == renameC2B(conC[i].cond_abs) && b[i].polls == conC[i].polls && b[i].step_us == conC[i].step_us);
        uint32_t want = conC[i].val;
        if (conC[i].abs == N48D2_DIG2_BE_CNTL) want = want ? N48D2_BE_FE0_BIT : 0u;
        if (conC[i].abs == N48D2_DIG2_STREAM_MAPPER) want = N48D2_LINK_UNIPHY_A;
        if (conC[i].abs == N48D2_SYMCLKC_CLOCK_ENABLE) want = (N48D2_LINK_UNIPHY_A << 8) | N48D2_SYMCLK_FE_EN_MASK;
        CHECK(b[i].val == want);
    }
    n48d2_step offB[N48D2_MAX_STEPS + 2];
    const uint32_t noB = n48d2_build_i(N48D2_INST_MONA, N48D2_OP_OFF, offB);
    CHECK(noB == noC);
    for (uint32_t i = 0; i < noB && i < noC; ++i) CHECK(offB[i].kind == offC[i].kind && offB[i].abs == renameC2B(offC[i].abs) && offB[i].val == offC[i].val);

    // ---- 2. through the exchange: PHY B's encoder, never the DisplayPort's
    const uint32_t dpHw[] = { kSeg2 + 0x2068u /* encoder block 0 */, kSeg1 + n48port::kSymclkA, kSeg2 + n48port::kMapper0 };
    for (uint32_t i = 0; i < ncB; ++i) {
        if (!n48d2_is_write(&b[i]) || b[i].abs == N48D2_OTG1_CONTROL) continue;
        const uint32_t hw = hwAddr(b[i].abs);
        CHECK(!(hw >= dpHw[0] && hw < dpHw[0] + n48port::kEncStride));                // never the hardware's encoder 0 (DIG0, the DP)
        CHECK(hw != dpHw[1] && hw != dpHw[2]);                                          // never SYMCLKA / mapper 0
    }
    CHECK(hwAddr(N48D2_DIG0_FE_CNTL) == N48D2_DIG1_FE_CNTL && hwAddr(N48D2_DIG0_BE_CNTL) == N48D2_DIG1_BE_CNTL && hwAddr(N48D2_DIG0_BE_EN_CNTL) == N48D2_DIG1_BE_EN_CNTL);
    CHECK(hwAddr(N48D2_SYMCLKA_CLOCK_ENABLE) == N48D2_SYMCLKB_CLOCK_ENABLE && hwAddr(N48D2_DIG0_STREAM_MAPPER) == kSeg2 + n48port::kMapper0 + 1u);
    CHECK((hwVal(N48D2_DIG0_BE_CNTL, N48D2_BE_FE0_BIT) & N48D2_BE_FE_SOURCE_MASK) == 0x200u);   // the hardware's DIG1 BE fed by FE1 (HPD_SELECT is exchanged too; UPD keeps it by read-modify-write)
    CHECK(hwVal(N48D2_DIG0_BE_CNTL, hwVal(N48D2_DIG0_BE_CNTL, 0x20000100u)) == 0x20000100u);   // the transform is its own inverse
    CHECK(hwVal(N48D2_DIG0_STREAM_MAPPER, N48D2_LINK_UNIPHY_A) == 1u);                 // FE1 -> UNIPHY_B
    CHECK(hwVal(N48D2_SYMCLKA_CLOCK_ENABLE, N48D2_SYMCLK_FE_EN_MASK) == (0x100u | N48D2_SYMCLK_FE_EN_MASK));   // SYMCLKB from PHY B
    // and the guard's forbidden DIG1 / SYMCLKB (driver side) ARE the hardware's DP
    CHECK(hwAddr(N48D2_DIG1_FE_CNTL) == N48D2_DIG0_FE_CNTL && hwAddr(N48D2_SYMCLKB_CLOCK_ENABLE) == N48D2_SYMCLKA_CLOCK_ENABLE);

    // ---- 3. the guard on route B
    CHECK(n48d2_guard_list_i(N48D2_INST_MONA, b, ncB, &badStep) == 0u);
    CHECK(n48d2_guard_list_i(N48D2_INST_MONA, offB, noB, &badStep) == 0u);
    CHECK(n48d2_guard_list_i(N48D2_INST_MONA, conC, ncC, &badStep) != 0u);              // the PHY C list is refused while on route B
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_DIG2_FE_CNTL, 0) != N48D2_G_OK);
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_SYMCLKC_CLOCK_ENABLE, 0) != N48D2_G_OK);
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_DIG1_FE_CNTL, 0) == N48D2_G_FORBIDDEN);   // the DP path stays forbidden
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_DIG1_BE_CNTL, 0) == N48D2_G_FORBIDDEN);
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONA, N48D2_SYMCLKB_CLOCK_ENABLE, 0) == N48D2_G_FORBIDDEN);
    CHECK(n48d2_guard_addr_i(N48D2_INST_MONB, N48D2_DIG0_FE_CNTL, 0) != N48D2_G_OK);           // never instance 2's
    CHECK(n48d2_guard_value_i(N48D2_INST_MONA, N48D2_DIG0_STREAM_MAPPER, 2u) == N48D2_G_VALUE); // link 2 (PHY C) refused on route B
    CHECK(n48d2_guard_value_i(N48D2_INST_MONA, N48D2_DIG0_BE_CNTL, N48D2_BE_FE2_BIT) == N48D2_G_VALUE);
    CHECK(n48d2_guard_value_i(N48D2_INST_MONA, N48D2_DIG0_BE_CNTL, 0x200u) == N48D2_G_VALUE);  // the driver-side FE1 (the DP's front end) refused
    CHECK(n48d2_guard_value_i(N48D2_INST_MONA, N48D2_DIG0_FE_CNTL, 0u) == N48D2_G_VALUE);      // source OTG0 (the DP's) refused
    CHECK(n48d2_guard_value_i(N48D2_INST_MONA, N48D2_SYMCLKA_CLOCK_ENABLE, 0x210u) == N48D2_G_VALUE);
    const n48d2_inst *d = n48d2_inst_get(N48D2_INST_MONA);
    CHECK(d->fe_cntl == N48D2_DIG0_FE_CNTL && d->be_en == N48D2_DIG0_BE_EN_CNTL && d->symclk == N48D2_SYMCLKA_CLOCK_ENABLE && d->fe_bit == N48D2_BE_FE0_BIT &&
          d->link == 0u && d->phypll_pll == N48D2_PHYPLL_PLL1 && d->otg_control == N48D2_OTG1_CONTROL);
    CHECK(n48d2_pr_get(N48D2_INST_MONA)->fifo == N48D2_DIG0_FIFO_CTRL0 && n48d2_pr_get(N48D2_INST_MONB)->fifo == N48D2_DIG3_FIFO_CTRL0);
    CHECK(n48d2_inst_get(N48D2_INST_MONB)->fe_cntl == N48D2_DIG3_FE_CNTL);
    // back to route C: everything as before
    CHECK(n48d2_mona_route_set(N48D2_ROUTE_C, false, 1u, 1u, false));
    CHECK(n48d2_inst_get(N48D2_INST_MONA)->fe_cntl == N48D2_DIG2_FE_CNTL && n48d2_guard_list_i(N48D2_INST_MONA, conC, ncC, &badStep) == 0u);

    // ---- 4. firmware templates 16..20
    const n48dm_tpl *pc = n48dm_tpl_get(N48DM_TPL_PCLK_OTG1_ON), *pb = n48dm_tpl_get(N48DM_TPL_PCLK_OTG1B_ON);
    const n48dm_tpl *xc = n48dm_tpl_get(N48DM_TPL_PHYC_ENABLE_DVI), *xb = n48dm_tpl_get(N48DM_TPL_PHYB_ENABLE_DVI), *xbd = n48dm_tpl_get(N48DM_TPL_PHYB_DISABLE);
    const n48dm_tpl *ec = n48dm_tpl_get(N48DM_TPL_DIGC_SETUP_DVI), *eb = n48dm_tpl_get(N48DM_TPL_DIGB_SETUP_DVI);
    CHECK(pb && xb && xbd && eb && n48dm_tpl_get(N48DM_TPL_PCLK_OTG1B_OFF) && !n48dm_tpl_get(21u));
    CHECK(pb->dw[0] == pc->dw[0] && pb->dw[1] == pc->dw[1] && pb->dw[3] == pc->dw[3]);
    CHECK((pb->dw[2] & 0xFFu) == 0x15u && ((pb->dw[2] >> 8) & 0xFFu) == 0x1Eu && (pb->dw[2] >> 16) == (pc->dw[2] >> 16));      // PLL1, INTERNAL_UNIPHY, DVI
    CHECK((xb->dw[1] & 0xFFu) == 1u && (xb->dw[1] & ~0xFFu) == (xc->dw[1] & ~0xFFu) && xb->dw[2] == xc->dw[2]);               // phyid 1, the rest PHY C's
    CHECK((xb->dw[3] & 0xFFu) == 2u && (xb->dw[3] & ~0xFFu) == (xc->dw[3] & ~0xFFu));                                       // hpdsel 2, connobj 0x0C
    CHECK(((xbd->dw[1] >> 8) & 0xFFu) == 0u && (xbd->dw[1] & 0xFFu) == 1u);                                                 // disable, PHY B
    CHECK((eb->dw[1] & 0xFFu) == 1u && (eb->dw[1] & ~0xFFu) == (ec->dw[1] & ~0xFFu) && eb->dw[2] == ec->dw[2]);               // DIGB
    for (uint32_t id = N48DM_TPL_PCLK_OTG1B_ON; id <= N48DM_TPL_DIGB_SETUP_DVI; ++id) {
        uint32_t slot[N48DM_SLOT_DWORDS], back = 0;
        n48dm_tpl_slot(slot, n48dm_tpl_get(id));
        CHECK(n48dm_tpl_slot_check(slot) == 0u);
        CHECK(n48dm_tpl_unarg(n48dm_tpl_arg(id), &back) == 0u && back == id);
        CHECK(n48dm_tpl_mona_route(id) == 2 && n48dm_tpl_mona_held_refuses(id) && !n48dm_tpl_held_refuses(id));
    }
    CHECK(n48dm_tpl_arg(N48DM_TPL_PCLK_OTG1B_ON) == 0x10314c5054ull && n48dm_tpl_arg(N48DM_TPL_PHYB_ENABLE_DVI) == 0x12314c5054ull && n48dm_tpl_arg(N48DM_TPL_DIGB_SETUP_DVI) == 0x14314c5054ull);
    for (uint32_t id = N48DM_TPL_PCLK_OTG1_ON; id <= N48DM_TPL_DIGC_SETUP_DVI; ++id) CHECK(n48dm_tpl_mona_route(id) == 1);
    CHECK(n48dm_tpl_mona_route(N48DM_TPL_PCLK_OTG2_ON) == 0 && n48dm_tpl_mona_route(N48DM_TPL_PCLK_OTG3_ON) == 0);

    // ---- 5. the boot decision on the tester's table (issue #15 log: hot-plug pins 0x101, back ends lit 1/0/0, exchange 1<->0 ON)
    using namespace n48ports;
    const Table n44 = parse("DisplayPort/3113/211e/0/1,HDMI-A/320c/221e/1/2,HDMI-A/330c/2120/2/3");
    const HdmiChoice ch = pick_hdmi_second(n44, 0x00000101u, 0);
    CHECK(route_b(n44.port[1]) && !route_b(n44.port[2]) && !route_b(n44.port[0]));
    CHECK(route_b_ok(n44, ch, true, 0u, 0u, false, 0x1u, true) == RouteB::Ok);
    CHECK(route_b_ok(n44, ch, true, 0u, 0u, false, 0x1u, false) == RouteB::Off);
    CHECK(route_b_ok(n44, ch, true, 0u, 0u, false, 0x3u, true) == RouteB::Busy);
    CHECK(route_b_ok(n44, ch, false, 1u, 1u, false, 0x1u, true) == RouteB::NoExchange);
    CHECK(route_b_ok(n44, ch, true, 0u, 2u, false, 0x1u, true) == RouteB::Irregular);
    CHECK(route_b_ok(n44, ch, true, 0u, 0u, true, 0x1u, true) == RouteB::Irregular);
    CHECK(route_b_ok(n44, pick_hdmi_second(n44, 0x00010001u, 0), true, 0u, 0u, false, 0x1u, true) == RouteB::NotPicked);   // on PHY C: route C's
    CHECK(route_b_ok(n44, pick_hdmi_second(n44, 0x00000100u, 1), true, 0u, 0u, false, 0x2u, true) == RouteB::NotPicked);   // DP off: PHY B is the main display
    const Table n48 = parse("DisplayPort/3113/211e/0/1,DisplayPort/3213/221e/1/2,DisplayPort/3313/2120/2/3,HDMI-A/340c/2220/3/4");
    CHECK(route_b_ok(n48, pick_hdmi_second(n48, 0x01000001u, 1), true, 0u, 0u, false, 0x1u, true) == RouteB::NotPicked);   // RX 9070 XT: never

    // ---- 6. (tester report 2026-12-16) ONE route object in the kext: the first 0.1.173 had `inline uint32_t gN48d2MonaRoute`, which the kext build gave every
    //      translation unit a private copy of (no external symbol): the native boot set route B, the DMUB glue read route C and refused template 16.
    if (argc > 1) {
        const std::string src = argv[1], d2 = slurp(src + "/dcn/navi48_disp2.h"), dcn = slurp(src + "/dcn/navi48_dcn.cpp");
        CHECK(!d2.empty() && !dcn.empty());
        CHECK(count(d2, "\ninline uint32_t gN48d2MonaRoute") == 0u);      // a declaration at the start of a line (the comment above it names the old one)
        CHECK(count(d2, "#ifdef KERNEL\nextern uint32_t gN48d2MonaRoute;\n#else\nstatic uint32_t gN48d2MonaRoute") == 1u);
        CHECK(count(dcn, "\nuint32_t gN48d2MonaRoute = N48D2_ROUTE_C;") == 1u && count(dcn, "#ifdef KERNEL\nuint32_t gN48d2MonaRoute") == 1u);
        unsigned defs = 0;      // nowhere else in the kext sources
        for (const char *f : { "/Navi48Bringup.cpp", "/Navi48BringupNativeBoot.inc", "/Navi48DisplayNub.cpp", "/dcn/navi48_rx4_hdmi_plan.cpp", "/Navi48BringupAccelExperiment.inc" })
            defs += count(slurp(src + f), "uint32_t gN48d2MonaRoute");
        CHECK(defs == 0u);
        // ---- 7. (tester report 2026-12-16 19:36) every route-B hardware step passed; fbpublish read the EDID over line 2 (PHY C's) and got a NACK.
        //      On route B the EDID is on DDC line 1 ("EDID,DDC1"), allowed ONLY while route B is set.
        const std::string nub = slurp(src + "/Navi48DisplayNub.cpp");
        CHECK(count(nub, "const uint32_t edidLine = routeB ? 1u : (index == N48_DISP_INDEX && ::n48d2_monb_on_c) ? 2u : geom.ddcLine;") == 1u && count(nub, "n48dcn::fbEdid(edidLine, edid)") == 1u && count(nub, "n48dcn::fbEdid(geom.ddcLine") == 0u);
        CHECK(count(nub, "routeB ? \"EDID,DDC1\"") == 1u);
        CHECK(count(dcn, "const bool line1 = ddcLine == 1u && n48d2_mona_route() == N48D2_ROUTE_B;") == 1u && count(dcn, "n48dr::ddc_read_ex(env, ddcLine, block, line1)") == 1u);
    } else { std::printf("FAIL hdmib_route_test: no source directory argument\n"); ++bad; }
    {   // the DDC plan: line 1 only with allowLine1; lines 2 / 3 as always; 0 never
        n48dr_plan pl;
        CHECK(n48dr_plan_ddc(1u, 0u, &pl) == N48DR_BAD_ARG && n48dr_plan_ddc(0u, 0u, &pl) == N48DR_BAD_ARG);
        CHECK(n48dr_plan_ddc(2u, 0u, &pl) == 0u && n48dr_plan_ddc(3u, 1u, &pl) == 0u);
        CHECK(n48dr_plan_ddc_ex(1u, 0u, &pl, 1) == 0u && n48dr_plan_ddc_ex(1u, 1u, &pl, 1) == 0u);
        CHECK(n48dr_plan_ddc_ex(1u, 0u, &pl, 0) == N48DR_BAD_ARG && n48dr_plan_ddc_ex(0u, 0u, &pl, 1) == N48DR_BAD_ARG && n48dr_plan_ddc_ex(4u, 0u, &pl, 1) == N48DR_BAD_ARG);
        n48dr_plan a, b; n48dr_plan_ddc_ex(1u, 1u, &a, 1); n48dr_plan_ddc(2u, 1u, &b);
        CHECK(std::memcmp(&a, &b, sizeof a) == 0);      // the same bus transactions as line 2: only the line differs
    }
    {   // the overlap rule with the HDMI rows' large buffers; the numbers are an RX 9060 XT report's (1 Jan 2027: the native boot stopped at disp2b-plane)
        const uint64_t dp0 = 0x8000000000ull, a = 0x8002040000ull, b2 = 0x8004370000ull, big = 0x2330000ull, small = N48D2_BUF_BYTES;
        const uint64_t dp = n48d2_dp_surface_bytes(1919u, 1080u << 16 | 1920u);
        CHECK(dp == 8323072ull);
        CHECK(!n48d2_surface_overlaps_n(dp0, a, dp, big) && !n48d2_surface_overlaps_n(dp0, b2, dp, big));      // 0.1.227 said "overlaps" for the first
        CHECK(n48d2_surface_overlaps_n(dp0, a, 0u, big));                                                       // not judged yet: as large as ours
        CHECK(n48d2_surface_overlaps_n(dp0, a, N48D2_DP_FALLBACK_BYTES, big));                                 // implausible reads: 64 MiB
        CHECK(n48d2_surface_overlaps_n(dp0, a, n48d2_dp_surface_bytes(3839u, 2400u << 16 | 3840u), big));      // a DP surface that really reaches the buffer
        CHECK(n48d2_surface_overlaps_n(a + big - 0x10000ull, a, dp, big) && !n48d2_surface_overlaps_n(a + big, a, dp, big));      // above the buffer: inside it or not
        CHECK(n48d2_surface_overlaps_n(a - dp + 0x10000ull, a, dp, big) && !n48d2_surface_overlaps_n(a - dp, a, dp, big));        // below: exactly the DP's own size
        CHECK(!n48d2_surface_overlaps_n(dp0, a, dp, small) && !n48d2_surface_overlaps_n(dp0, 0u, dp, big));
        CHECK(n48d2_surface_overlaps_n(a - small + 0x10000ull, a, 1u, big));                                    // never less than a 1080p frame
    }
    std::printf("%s: %d checks, %d failed\n", bad ? "FAILED" : "hdmib_route_test: all passed", checks, bad);
    return bad ? 1 : 0;
}
