// n48_ports_pure.h - 0.1.65 (ports step 1): the card's display ROUTE TABLE from its VBIOS, read only.
//
// RDNA4FB (0.0.41+) publishes "AtomBIOS,ConnectorRoutes" = one entry per VBIOS display path, comma separated:
//   <connector type name>/<connector objid hex>/<encoder objid hex>/<ddc line>/<hpd pin>
//   e.g. RX 9060 XT (Sapphire PULSE): "DisplayPort/3113/211e/0/1,HDMI-A/320c/221e/1/2,HDMI-A/330c/2120/2/3"
//        RX 9070 XT (this reference card): "DisplayPort/3113/211e/0/1,DisplayPort/3213/221e/1/2,DisplayPort/3313/2120/2/3,HDMI-A/340c/2220/3/4"
// From it this file derives, per connector, what the display code needs instead of the RX 9070 XT constants:
//   link  = the UNIPHY transmitter (PHY A..F = 0..5) from the encoder objid: ATOM object id 0x1E INTERNAL_UNIPHY (links A / B),
//           0x20 INTERNAL_UNIPHY1 (C / D), 0x21 INTERNAL_UNIPHY2 (E / F); the enum (objid bits 8..10) 1 / 2 picks the first / second
//           (Linux amdgpu_dm / bios_parser: transmitter = UNIPHY_A + 2 * (id - 0x1E or 0x20 ...) + enum - 1)
//   kind  = DP / HDMI / DVI / eDP / USB-C from the connector object id (low byte: 0x13 DisplayPort, 0x0C HDMI type A, 0x0D HDMI type B,
//           0x02/0x03/0x04 DVI, 0x14 eDP, 0x18 USB-C)
//   hpdByte = hpd pin - 1 (DC_GPIO_HPD_Y carries one byte per HPD pin: bit 8*n = pin n+1 high)
//   DMUB transmitter-control arguments: phyid = link, hpdsel = hpd pin, connobj = connector objid low byte, encobj = encoder id low byte
// Plain C++17, no kernel header: the kext and the host test (tests/ports/ports_test.cpp) share it.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace n48ports {

constexpr unsigned kMaxPorts = 6;
enum class Kind : uint8_t { Unknown = 0, DP, HDMI, DVI, EDP, USBC };
struct Port {
    uint16_t connObj = 0, encObj = 0;
    uint8_t ddc = 0, hpdPin = 0;
    Kind kind = Kind::Unknown;
    int8_t link = -1;            // 0..5 = PHY A..F, -1 = not a UNIPHY encoder we know
    uint8_t hpdByte = 0;         // DC_GPIO_HPD_Y byte of this connector (hpdPin - 1)
};
struct Table { Port port[kMaxPorts]; unsigned count = 0; bool ok = false; };

inline Kind kind_of(uint16_t connObj) {
    switch (connObj & 0xFFu) {
        case 0x13: return Kind::DP;
        case 0x0C: case 0x0D: return Kind::HDMI;
        case 0x02: case 0x03: case 0x04: return Kind::DVI;
        case 0x14: return Kind::EDP;
        case 0x18: return Kind::USBC;
        default: return Kind::Unknown;
    }
}
inline int link_of(uint16_t encObj) {
    if (((encObj >> 12) & 0xFu) != 2u) return -1;           // object type 2 = encoder
    const unsigned id = encObj & 0xFFu, en = (encObj >> 8) & 0x7u;
    if (en < 1u || en > 2u) return -1;
    switch (id) {
        case 0x1E: return (int)(0u + en - 1u);              // INTERNAL_UNIPHY:  A / B
        case 0x20: return (int)(2u + en - 1u);              // INTERNAL_UNIPHY1: C / D
        case 0x21: return (int)(4u + en - 1u);              // INTERNAL_UNIPHY2: E / F
        default: return -1;
    }
}
inline const char *kind_name(Kind k) {
    switch (k) { case Kind::DP: return "DP"; case Kind::HDMI: return "HDMI"; case Kind::DVI: return "DVI";
                 case Kind::EDP: return "eDP"; case Kind::USBC: return "USB-C"; default: return "?"; }
}
inline char link_letter(int link) { return link >= 0 && link < 6 ? (char)('A' + link) : '?'; }

