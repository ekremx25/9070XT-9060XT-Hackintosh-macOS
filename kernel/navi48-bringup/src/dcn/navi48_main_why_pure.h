// (issue #15) WHY a timing of the main display's EDID is not in its rate list. Pure. No I/O.
// The table builder (n48dp2m::build_modes_core) drops a timing silently when the trained link cannot carry it or when the display model
// does not plan it with the clocks the card runs. A 1920x1080 310 Hz monitor on an RX 9060 XT (DISPCLK 620.689 MHz, HBR2 x 4) listed
// 240 Hz as its top rate and the log said nothing about 310. This names the reason and, for the display clock, the floor that carries it:
// the Navi 44 floor is asked with NVRAM navi48-n44dispmhz (600 .. 750 MHz, amd/kernel_smu_704_boot.inc) and the card runs at or above it
// (600 asked gave 620.689 MHz on the tester's card; which step it picks for another value is the firmware's, so the log reads the clock back).
#ifndef N48_MAIN_WHY_PURE_H
#define N48_MAIN_WHY_PURE_H
#include <stdint.h>
#include "navi48_dp2_modes_pure.h"
#include "navi48_dp2_hdmi_rate_pure.h"
#include "navi48_main_depth_pure.h"
namespace n48mainwhy {
enum class Why : uint32_t { Link = 1, Clock = 2, Model = 3 };
// linkMax = what the link carries at the lowest depth the rate list may use (8 bpc, or the firmware's depth with NVRAM navi48-mainnodepth=1)
constexpr Why why(uint32_t pixKhz, uint32_t linkMaxKhz, uint32_t dispKhz) {
    return pixKhz > linkMaxKhz ? Why::Link : !n48dp2hr::disp_carries(pixKhz, true, dispKhz) ? Why::Clock : Why::Model;
}
constexpr const char *why_name(Why w) {
    return w == Why::Link ? "the link the firmware trained does not carry it" : w == Why::Clock ? "the display clock the card runs is too low" : "the display model does not plan it with these clocks";
}
// The NVRAM navi48-n44dispmhz value that makes the card run at least needKhz: the MHz it asks (600 .. 750). 0 = beyond the switch's range.
constexpr uint32_t n44_floor_mhz(uint32_t needKhz) {
    const uint32_t mhz = (needKhz + 999u) / 1000u;
    return mhz <= 600u ? 600u : mhz <= 750u ? mhz : 0u;
}
static_assert(n44_floor_mhz(n48dp2hr::disp_need_khz(554110u)) == 600u && n44_floor_mhz(700000u) == 700u && n44_floor_mhz(751000u) == 0u, "the floor switch");
// Every timing of size w x h the rate list reads (the base block, the first CTA block, and with wide the DisplayID / later CTA blocks: the
// sources of build_modes_core's first pass, in its order). fn(timing).
template <class Fn>
inline void for_each_size_timing(const uint8_t *edid, uint32_t len, uint32_t w, uint32_t h, bool wide, Fn fn) {
    auto take = [&](const Edid::DetailedTiming &t) { if (!t.interlaced && t.pixelClockKHz && t.hActive == w && t.vActive == h) fn(t); };
    Edid::BaseInfo base{};
    if (!edid || len < Edid::BlockSize || !Edid::parseBaseBlock(edid, len, base)) return;
    for (size_t i = 0; i < base.dtdCount && i < 4u; ++i) take(base.dtds[i]);
    Edid::CtaCaps cta{};
    if (!(len < 2u * Edid::BlockSize || base.extensionCount < 1u || !Edid::blockChecksumOk(edid + Edid::BlockSize) || !Edid::parseCtaBlock(edid + Edid::BlockSize, cta))) {
        for (size_t i = 0; i < cta.dtdCount && i < Edid::MaxCtaDtds; ++i) take(cta.dtds[i]);
        for (size_t i = 0; i < cta.vicCount && i < 32u; ++i) { Edid::DetailedTiming t{}; if (Edid::vicTiming(cta.vics[i], t)) take(t); }
    }
    if (wide) n48edidw::for_each_more(edid, len, [&](const Edid::DetailedTiming &t, uint32_t, uint32_t) { take(t); });
}
}   // namespace n48mainwhy
#endif
