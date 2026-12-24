// 0.1.198: undervolt and a lower power limit for RDNA4, asked for in NVRAM and applied at every start (0.1.199: and while the system runs,
// n48_tune_live_pure.h, with the same limits).
// Pure: no kernel, no IO. Host test tests/uni/tune_test.cpp. The idea of the setting is LACT's (github.com/ilya-zlobintsev/LACT, MIT; no code of
// it is used); the table fields and their meaning are Linux's smu_v14_0_2 (PP_OD_EDIT_VDDGFX_OFFSET, OverDriveTable_t, smu14_driver_if_v14_0.h).
//
// What it allows, in the SAME single OverDrive upload as the fan settings (n48_fan_pure.h):
//   - a negative GFX voltage offset     (FeatureCtrlMask bit 0, VoltageOffsetPerZoneBoundary[0..5], mV, all six zones the same as Linux writes it)
//   - a lower socket power limit        (FeatureCtrlMask bit 3, Ppt, per cent of the board's own limit)
//   - a lower highest GPU clock         (0.1.200: FeatureCtrlMask bit 8, GfxclkFoffset, MHz)
// What it never does: a higher voltage, a higher power limit, a higher clock, any memory clock (the 160 Hz displays hold it), any thermal limit.
//
// The board's own OverDriveLimits (located by n48fan::locateLimits) bound all three; this driver's floor on top: kMaxUvMv, kMaxPptCut, kMaxClkCut.
//
// The run marker (NVRAM navi48-tune-run). An undervolt that is too deep hangs or restarts the Mac, possibly before anyone can take it back:
//   "1"  a start with the tuning is running (written and read back BEFORE the upload: no marker, no tuning)
//   "0"  that session ended with a normal restart / shut down
//   "2"  held: a start found "1" (the last tuned session did not end normally), the GPU hung, or the firmware did not take the table.
// Held = the card runs at its stock settings until the user saves the setting again (RDNA4 Control writes "0").
#pragma once
#include "n48_fan_pure.h"