namespace detail {
inline bool hex16(const char *&p, uint16_t &v) {
    unsigned n = 0; uint32_t x = 0;
    for (; n < 4; ++n, ++p) {
        const char c = *p; uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else break;
        x = x * 16u + d;
    }
    if (!n) return false;
    v = (uint16_t)x; return true;
}
inline bool dec8(const char *&p, uint8_t &v) {
    unsigned n = 0; uint32_t x = 0;
    for (; *p >= '0' && *p <= '9' && n < 3; ++n, ++p) x = x * 10u + (uint32_t)(*p - '0');
    if (!n || x > 255u) return false;
    v = (uint8_t)x; return true;
}
}  // namespace detail

// Parses the published string. Every entry must be complete and the pins sane (hpd 1..6, ddc 0..7); else ok = false (the caller
// then keeps the old, card-specific behaviour and only logs).
inline Table parse(const char *s) {
    Table t{};
    if (!s || !*s) return t;
    const char *p = s;
    while (*p) {
        if (t.count >= kMaxPorts) return Table{};
        Port q{};
        while (*p && *p != '/') ++p;                         // the type name (informational; the objid decides)
        if (*p++ != '/') return Table{};
        if (!detail::hex16(p, q.connObj) || *p++ != '/') return Table{};
        if (!detail::hex16(p, q.encObj) || *p++ != '/') return Table{};
        if (!detail::dec8(p, q.ddc) || *p++ != '/') return Table{};
        if (!detail::dec8(p, q.hpdPin)) return Table{};
        if (*p == ',') ++p; else if (*p) return Table{};
        if (q.hpdPin < 1u || q.hpdPin > 6u || q.ddc > 7u) return Table{};
        q.kind = kind_of(q.connObj);
        q.link = (int8_t)link_of(q.encObj);
        q.hpdByte = (uint8_t)(q.hpdPin - 1u);
        t.port[t.count++] = q;
    }
    t.ok = t.count > 0;
    return t;
}
// Connected = the connector's HPD byte in DC_GPIO_HPD_Y has bit 0 set.
inline bool plugged(const Port &q, uint32_t hpdY) { return q.hpdByte < 4u && ((hpdY >> (8u * q.hpdByte)) & 1u) != 0u; }
// (issue #15) The hot-plug census BY THE ROUTE TABLE. n48role::dp_sinks / hdmi_plug read DC_GPIO_HPD_Y with the RX 9070 XT's layout
// (bytes 0..2 DisplayPort, byte 3 HDMI). On a card whose HDMI connectors sit on PHY B / C (Sapphire RX 9060 XT: DP on A, HDMI on B and C)
// an HDMI monitor on PHY B was counted as a second "DisplayPort sink" and the HDMI connector reported "empty". These count by connector kind.
inline unsigned sinks_of(const Table &t, uint32_t hpdY, Kind k) {
    unsigned n = 0;
    if (!t.ok || hpdY == 0xffffffffu) return 0u;
    for (unsigned i = 0; i < t.count; ++i) if (t.port[i].kind == k && plugged(t.port[i], hpdY)) ++n;
    return n;
}
inline unsigned dp_sinks(const Table &t, uint32_t hpdY) { return sinks_of(t, hpdY, Kind::DP); }
inline unsigned hdmi_sinks(const Table &t, uint32_t hpdY) { return sinks_of(t, hpdY, Kind::HDMI); }
// The connector the HDMI monitor on PHY C / DDC2 / hot-plug pin 3 path (instance 1: OTG1 / DIG2, firmware templates 3 / 5 / 7) can drive.
inline bool route_c(const Port &q) { return q.kind == Kind::HDMI && q.link == 2 && q.hpdPin == 3u && q.ddc == 2u; }
// Which plugged HDMI connector may become the second display, and why not when none may.
//   RouteC      : a plugged HDMI connector on the route-C path (the existing HDMI-C bring-up drives it)
//   OtherLink   : HDMI monitor(s) plugged, but only on connectors no second-display path drives yet (e.g. PHY B on the Sapphire RX 9060 XT:
//                 with the port exchange 1<->0 its DIG / PHY registers ARE the main DisplayPort's window, so it is never written)
//   MainLink    : the only plugged HDMI connector is the main display's transmitter
//   None        : no HDMI monitor plugged (or no route table)
enum class HdmiPick : uint8_t { None = 0, RouteC = 1, OtherLink = 2, MainLink = 3 };
struct HdmiChoice { HdmiPick pick = HdmiPick::None; int conn = -1; int routeC = -1; };
inline HdmiChoice pick_hdmi_second(const Table &t, uint32_t hpdY, int mainLink) {
    HdmiChoice c{};
    if (!t.ok || hpdY == 0xffffffffu) return c;
    int other = -1, onMain = -1;
    for (unsigned i = 0; i < t.count; ++i) {
        const Port &q = t.port[i];
        if (route_c(q) && c.routeC < 0) c.routeC = (int)i;
        if (q.kind != Kind::HDMI || !plugged(q, hpdY)) continue;
        if (q.link >= 0 && q.link == mainLink) { if (onMain < 0) onMain = (int)i; continue; }
        if (route_c(q)) { c.pick = HdmiPick::RouteC; c.conn = (int)i; return c; }
        if (other < 0) other = (int)i;
    }
    if (other >= 0) { c.pick = HdmiPick::OtherLink; c.conn = other; }
    else if (onMain >= 0) { c.pick = HdmiPick::MainLink; c.conn = onMain; }
    return c;
}
// (issue #15) the HDMI connector on PHY B / DDC1 / hot-plug pin 2 (the Sapphire RX 9060 XT's first HDMI port), which instance 1 can drive on ROUTE B.
inline bool route_b(const Port &q) { return q.kind == Kind::HDMI && q.link == 1 && q.hpdPin == 2u && q.ddc == 1u; }
// Why route B may or may not be taken for this boot. Every condition is required: the pick found a plugged HDMI monitor on PHY B (not the main display), the DisplayPort
// main display is on PHY A with the port exchange 1<->0 on and a regular AUX line (so the driver-side DIG0 IS the hardware's PHY B encoder and the driver-side DIG1 the DP),
// the firmware left PHY B's back end off (bit 1 of the boot back-end mask: nobody drives it), and the switch (on by default with the RX 9060 XT desktop
// step, NVRAM navi48-nohdmib=1 = off; NVRAM navi48-hdmib=1 = on without that step).
enum class RouteB : uint8_t { Ok = 0, NotPicked, NoExchange, Irregular, Busy, Off };
inline RouteB route_b_ok(const Table &t, const HdmiChoice &c, bool exchangeOn, uint32_t exchangePort, uint32_t auxLine, bool irregular, uint32_t bootBeLit, bool switchOn) {
    if (c.pick != HdmiPick::OtherLink || c.conn < 0 || (unsigned)c.conn >= t.count || !route_b(t.port[c.conn])) return RouteB::NotPicked;
    if (!exchangeOn || exchangePort != 0u || t.count == 0 || t.port[0].kind != Kind::DP || t.port[0].link != 0) return RouteB::NoExchange;
    if (irregular || auxLine != 0u) return RouteB::Irregular;
    if (bootBeLit & 2u) return RouteB::Busy;
    if (!switchOn) return RouteB::Off;
    return RouteB::Ok;
}
inline const char *route_b_name(RouteB r) {
    switch (r) { case RouteB::Ok: return "the second display (PHY B, route B)"; case RouteB::NotPicked: return "no HDMI monitor on PHY B";
                 case RouteB::NoExchange: return "refused: the DisplayPort main display is not on PHY A with the port exchange";
                 case RouteB::Irregular: return "refused: this board's AUX lines differ from its transmitters";
                 case RouteB::Busy: return "refused: the firmware left PHY B's back end on";
                 default: return "off (NVRAM navi48-nohdmib=1, or not the RX 9060 XT desktop step: navi48-hdmib=1 turns it on)"; }
}
inline const char *hdmi_pick_name(HdmiPick p) {
    switch (p) { case HdmiPick::RouteC: return "route C"; case HdmiPick::OtherLink: return "plugged on a connector no second-display path drives";
                 case HdmiPick::MainLink: return "only on the main display's transmitter"; default: return "none plugged"; }
}
// The EDID key RDNA4FB publishes for this connector: DP / eDP / USB-C over AUX<ddc>, HDMI / DVI over DDC<ddc>.
inline void edid_key(const Port &q, char *out, size_t cap) {
    if (!out || cap < 10) return;
    const bool aux = q.kind == Kind::DP || q.kind == Kind::EDP || q.kind == Kind::USBC;
    const char *b = aux ? "EDID,AUX" : "EDID,DDC";
    size_t i = 0;
    for (; b[i] && i + 2 < cap; ++i) out[i] = b[i];
    out[i++] = (char)('0' + (q.ddc % 10u));
    out[i] = 0;
}

}  // namespace n48ports
