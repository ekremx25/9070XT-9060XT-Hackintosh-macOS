// XFX Swift RX 9070 XT (issue report, 23 Dec 2026, kernel 0.1.192): the VBIOS gives DisplayPort transmitters A / B / C the AUX lines 2 / 1 / 0. A 2560x1080 monitor on PHY A is the
// (foreign) main display, a Samsung 4K monitor sits on the HDMI port (PHY D, DDC line 3, EDID read) and stayed dark: the boot HDMI stage was refused on such a board.
// Proven here: the stage's result cannot depend on the AUX lines.
//   1. the port exchange of this board (port 0, AUX line 2) and of a regular board with its monitor on the same transmitter (port 0, AUX line 0) differ ONLY in the DP_AUX blocks,
//      the DDC pads of DisplayPort lines 0..2 and the AUX_CTRL_5 / AUX_CONTROL values;
//   2. no register the stage reads or writes, on any of its lists, is one of those; what it writes is not exchanged at all (OTG2 / DIG3 / PHY D);
//   3. its firmware commands name PHY D / hot-plug 4 / DIGD and its EDID line is DDC3: never exchanged;
//   4. the glue: the HDMI stage no longer asks for regular lines, the second DISPLAYPORT display still does.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include "navi48_disp2.h"
#include "navi48_dmubcmd.h"
#include "n48_portswap_pure.h"
#include "n48_ports_pure.h"
static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; if (bad < 40) std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static std::string slurp(const std::string &p) { std::ifstream f(p); std::stringstream b; b << f.rdbuf(); return b.str(); }
static unsigned count(const std::string &s, const std::string &k) { unsigned n = 0; for (size_t i = s.find(k); i != std::string::npos; i = s.find(k, i + 1)) ++n; return n; }

static const uint32_t kSeg1 = 0xc0u, kSeg2 = 0x34c0u;
static uint32_t xfxA(uint32_t a) { return n48port::addr(0u, 2u, kSeg1, kSeg2, a); }
static uint32_t regA(uint32_t a) { return n48port::addr(0u, 0u, kSeg1, kSeg2, a); }
static uint32_t xfxV(uint32_t a, uint32_t v) { return n48port::value(0u, 2u, kSeg1, kSeg2, a, v); }
static uint32_t regV(uint32_t a, uint32_t v) { return n48port::value(0u, 0u, kSeg1, kSeg2, a, v); }
static const uint32_t kVal[] = { 0u, 1u, 0x100u, 0x200u, 0x111u, 0x211u, 0x10000000u, 0x00100000u, 0x00200000u, 0x1000u, 0x2000u, 0x4000u, 0x01000001u, 0x12345678u, 0x7fffffffu, 0xfffffffeu };
static bool sameVal(uint32_t a) { for (uint32_t v : kVal) if (xfxV(a, v) != regV(a, v)) return false; return true; }
static bool auxReg(uint32_t a) {      // the only registers the AUX line decides about
    if (a < kSeg2) return false;
    const uint32_t o = a - kSeg2;
    return (o >= 0x16b2u && o < 0x16b2u + 3u * 0x1cu) || (o >= 0x28d0u && o < 0x28d0u + 3u * 4u) || o == n48port::kAuxCtrl5;
}
static uint32_t seen = 0, written = 0;
static void read_(uint32_t a) { ++seen; CHECK(!auxReg(a)); CHECK(xfxA(a) == regA(a) && sameVal(a)); }
static void write_(uint32_t a, uint32_t v) { ++written; read_(a); CHECK(xfxA(a) == a && xfxV(a, v) == v); }
static void list(const n48d2_step *s, uint32_t n) {
    CHECK(n > 0u && n <= N48D2_MAX_STEPS);
    for (uint32_t i = 0; i < n && i < N48D2_MAX_STEPS; ++i) {
        if (n48d2_is_write(&s[i])) write_(s[i].abs, s[i].val); else read_(s[i].abs);
        if (s[i].cond_abs) read_(s[i].cond_abs);
    }
}