namespace n48tune {

constexpr uint32_t BitVf = 0, BitPpt = 3, BitClk = 8, Zones = 6;
constexpr uint32_t OdVolt = 4, OdClk = 24, OdPpt = 36;       // OverDriveTable_t
constexpr uint32_t LimVolt = 4, LimClk = 20, LimPpt = 32;    // OverDriveLimits_t
constexpr uint32_t kMaxUvMv = 120, kMaxPptCut = 30, kMaxClkCut = 500;

inline int16_t s16(const uint8_t *p) { return int16_t(n48fan::u16(p)); }
inline void put16(uint8_t *p, int v) { const uint16_t u = uint16_t(int16_t(v)); p[0] = uint8_t(u); p[1] = uint8_t(u >> 8); }

enum class Reason : uint32_t { None, NoRequest, Format, Limits, Unsupported, Range, Od, Held, Marker, Firmware };
inline const char *reasonName(Reason r) {
    switch (r) {
    case Reason::None: return "ok"; case Reason::NoRequest: return "no request"; case Reason::Format: return "setting malformed";
    case Reason::Limits: return "board limits not found"; case Reason::Unsupported: return "not supported by this board";
    case Reason::Range: return "outside the limits"; case Reason::Od: return "the card's current table is not at its stock values";
    case Reason::Held: return "held: the last tuned session did not end normally"; case Reason::Marker: return "the run marker could not be written";
    case Reason::Firmware: return "held: the power firmware did not take it";
    }
    return "?";
}

struct Request {
    uint32_t uvMv = 0;       // millivolts BELOW stock
    uint32_t pptCut = 0;     // per cent BELOW the board's power limit
    uint32_t clkCut = 0;     // MHz the highest GPU clock is BELOW stock (0.1.200)
    bool any() const { return uvMv != 0 || pptCut != 0 || clkCut != 0; }
};

// "mV:percent" or "mV:percent:MHz", all as positive reductions, decimal, at most three digits ("50:10", "50:10:100"). Anything else: Format, and
// no request.
inline Reason parse(const char *s, size_t len, Request &r) {
    r = Request{};
    if (!s) return Reason::Format;
    while (len && s[len - 1] == '\0') --len;      // NVRAM strings may carry their terminator
    uint32_t v[3]{}; size_t i = 0;
    for (int k = 0; k < 3; ++k) {
        uint32_t digits = 0;
        while (i < len && s[i] >= '0' && s[i] <= '9') { v[k] = v[k] * 10 + uint32_t(s[i] - '0'); ++i; if (++digits > 3) return Reason::Format; }
        if (!digits) return Reason::Format;
        if (k == 0 && i >= len) return Reason::Format;
        if (k == 1 && i == len) break;                 // the two-part form of 0.1.198
        if (k < 2) { if (s[i] != ':') return Reason::Format; ++i; }
    }
    if (i != len) return Reason::Format;
    r.uvMv = v[0]; r.pptCut = v[1]; r.clkCut = v[2];
    return r.any() ? Reason::None : Reason::NoRequest;
}

struct Limits {
    bool valid = false, volt = false, ppt = false, clk = false;
    int voltMin = 0, voltMax = 0, pptMin = 0, pptMax = 0, clkMin = 0, clkMax = 0;
};
// From the pair n48fan located. The voltage range is the tightest over the six zones; a range that is not "some below zero, at most a little
// above" is no range at all.
inline Limits limits(const n48fan::Limits &f, const uint8_t *combo) {
    Limits l;
    if (!f.valid || !combo) return l;
    const uint8_t *mn = combo + f.offset, *mx = mn + n48fan::LimitsBytes;
    l.valid = true;
    l.voltMin = s16(mn + LimVolt); l.voltMax = s16(mx + LimVolt);
    for (uint32_t i = 1; i < Zones; ++i) {
        const int a = s16(mn + LimVolt + 2 * i), b = s16(mx + LimVolt + 2 * i);
        if (a > l.voltMin) l.voltMin = a;
        if (b < l.voltMax) l.voltMax = b;
    }
    l.pptMin = s16(mn + LimPpt); l.pptMax = s16(mx + LimPpt);
    l.clkMin = s16(mn + LimClk); l.clkMax = s16(mx + LimClk);
    l.volt = ((f.mask >> BitVf) & 1u) && l.voltMin < 0 && l.voltMin >= -500 && l.voltMax >= 0 && l.voltMax <= 200;
    l.ppt = ((f.mask >> BitPpt) & 1u) && l.pptMin < 0 && l.pptMin >= -60 && l.pptMax >= 0 && l.pptMax <= 60;
    l.clk = ((f.mask >> BitClk) & 1u) && l.clkMin < 0 && l.clkMin >= -2000 && l.clkMax >= 0 && l.clkMax <= 2000;
    return l;
}
inline uint32_t maxUv(const Limits &l) { return !l.volt ? 0u : uint32_t(-l.voltMin) < kMaxUvMv ? uint32_t(-l.voltMin) : kMaxUvMv; }
inline uint32_t maxCut(const Limits &l) { return !l.ppt ? 0u : uint32_t(-l.pptMin) < kMaxPptCut ? uint32_t(-l.pptMin) : kMaxPptCut; }

inline uint32_t maxClk(const Limits &l) { return !l.clk ? 0u : uint32_t(-l.clkMin) < kMaxClkCut ? uint32_t(-l.clkMin) : kMaxClkCut; }

// The board's own power limit in watts (what 100 % is), for the reader of the setting; the firmware takes per cent. SocketPowerLimitAc[0] is the
// first word of CustomSkuTable_t and MsgLimits.Power[0][AC] (the most a message may ask for) stands before the limits pair: with the interface
// 0x33 firmware 832 bytes behind and 116 bytes before it (RX 9070 XT: 304 W, at most 340 W). Checked, not assumed: 0 = not shown.
constexpr uint32_t CustomSkuFromLimits = 832, MsgPowerBeforeLimits = 116;
inline uint32_t boardWatts(const n48fan::Limits &f, const uint8_t *combo, uint32_t bytes) {
    if (!f.valid || !combo || f.offset < MsgPowerBeforeLimits || f.offset + CustomSkuFromLimits + 40 > bytes) return 0;
    const uint8_t *c = combo + f.offset + CustomSkuFromLimits, *m = combo + f.offset - MsgPowerBeforeLimits;
    const uint32_t w = n48fan::u16(c), most = n48fan::u16(m);
    if (w < 80 || w > 600 || most < w || most > 2 * w || n48fan::u16(m + 2) < w) return 0;
    for (uint32_t i = 20; i < 24; i += 2) if (n48fan::u16(c + i) < 80 || n48fan::u16(c + i) > 125) return 0;      // TemperatureLimit[edge, hot spot] follow
    return w;
}

// `od` = this start's own export of the OverDrive table: the fields to change must be at stock (0), or something else already tuned the card.
inline Reason validate(const Request &r, const Limits &l, const uint8_t *od) {
    if (!r.any()) return Reason::NoRequest;
    if (!l.valid) return Reason::Limits;
    if (!od || !n48fan::plausibleOd(od)) return Reason::Od;
    if ((r.uvMv && !l.volt) || (r.pptCut && !l.ppt) || (r.clkCut && !l.clk)) return Reason::Unsupported;
    if (r.uvMv > maxUv(l) || r.pptCut > maxCut(l) || r.clkCut > maxClk(l)) return Reason::Range;
    for (uint32_t i = 0; i < Zones; ++i) if (s16(od + OdVolt + 2 * i) != 0) return Reason::Od;
    if (s16(od + OdPpt) != 0 || s16(od + OdClk) != 0) return Reason::Od;
    return Reason::None;
}

// Adds the validated request to a payload n48fan::build made (the firmware's own table + the fan fields): only these fields and their mask bits.
inline void add(const Request &r, uint8_t *out) {
    if (r.uvMv) { out[0] = uint8_t(out[0] | (1u << BitVf)); for (uint32_t i = 0; i < Zones; ++i) put16(out + OdVolt + 2 * i, -int(r.uvMv)); }
    if (r.pptCut) { out[0] = uint8_t(out[0] | (1u << BitPpt)); put16(out + OdPpt, -int(r.pptCut)); }
    if (r.clkCut) { out[1] = uint8_t(out[1] | (1u << (BitClk - 8))); put16(out + OdClk, -int(r.clkCut)); }
}
// What a payload / readback carries must never be above stock (the last look before the upload).
inline bool onlyLower(const uint8_t *od) {
    for (uint32_t i = 0; i < Zones; ++i) { const int v = s16(od + OdVolt + 2 * i); if (v > 0 || v < -int(kMaxUvMv)) return false; }
    const int p = s16(od + OdPpt), c = s16(od + OdClk);
    return p <= 0 && p >= -int(kMaxPptCut) && c <= 0 && c >= -int(kMaxClkCut);
}

// The run marker as a start finds it: '1' = the last tuned session did not end normally, '2' = already held. Anything unknown is held too.
enum class Start : uint32_t { None, Apply, Hold };
inline Start decide(bool request, const char *marker, size_t len) {
    if (!request) return Start::None;
    while (len && marker[len - 1] == '\0') --len;
    return len == 0 || (len == 1 && marker[0] == '0') ? Start::Apply : Start::Hold;
}
// What a normal restart / shut down writes over this session's "1": 0, or 2 when the GPU hung while the tuning was in force. '\0' = no write.
inline char finishMark(char written, bool inForce, bool hung) { return written != '1' ? '\0' : inForce && hung ? '2' : '0'; }

} // namespace n48tune
