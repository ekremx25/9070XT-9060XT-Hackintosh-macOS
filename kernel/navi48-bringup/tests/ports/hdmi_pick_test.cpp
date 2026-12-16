// issue #15 (Sapphire RX 9060 XT Nitro+: DisplayPort on, HDMI monitor dark): the hot-plug census and the HDMI second-display pick
// by the card's route table (src/amd/n48_ports_pure.h), against the tester's real VBIOS table and hot-plug word.
#include "../../src/amd/n48_ports_pure.h"
#include "../../src/amd/n48_role_pure.h"
#include <cstdio>
static int fails = 0;
#define EXPECT(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
using namespace n48ports;
int main() {
    // Sapphire RX 9060 XT (PULSE / Nitro+): DP on PHY A, HDMI on PHY B (DDC1, hpd 2) and PHY C (DDC2, hpd 3)
    const Table n44 = parse("DisplayPort/3113/211e/0/1,HDMI-A/320c/221e/1/2,HDMI-A/330c/2120/2/3");
    EXPECT(n44.ok && n44.count == 3);
    EXPECT(!route_c(n44.port[0]) && !route_c(n44.port[1]) && route_c(n44.port[2]));

    // The issue's boot: ASUS on DP (connector 0), LG on HDMI connector 1 (PHY B): hot-plug pins 0x101
    const uint32_t issue = 0x00000101u;
    EXPECT(n48role::dp_sinks(issue) == 2u && !n48role::hdmi_plug(issue));      // the old census: the HDMI monitor counted as a DP sink
    EXPECT(dp_sinks(n44, issue) == 1u && hdmi_sinks(n44, issue) == 1u);        // by the route table: one of each
    HdmiChoice c = pick_hdmi_second(n44, issue, 0);
    EXPECT(c.pick == HdmiPick::OtherLink && c.conn == 1 && c.routeC == 2);     // PHY B: not driven; route C exists on this card

    // The same monitors with the LG on the other HDMI port (PHY C): the existing HDMI-C path takes it
    c = pick_hdmi_second(n44, 0x00010001u, 0);
    EXPECT(c.pick == HdmiPick::RouteC && c.conn == 2);
    EXPECT(dp_sinks(n44, 0x00010001u) == 1u && hdmi_sinks(n44, 0x00010001u) == 1u);

    // Both HDMI ports used: route C wins whatever the order
    c = pick_hdmi_second(n44, 0x00010101u, 0);
    EXPECT(c.pick == HdmiPick::RouteC && c.conn == 2);

    // DisplayPort monitor off: the HDMI monitor on PHY B is the main display (the firmware lit it): not a second display
    c = pick_hdmi_second(n44, 0x00000100u, 1);
    EXPECT(c.pick == HdmiPick::MainLink && c.conn == 1);
    c = pick_hdmi_second(n44, 0x00010000u, 2);
    EXPECT(c.pick == HdmiPick::MainLink && c.conn == 2);

    // Nothing plugged on HDMI / unreadable word / no table
    EXPECT(pick_hdmi_second(n44, 0x00000001u, 0).pick == HdmiPick::None);
    EXPECT(pick_hdmi_second(n44, 0xffffffffu, 0).pick == HdmiPick::None);
    EXPECT(dp_sinks(n44, 0xffffffffu) == 0u && hdmi_sinks(n44, 0xffffffffu) == 0u);
    EXPECT(pick_hdmi_second(parse(""), issue, 0).pick == HdmiPick::None);

    // RX 9070 XT reference: three DP + HDMI on PHY D. The census agrees with n48role's for every pin combination; route C does not exist,
    // so a plugged HDMI monitor is OtherLink here (its own HDMI row / boot HDMI stage drive it, not this pick)
    const Table n48 = parse("DisplayPort/3113/211e/0/1,DisplayPort/3213/221e/1/2,DisplayPort/3313/2120/2/3,HDMI-A/340c/2220/3/4");
    EXPECT(n48.ok);
    for (uint32_t m = 0; m < 16u; ++m) {
        uint32_t w = 0;
        for (unsigned b = 0; b < 4; ++b) if (m & (1u << b)) w |= 1u << (8u * b);
        EXPECT(dp_sinks(n48, w) == n48role::dp_sinks(w));
        EXPECT((hdmi_sinks(n48, w) != 0u) == n48role::hdmi_plug(w));
    }
    c = pick_hdmi_second(n48, 0x01000100u, 1);
    EXPECT(c.pick == HdmiPick::OtherLink && c.conn == 3 && c.routeC == -1);

    std::printf("%s (%d failures)\n", fails ? "FAILED" : "hdmi_pick_test: all passed", fails);
    return fails ? 1 : 0;
}