int main(int argc, char **argv) {
    // ---- 1. where the two exchanges differ
    unsigned diffA = 0, diffV = 0;
    for (uint32_t a = 0; a <= kSeg2 + 0x3000u; ++a) {
        if (xfxA(a) != regA(a)) { ++diffA; CHECK(auxReg(a)); }
        if (!sameVal(a)) { ++diffV; CHECK(auxReg(a)); }
        CHECK(xfxA(xfxA(a)) == a);
    }
    CHECK(diffA == 3u * (0x1cu + 4u) && diffV > 0u);                        // it does move the AUX lines: the check above is not vacuous
    // ---- 2. every register of the stage
    const uint32_t M = N48D2_INST_MONB; const uint64_t mc = 0x8001000000ull;
    n48d2_step s[N48D2_MAX_STEPS + 2];
    list(s, n48d2_build_i(M, N48D2_OP_TIMING, s)); list(s, n48d2_build_i(M, N48D2_OP_CONNECT, s)); list(s, n48d2_build_i(M, N48D2_OP_OFF, s));
    list(s, n48d2_build_plane_a_i(M, s, mc)); list(s, n48d2_build_plane_b_i(M, s)); list(s, n48d2_build_plane_c_i(M, s, mc)); list(s, n48d2_build_plane_d_i(M, s, mc));
    list(s, n48d2_build_plane_e_i(M, s)); list(s, n48d2_build_plane_rec2_i(M, s)); list(s, n48d2_build_plane_lock_i(M, s)); list(s, n48d2_build_plane_unlock_i(M, s)); list(s, n48d2_build_planeoff_i(M, s));
    for (uint32_t a : n48d2_allowed2) write_(a, 0x12345678u);
    for (uint32_t a : n48d2_allowed2p) write_(a, 0x12345678u);
    for (uint32_t a : n48d2_rec_regs) read_(a);
    for (const auto &m : n48d2_mirror0) { read_(m.src); write_(m.dst, m.expect); }
    for (uint32_t a : n48d2_dp_regs) read_(a);                              // the main display's registers it watches: the same ones as on a regular board
    CHECK(seen > 250u && written > 150u);
    // ---- 3. firmware commands and the EDID line
    for (uint32_t id : { (uint32_t)N48DM_TPL_PCLK_OTG2_ON, (uint32_t)N48DM_TPL_PHYD_ENABLE_DVI, (uint32_t)N48DM_TPL_DIGD_SETUP_DVI }) CHECK(n48dm_tpl_get(id) != nullptr);
    CHECK((n48dm_tpl_get(N48DM_TPL_PHYD_ENABLE_DVI)->dw[1] & 0xffu) == 3u && (n48dm_tpl_get(N48DM_TPL_PHYD_ENABLE_DVI)->dw[3] & 0xffu) == 4u && (n48dm_tpl_get(N48DM_TPL_DIGD_SETUP_DVI)->dw[1] & 0xffu) == 3u);
    CHECK(n48port::dmub_phy(0u, 3u) == 3u && n48port::dmub_hpd(0u, 4u) == 4u);
    for (uint32_t o = 0x28dcu; o < 0x28e0u; ++o) CHECK(xfxA(kSeg2 + o) == kSeg2 + o);      // DC_GPIO_DDC4: the HDMI connector's pad
    for (uint32_t v : kVal) CHECK(((xfxV(kSeg2 + n48port::kHpdY, v) ^ v) & 0xff000000u) == 0u);      // the HDMI hot-plug pin
    // ---- 4. the glue
    if (argc > 1) {
        const std::string nb = slurp(std::string(argv[1]) + "/Navi48BringupNativeBoot.inc");
        const size_t at = nb.find("const bool foreignHdmi = "), end = nb.find("// HDMI40-BEGIN", at);
        CHECK(at != std::string::npos && end != std::string::npos && nb.substr(at, end - at).find("gPortsIrregular") == std::string::npos);
        CHECK(count(nb, "const bool dp2Allowed = nb_dp2_on() && (!foreign || foreignSecond) && !amdgpu::gPortsIrregular;") == 1u);      // a second DisplayPort display: still refused here
        CHECK(nb.find("dp2Allowed, foreign, nb_nvram_u32(\"navi48-dp2hdmi\")") != std::string::npos);      // so the HDMI display is not put on that display's slot either
    } else { std::printf("FAIL no source directory argument\n"); ++bad; }
    std::printf("%s: %d checks, %d failed (%u registers, %u written)\n", bad ? "FAILED" : "irregular_hdmi_test: all passed", checks, bad, seen, written);
    return bad ? 1 : 0;
}
