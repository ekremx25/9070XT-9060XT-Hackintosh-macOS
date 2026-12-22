// d29: the picture of the second DisplayPort display around its HDR packet (navi48_hdr2_look_pure.h) and the order of the operations in the sources. No hardware.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include "../src/dcn/navi48_hdr2_look_pure.h"
using namespace n48hdr2look;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
static std::string slurp(const char *p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
int main() {
    const uint64_t s = 1000000000ull, t = 30u * s; const uint32_t viv = 112u | (112u << 16);
    // the login screen: HDR10 selected at t, the packet on 5 s later
    CHECK(decide(true, true, false, t, t, viv) == Look::Muted && decide(true, true, false, t + 5u * s, t, viv) == Look::Muted);
    CHECK(decide(true, true, true, t + 5u * s, t, viv) == Look::Vivid && decide(true, true, true, t + 5u * s, t, kIdentity) == Look::Plain);
    CHECK(decide(true, true, false, t + kMuteMaxNs, t, viv) == Look::Plain);      // never black for ever
    CHECK(decide(true, true, false, t, 0u, viv) == Look::Plain && decide(true, true, false, t - 1u, t, viv) == Look::Plain);
    CHECK(decide(true, false, false, t, 0u, viv) == Look::Plain && decide(true, false, true, t, 0u, viv) == Look::Plain);      // SDR: no matrix, also while the packet still runs out
    CHECK(decide(false, true, true, t, t, viv) == Look::Plain && decide(false, true, false, t, t, viv) == Look::Plain);        // not the 4K engine's display
    CHECK(key_of(Look::Muted, viv) == kMuteKey && (kMuteKey >> 16) == 0u && key_of(Look::Vivid, viv) == viv && key_of(Look::Plain, viv) == kIdentity);
    CHECK(mpcc_mask(false) == 2u && mpcc_mask(true) == 10u);                      // never MPCC0 (the main display)
    CHECK(tick_ms(true, true, false, t, t) == 100u && tick_ms(true, true, true, t, t) == 500u && tick_ms(true, false, false, t, 0u) == 500u && tick_ms(true, true, false, t + kMuteMaxNs, t) == 500u);
    // sources: a real operation holds the remap off before it waits for a running look; a round that only may start keeps the black picture
    const std::string vrr = slurp("src/dcn/navi48_vrr.inc"), want = slurp("src/dcn/navi48_dp_want_runtime.inc"), sx = slurp("src/dcn/navi48_dcn_scanx.inc"), h = slurp("src/dcn/navi48_dp2_hdr.inc");
    const size_t f = vrr.find("static void vrrSuspendPipe("), a = vrr.find("dp2HdrKeyHold(true)", f), b = vrr.find("vrrOpWait();", f), c = vrr.find("dp2HdrSuspend(why, mayStart);", f);
    CHECK(f != std::string::npos && a < b && b < c && c != std::string::npos);
    size_t n = 0; for (size_t p = 0; (p = want.find("may start\",true);", p)) != std::string::npos; ++p) ++n;
    CHECK(n == 2u);
    CHECK(sx.find("gDpBootRound") < sx.find("navi48_dp2_freeze_copy(src, A"));    // the login's HDR frame is not frozen into A
    CHECK(sx.find("A != src && !ten) ok = navi48_dp2_freeze_copy(src, A") != std::string::npos);    // d32: nor any 10-bit frame (the round scans A as ARGB8888)
    CHECK(h.find("hdr2LookPacket();\n\tif (::now_ns() < __atomic_load_n(&gHdr2KeyHoldUntil") != std::string::npos);
    if (!bad) puts("hdr2_look_test: ok");
    return bad != 0;
}
