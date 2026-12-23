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
// The sound of a DisplayPort monitor (gAudioOpen 2, gAudioPipe 0 / 1): attached = wanted. The packets themselves go off before every operation of that display
// (vrrSuspendPipe -> audioSuspendPipe) and come back from the VRR tick once its hold is over, so Navi48Audio's stream runs on through a rate change.
// gAudioLock: begin / end of the path. The hold is stored before the lock is taken there and read under it here, so nothing begins under an operation.
uint32_t gAudioPipe = 0xffu, gAudioFails = 0u, gAudioLogs = 0u;
constexpr uint32_t kAudioMaxFails = 5u;
// Which display sends on this encoder as DisplayPort: 1 = the second display, 0 = the main display, 0xff = none this row knows.
uint32_t audioPipeOf(uint32_t dig) {
	if (dp2e::gUp && dp2e::gLinkLive && !dp2e::gHdmiLive && !__atomic_load_n(&dp2e::gHdmic, __ATOMIC_ACQUIRE) && dig == dp2e::gConnReal) return 1u;
	return dig == dp2e::main_real(amdgpu::gPortSwap.on != 0u, amdgpu::gPortSwap.port) ? 0u : 0xffu;
}
bool audioHeld(uint32_t p) { return p < kVrrPipes && ::now_ns() < __atomic_load_n(&gVrrP[p].holdUntilNs, __ATOMIC_SEQ_CST); }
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
// Before an operation of display p (no look of the VRR tick runs; its hold is set): the packets off, the wish stays.
static void audioSuspendPipe(uint32_t p) {
	if (!gAudioLock) return;
	IOLockLock(gAudioLock);      // always: an Attach that read the hold before it was stored ends first
	if (gAudioPipe == p && gAudioPath.active()) { gAudioPath.end(); if (gAudioLogs++ < 24u) N48LOG("audio: encoder %u: the packets stop for a display operation", gAudioDig); }
	IOLockUnlock(gAudioLock);
}
// Inside the VRR tick's bracket: no display operation runs.
namespace {
void audioLook() {
	const uint32_t p = __atomic_load_n(&gAudioPipe, __ATOMIC_ACQUIRE);
	if (p >= kVrrPipes || !gAudioLock || __atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE)) return;
	IOLockLock(gAudioLock);
	if (gAudioPipe == p && !audioHeld(p) && gAudioFails < kAudioMaxFails) {
		if (gAudioPath.active()) {      // the stream was set up again without us: our packets are gone
			const uint32_t s = gAudioHw.rd(n48audpath::at(gAudioDig, n48audpath::Sec));
			if (s != n48audpath::kDead && (s & n48audpath::kSecAudio) != 0x1110u) { gAudioPath.end(); if (gAudioLogs++ < 24u) N48LOG("audio: encoder %u: the packets were gone (%#x)", gAudioDig, s); }
		} else if (audioPipeOf(gAudioDig) == p && n48audpath::link_of(gAudioHw, gAudioDig) == n48audpath::Link::Dp) {
			const auto rc = gAudioPath.begin(kAudioRefclkHz);
			gAudioFails = rc == n48audpath::Rc::Ok ? 0u : gAudioFails + 1u;
			if (gAudioLogs++ < 24u) N48LOG("audio: encoder %u: the packets are back (rc %u)", gAudioDig, static_cast<uint32_t>(rc));
		}
	}
	IOLockUnlock(gAudioLock);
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
	const uint32_t ask = m.lit;      // List: kAskDp | (1 + encoder) << 8 (an older Navi48Audio sends 0: HDMI only)
	m.rc = kArg; m.lit = 0u;
	if (m.magic != kMagic || m.dig >= n48audpath::kDigs) return kIOReturnBadArgument;
	const uint32_t third = ::n48d2_monb_on_c ? 2u : 3u;
	if (m.op == OpEnd || m.op == OpDetach) {
		const uint32_t held = m.op == OpEnd ? 1u : 2u;
		if (__atomic_load_n(&gAudioOpen, __ATOMIC_ACQUIRE) != held || gAudioDig != m.dig) return kIOReturnNotOpen;
		audioRegs(m.dig, m.before);
		if (gAudioIsHdmi) gAudioHdmi.end();
		else {
			if (gAudioLock) IOLockLock(gAudioLock);
			__atomic_store_n(&gAudioPipe, 0xffu, __ATOMIC_RELEASE); gAudioPath.end();
			if (gAudioLock) IOLockUnlock(gAudioLock);
		}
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
	if (m.op == OpList && !(ask >> 8 & 7u) && ::n48d2_monb_hdmi && (m.lit & (0x10u << third))) { m.hdmi = 1u + third; memcpy(m.name, gAudioName, sizeof(m.name)); }
	if (m.op == OpList && !m.hdmi && (ask & kAskDp)) {      // a DisplayPort monitor: the encoder root asked for, or the second display when its EDID says it takes sound
		const uint32_t forced = ask >> 8 & 7u;
		const bool second = dp2e::gUp && dp2e::gLinkLive && audioPipeOf(dp2e::gConnReal) == 1u;
		const uint32_t dig = forced ? forced - 1u : second && n48audpath::edid_audio(dp2e::gEdid, dp2e::gEdidLen) ? dp2e::gConnReal : 0xffu;
		if (dig < n48audpath::kDigs && (m.lit & (1u << dig)) && audioPipeOf(dig) != 0xffu) {
			m.hdmi = (1u + dig) | kIsDp;
			if (second && dig == dp2e::gConnReal && dp2e::gEdidLen >= 128u) n48audpath::edid_name(dp2e::gEdid, m.name); else strlcpy(m.name, "DisplayPort", sizeof(m.name));
		}
	}
	if (m.op == OpList) { audioRegs(m.dig, m.before); m.rc = kOk; return kIOReturnSuccess; }
	if (m.op != OpBegin && m.op != OpAttach) return kIOReturnBadArgument;
	const bool attachDp = m.op == OpAttach && (m.lit & (1u << m.dig)) && audioPipeOf(m.dig) != 0xffu && gAudioLock;
	if (m.op == OpAttach && !attachDp && (!::n48d2_monb_hdmi || m.dig != third)) { m.rc = kForeign; return kIOReturnSuccess; }
	if (__atomic_load_n(&gAudioOpen, __ATOMIC_ACQUIRE) || (m.op == OpBegin && n48vcnrt::reserved()) || !dpOperationAcquire()) { m.rc = kBusy; return kIOReturnSuccess; }
	if (__atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE)) { __atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE); m.rc = kNotReady; return kIOReturnSuccess; }
	const auto kind = n48audpath::link_of(gAudioHw, m.dig);
	const uint32_t tmds = kind == n48audpath::Link::Hdmi ? audioTmdsKhz(m.dig) : 0u;
	if (kind == n48audpath::Link::Dvi || (kind == n48audpath::Link::Hdmi && !tmds)) {      // no packets in DVI mode; no clock known for a link somebody else set up
		__atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE); m.rc = kind == n48audpath::Link::Dvi ? kDvi : kForeign;
		N48LOG("audio: encoder %u: %s", m.dig, m.rc == kDvi ? "the HDMI link runs in DVI mode (no audio): NVRAM navi48-hdmi3audio, or another refresh rate" : "the HDMI link was not set up by this row");
		return kIOReturnSuccess;
	}
	if (attachDp) {
		audioRegs(m.dig, m.before);
		IOLockLock(gAudioLock);
		const uint32_t p = audioPipeOf(m.dig);
		gAudioIsHdmi = false; gAudioPath = n48audpath::Path<AudioHw>(gAudioHw, m.dig); gAudioFails = 0u;
		auto rc = n48audpath::Rc::Ok; const bool held = audioHeld(p);
		if (p == 0xffu) rc = n48audpath::Rc::NotLit; else if (!held) rc = gAudioPath.begin(kAudioRefclkHz);      // held: the tick begins it
		if (rc == n48audpath::Rc::Ok) { gAudioDig = m.dig; __atomic_store_n(&gAudioPipe, p, __ATOMIC_RELEASE); __atomic_store_n(&gAudioOpen, 2u, __ATOMIC_RELEASE); }
		IOLockUnlock(gAudioLock);
		__atomic_store_n(&gDpLtBusy, 0u, __ATOMIC_RELEASE);
		audioRegs(m.dig, m.after);
		m.rc = rc == n48audpath::Rc::Ok ? kOk : rc == n48audpath::Rc::NotLit ? kNotLit : rc == n48audpath::Rc::Unreadable ? kUnreadable : rc == n48audpath::Rc::Memory ? kMemory : kRefused;
		N48LOG("audio: encoder %u (%s display): attach %s (rc %u%s), packets %#x -> %#x, AFMT %#x status %#x", m.dig, p == 1u ? "the second" : "the main", m.rc == kOk ? "ok" : "refused", m.rc, held ? ", begins after the hold" : "",
		       m.before[0], m.after[0], m.after[1], m.after[2]);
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
