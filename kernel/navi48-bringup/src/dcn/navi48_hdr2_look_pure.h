// The picture of the second DisplayPort display around its HDR packet (d29), pure; host test tests/hdr2_look_test.cpp.
//   Muted  macOS already draws HDR10 (PQ, BT.2020) frames but the packet that tells the monitor so is not on the wire yet: the login screen, where the
//          60 -> 160 Hz round has to run first (log of 21 Dec 2026), and the moment after the HDR switch. Shown as SDR such frames have wrong colours: black
//          until the packet is on. At most kMuteMaxNs per wish, so a round or a packet that never comes cannot leave the display black.
//   Vivid  the packet is on: the saturation / brightness gain of /Users/Shared/RDNA4/hdr-vivid (100 100 = as macOS draws it = no matrix).
//   Plain  everything else.
// Both are the post-blend gamut remap of the display's MPCC(s); every operation on the link bypasses it first (its plan wants the remap off).
#pragma once
#include <stdint.h>
namespace n48hdr2look {
enum class Look : uint32_t { Plain = 0, Muted = 1, Vivid = 2 };
constexpr uint64_t kMuteMaxNs = 9000000000ull;
constexpr uint32_t kIdentity = 100u | (100u << 16);      // saturation | gain << 16, percent
constexpr uint32_t kMuteKey = 100u;                      // gain 0: every coefficient 0
constexpr uint64_t kOpHoldNs = 1500000000ull;           // after an operation's suspension: its own plan runs before it holds the display, no look may put a remap back meanwhile
constexpr Look decide(bool ours, bool wanted, bool packetOn, uint64_t now, uint64_t wantedSinceNs, uint32_t vividKey) {
	if (!ours || !wanted) return Look::Plain;
	if (packetOn) return vividKey == kIdentity ? Look::Plain : Look::Vivid;
	return wantedSinceNs != 0u && now >= wantedSinceNs && now - wantedSinceNs < kMuteMaxNs ? Look::Muted : Look::Plain;
}
constexpr uint32_t key_of(Look l, uint32_t vividKey) { return l == Look::Muted ? kMuteKey : l == Look::Vivid ? vividKey : kIdentity; }
constexpr uint32_t mpcc_mask(bool paired) { return paired ? 0xau : 0x2u; }      // OTG1: MPCC1, with the DSC pair MPCC1 + MPCC3 (both halves or none)
// The next look of the 500 ms tick: sooner while the packet is awaited, so black ends as soon as the hold does.
constexpr uint32_t tick_ms(bool ours, bool wanted, bool packetOn, uint64_t now, uint64_t since) { return decide(ours, wanted, packetOn, now, since, kIdentity) == Look::Muted ? 100u : 500u; }
}
