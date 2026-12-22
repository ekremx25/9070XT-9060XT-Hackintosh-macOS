// The display side of the card's audio for Navi48Audio.kext (trial; nothing here runs unless that kext asks, and it asks only on a root command).
// Begin takes the display-operation lock and keeps it until End, so no mode switch, HDR / VRR look, connector move or video bracket meets a half-routed
// stream (the 160 Hz switch refuses a running secondary stream). While a video plays on the card or a display operation runs, Begin answers busy.
// n48_audio_path_pure.h and Navi48AudioABI.h are included by navi48_dcn.cpp outside namespace n48dcn: the message type is shared with Navi48Bringup.cpp.
namespace {
struct AudioHw {
	uint32_t rd(uint32_t a) { return gDcn.dev ? amdgpu::RREG32_raw(*gDcn.dev, a) : 0xffffffffu; }       // as wired: the encoder's own number, no connector exchange
	void wr(uint32_t a, uint32_t v) { if (gDcn.dev) amdgpu::WREG32_raw(*gDcn.dev, a, v); }             // the path checks the address (n48audpath::writable)
	void us(uint32_t n) { IODelay(n); }
};
AudioHw gAudioHw;
n48audpath::Path<AudioHw> gAudioPath(gAudioHw, 0u);
n48audpath::HdmiPath<AudioHw> gAudioHdmi(gAudioHw, 0u);
bool gAudioIsHdmi = false;
uint32_t gAudioOpen = 0u, gAudioDig = 0u;       // gAudioOpen: 1 = Begin, this file holds the display-operation lock; 2 = Attach, the path is open without the lock
char gAudioName[16] = {};                       // the third display's monitor (boot EDID)
constexpr uint32_t kAudioRefclkHz = 720000000u;   // DPREFCLK (Linux dcn401_clk_mgr.c; the DP DTO modulo this driver uses)
// The HDMI character clock of the second display's HDMI row (kHz), 0 = this driver does not drive that link itself.
uint32_t audioTmdsKhz(uint32_t dig) {
	if (::n48d2_monb_hdmi && dig == (::n48d2_monb_on_c ? 2u : 3u)) return 148500u;      // the third display: the boot stage's fixed clock (a rate change there moves the totals only)
	using namespace dp2e;
	Edid::DetailedTiming t {};
	if ((!gHdmiLive && !__atomic_load_n(&gHdmic, __ATOMIC_ACQUIRE)) || gHdmiMode != n48dp2hr::kHdmiMode || !gRateMode || !n48dp2r::timing(gModes, gRateMode, t)) return 0u;
	return hdmiTen(t.pixelClockKHz) ? n48depth::tmds(t.pixelClockKHz) : t.pixelClockKHz;
}
void audioRegs(uint32_t dig, uint32_t *out) {
	out[0] = gAudioHw.rd(n48audpath::at(dig, gAudioIsHdmi ? static_cast<uint32_t>(n48audpath::Acr) : static_cast<uint32_t>(n48audpath::Sec))); out[1] = gAudioHw.rd(n48audpath::at(dig, n48audpath::Pkt));
	out[2] = gAudioHw.rd(n48audpath::at(dig, n48audpath::Status)); out[3] = gAudioHw.rd(n48audpath::kDtoSource);
}
}
// Boot: does the monitor on this DDC line take audio over HDMI? (one EDID read by the bounded reader the hot-plug row uses)
bool audioEdidHdmi(uint32_t ddcLine, uint32_t *status) {
	uint8_t *e = static_cast<uint8_t *>(IOMalloc(256)); uint32_t len = 0u;
	if (!e) { *status = 255u; return false; }
	*status = hdmiEdidReadNow(e, &len, ddcLine);
	const bool yes = *status == N48DR_OK && n48audpath::edid_hdmi_audio(e, len);
	if (yes) n48audpath::edid_name(e, gAudioName);
	IOFree(e, 256); return yes;
}
// One caller, one thread (Navi48Audio holds its own lock around the whole trial).
int audioPathCall(n48audabi::Message &m) {
	using namespace n48audabi;
	m.rc = kArg; m.lit = 0u;
	if (m.magic != kMagic || m.dig >= n48audpath::kDigs) return kIOReturnBadArgument;
	const uint32_t third = ::n48d2_monb_on_c ? 2u : 3u;
	if (m.op == OpEnd || m.op == OpDetach) {
		const uint32_t held = m.op == OpEnd ? 1u : 2u;
		if (__atomic_load_n(&gAudioOpen, __ATOMIC_ACQUIRE) != held || gAudioDig != m.dig) return kIOReturnNotOpen;
		audioRegs(m.dig, m.before);
		if (gAudioIsHdmi) gAudioHdmi.end(); else gAudioPath.end();
		audioRegs(m.dig, m.after);
		__atomic_store_n(&gAudioOpen, 0u, __ATOMIC_RELEASE);
		if (held == 1u) __atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE);
		m.rc = kOk; N48LOG("audio: encoder %u: ended, packets %#x -> %#x", m.dig, m.before[0], m.after[0]);
		return kIOReturnSuccess;
	}
	if (!gDcn.dev || !__atomic_load_n(&gDcn.armed, __ATOMIC_ACQUIRE) || __atomic_load_n(&gVrrClosing, __ATOMIC_ACQUIRE) || __atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE)) {
		m.rc = kNotReady; return kIOReturnSuccess;
	}
	for (uint32_t i = 0; i < n48audpath::kDigs; ++i) {
		const auto l = n48audpath::link_of(gAudioHw, i);
		if (l == n48audpath::Link::Dp) m.lit |= 1u << i; else if (l == n48audpath::Link::Hdmi) m.lit |= 0x10u << i; else if (l == n48audpath::Link::Dvi) m.lit |= 0x100u << i;
	}
	if (m.op == OpList && ::n48d2_monb_hdmi && (m.lit & (0x10u << third))) { m.hdmi = 1u + third; memcpy(m.name, gAudioName, sizeof(m.name)); }
	if (m.op == OpList) { audioRegs(m.dig, m.before); m.rc = kOk; return kIOReturnSuccess; }
	if (m.op != OpBegin && m.op != OpAttach) return kIOReturnBadArgument;
	if (m.op == OpAttach && (!::n48d2_monb_hdmi || m.dig != third)) { m.rc = kForeign; return kIOReturnSuccess; }
	if (__atomic_load_n(&gAudioOpen, __ATOMIC_ACQUIRE) || (m.op == OpBegin && n48vcnrt::reserved()) || !dpOperationAcquire()) { m.rc = kBusy; return kIOReturnSuccess; }
	if (__atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE)) { __atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE); m.rc = kNotReady; return kIOReturnSuccess; }
	const auto kind = n48audpath::link_of(gAudioHw, m.dig);
	const uint32_t tmds = kind == n48audpath::Link::Hdmi ? audioTmdsKhz(m.dig) : 0u;
	if (kind == n48audpath::Link::Dvi || (kind == n48audpath::Link::Hdmi && !tmds)) {      // no packets in DVI mode; no clock known for a link somebody else set up
		__atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE); m.rc = kind == n48audpath::Link::Dvi ? kDvi : kForeign;
		N48LOG("audio: encoder %u: %s", m.dig, m.rc == kDvi ? "the HDMI link runs in DVI mode (no audio): NVRAM navi48-hdmi3audio, or another refresh rate" : "the HDMI link was not set up by this row");
		return kIOReturnSuccess;
	}
	gAudioIsHdmi = tmds != 0u;
	audioRegs(m.dig, m.before);
	gAudioPath = n48audpath::Path<AudioHw>(gAudioHw, m.dig); gAudioHdmi = n48audpath::HdmiPath<AudioHw>(gAudioHw, m.dig);
	const auto rc = gAudioIsHdmi ? gAudioHdmi.begin(tmds) : gAudioPath.begin(kAudioRefclkHz);
	audioRegs(m.dig, m.after);
	m.rc = rc == n48audpath::Rc::Ok ? kOk : rc == n48audpath::Rc::NotLit ? kNotLit : rc == n48audpath::Rc::Unreadable ? kUnreadable : rc == n48audpath::Rc::Memory ? kMemory : kRefused;
	N48LOG("audio: encoder %u: begin %s %s (rc %u, TMDS %u kHz), packets %#x -> %#x, AFMT %#x status %#x", m.dig, gAudioIsHdmi ? "HDMI" : "DisplayPort", m.rc == kOk ? "ok" : "refused", m.rc, tmds, m.before[0], m.after[0], m.after[1], m.after[2]);
	if (m.rc == kOk) { gAudioDig = m.dig; __atomic_store_n(&gAudioOpen, m.op == OpAttach ? 2u : 1u, __ATOMIC_RELEASE); }
	if (m.rc != kOk || m.op == OpAttach) __atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE);
	return kIOReturnSuccess;
}
