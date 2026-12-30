#pragma once
// The main DisplayPort monitor on HBR3 when a refresh rate needs it (issue #46). Written and first run by natsukiro on an RX 9070 XT with a Dell
// AW3423DWF at 157 Hz; made general here: what counts is what the monitor says it can do (DPCD, EDID), not its name.
//
// The firmware often trains HBR2 x 4 (17.28 Gbit/s) although card and monitor can do HBR3 x 4 (25.92). The boot link stays as it is; it is
// trained again only when macOS selects a rate that HBR2 does not carry at the stream's depth, and trained back when a lower one is selected.
// One display on the card, physical connector B, no DSC. Shared by early boot, the rate service and host tests. No IO.
#include "../vendor/rx4darwin/edid.hpp"
#include <stdint.h>
namespace n48hbr3 {
enum Level : uint32_t { Off = 0, Inspect = 1, Trial = 2 };
constexpr uint32_t H2 = 540000, H3 = 810000, Lanes = 4;
constexpr uint32_t MinDisp = 900000, MinDpp = 900000;
constexpr uint8_t Band2 = 0x14, Band3 = 0x1e;
// kHz of pixel clock four lanes carry at a depth: 8b/10b, RGB
constexpr uint32_t linkMax(uint32_t linkKhz, uint32_t bpc) { return bpc ? uint32_t(uint64_t(linkKhz) * Lanes * 8 / (3 * bpc)) : 0; }
// The fastest row: HBR3 x 4 at 10 bpc. The 900 MHz clock floors carry it as well (the display clock needs 1.5 % more than the pixel clock); a
// faster 8 bpc row (1000 MHz and more) would need higher floors, which nobody has run.
constexpr uint32_t MaxPixel = 864000;
constexpr bool depthOk(uint32_t bpc) { return bpc == 8 || bpc == 10; }
constexpr bool needs(uint32_t pixKhz, uint32_t bpc) {
    return depthOk(bpc) && pixKhz > linkMax(H2, bpc) && pixKhz <= linkMax(H3, bpc) && pixKhz <= MaxPixel;
}
constexpr uint32_t pitch(uint32_t width) { return (width + 63u) & ~63u; }      // pixels; the firmware's linear surface
constexpr bool measuredFloor(uint32_t khz) {
    // 4500 MHz VCO, DCN divider IDs 20 / 19. Reject other quantization.
    return khz == 900000u || khz == 947368u;
}
constexpr bool clocks(uint32_t disp, uint32_t dpp) {
    return measuredFloor(disp) && measuredFloor(dpp);
}
constexpr bool route(uint32_t level, bool navi48, bool directB, unsigned dpSinks,
                     bool otherOutput, bool resume, uint64_t row) {
    return (level == Inspect || level == Trial) && navi48 && directB && dpSinks == 1 &&
           !otherOutput && !resume && row != 0 && row <= 4u * 4096u && (row & 255u) == 0;
}
constexpr bool linkFits(uint32_t pixKhz, uint32_t khz, uint32_t lanes) {
    return khz == H3 && lanes == Lanes && pixKhz != 0 && pixKhz <= MaxPixel;
}
constexpr bool qualifiedDpcd(const uint8_t *base, const uint8_t *ext) {
    // Many sinks advertise only HBR2 in DPCD 00000h (the AW3423DWF does). 0000Eh bit 7
    // selects the extended receiver caps at 02200h, which advertise HBR3.
    if (!base || base[0] < 0x12 || base[0] > 0x14 || (base[14] & 0x7f) > 4) return false;
    const uint8_t *p = (base[14] & 0x80) ? ext : base;
    return p && p[0] == 0x14 && p[1] == Band3 && (p[2] & 0x9f) == 0x84 &&
           (p[3] & 0x80) && (p[6] & 1u) && (p[14] & 0x7f) <= 4;
}
// The whole EDID is there and every block of it is good.
inline bool edidOk(const uint8_t *e, unsigned len) {
    if (!e || len < 128 || len > 1024 || len % 128 || !Edid::baseBlockValid(e, len) || !(e[20] & 0x80) || e[126] != len / 128 - 1) return false;
    for (unsigned i = 128; i < len; i += 128) if (!Edid::blockChecksumOk(e + i)) return false;
    return true;
}
// The one monitor with a rate of its own here: the Dell AW3423DWF lists 165 Hz, which HBR3 carries at 8 bpc only. natsukiro runs it at 157 Hz with 10 bpc.
inline bool aw3423dwf(const uint8_t *e, unsigned len) {
    if (!edidOk(e, len) || len != 384 || e[8] != 0x10 || e[9] != 0xac || e[10] != 0x16 || e[11] != 0xa2) return false;
    const uint8_t *cta = e + 128;
    if (cta[0] != 2 || cta[1] < 3 || cta[2] < 4 || cta[2] > 127) return false;
    bool pq=false, wide=false;
    for (unsigned i=4; i<cta[2];) {
        const unsigned n=cta[i]&31u, tag=cta[i++]>>5;
        if (n>cta[2]-i) return false;
        if (tag==7 && n>=3 && cta[i]==6 && (cta[i+1]&4) && (cta[i+2]&1)) pq=true;
        if (tag==7 && n>=3 && cta[i]==5 && (cta[i+1]&0x80)) wide=true;
        i+=n;
    }
    Edid::DetailedTiming b{};
    return pq && wide && Edid::preferredTiming(e,len,b) && !b.interlaced &&
           b.hActive==3440 && b.vActive==1440 && b.pixelClockKHz==319750 &&
           b.hTotal()==3600 && b.vTotal()==1481;
}
inline Edid::DetailedTiming aw157() {
    // DisplayID type I from the CachyOS override, offset 0x11c:
    // 404f01006f0d4f0007801f009f05700062000700. +HSync, -VSync.
    Edid::DetailedTiming t{};
    t.hActive=3440; t.hBlank=80; t.hSyncOffset=8; t.hSyncWidth=32;
    t.vActive=1440; t.vBlank=113; t.vSyncOffset=99; t.vSyncWidth=8;
    t.hSyncPositive=true; t.vSyncPositive=false;
    t.pixelClockKHz=858250;
    return t;
}
constexpr bool lanesOk(const uint8_t *s) {
    return s && s[0]==0x77 && s[1]==0x77 && s[2]!=255 && (s[2]&1u);
}
// The rows that run on HBR3, one bit per rate id (1..15).
constexpr bool liveMode(uint32_t id, uint32_t mask) { return id != 0 && id < 32 && ((mask >> id) & 1u); }
constexpr uint32_t clockFor(uint32_t id, uint32_t mask, uint32_t boot) { return liveMode(id, mask) ? H3 : boot; }
static_assert(linkMax(H2, 10) == 576000 && linkMax(H3, 10) == 864000 && linkMax(H2, 8) == 720000 && linkMax(H3, 8) == 1080000, "8b/10b, four lanes");
static_assert(needs(604250, 10) && !needs(604250, 8) && needs(858250, 10) && needs(858250, 8) && !needs(576000, 10) && !needs(1019280, 8) && !needs(604250, 0), "which rows need HBR3");
static_assert(pitch(2560) == 2560 && pitch(3440) == 3456 && pitch(1920) == 1920, "surface pitch");
static_assert(liveMode(3, 8) && !liveMode(2, 8) && !liveMode(0, 1) && clockFor(3, 8, H2) == H3 && clockFor(1, 8, H2) == H2, "rows by id");
} // namespace n48hbr3
