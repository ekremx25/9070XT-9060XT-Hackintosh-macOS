// Navi48AudioABI.h: Navi48Audio.kext <-> Navi48Bringup.kext (IOService::callPlatformFunction; p1 = the caller, p2 = the message).
#pragma once
#include <stdint.h>
#define N48_AUDIO_PATH_FUNCTION "navi48.audio-path.v1"
namespace n48audabi {
enum : uint32_t { kMagic = 0x3155414Eu };                    // "NAU1"
enum Op : uint32_t { OpList = 1, OpBegin = 2, OpEnd = 3,
                    OpAttach = 4, OpDetach = 5 };
// List: which links are lit, and in `hdmi` / `name` the monitor that Attach would serve (0 = none).
// Attach: the audio path of the third display's HDMI link stays open until Detach; the display lock is held only while it is set up. Nothing else in the
// display driver writes that encoder while three displays run. Detach is accepted in every state, also on the way into sleep.
// Begin takes the display-operation lock and End gives it back: a caller whose Begin answered kOk ALWAYS calls End, within seconds.
enum Rc : uint32_t { kOk = 0, kBusy = 1, kNotReady = 2, kNotLit = 3, kUnreadable = 4, kRefused = 5, kArg = 6, kMemory = 7,
                    kDvi = 8, kForeign = 9 };           // an HDMI link in DVI mode; an HDMI link this driver's second display did not set up
// List, sent in `lit`: kAskDp = a DisplayPort monitor may be named too (an HDMI one comes first); bits 8-10 = 1 + the one DisplayPort encoder to name
// (root's choice, whatever its EDID says; HDMI is then not named). Answer: kIsDp in `hdmi`. A caller that sends 0 (0.1.0) hears of HDMI only.
// Attach on a DisplayPort encoder: the display driver takes the packets off before each operation of that display and puts them back after it.
enum : uint32_t { kAskDp = 1u, kIsDp = 0x100u };
struct Message {
	uint32_t magic, op, dig;         // dig = the card's stream encoder (0-3), as wired
	uint32_t rc, lit;                // lit: bit 0-3 encoders sending DisplayPort, 4-7 HDMI, 8-11 HDMI in DVI mode
	uint32_t hdmi;                   // List: 1 + the encoder of the HDMI monitor that takes audio
	char name[16];                   // List: its name from the EDID
	uint32_t before[4], after[4];    // DP_SEC_CNTL or HDMI_ACR_PACKET_CONTROL, AFMT_AUDIO_PACKET_CONTROL, AFMT_STATUS, DCCG_AUDIO_DTO_SOURCE
};
}
