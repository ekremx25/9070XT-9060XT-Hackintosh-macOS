// HDR on the SECOND DisplayPort display (OTG1, the dp2 engine's connector). The nub (Navi48DisplayNub.cpp) lists an HDR10 twin of every row
// for a DisplayPort monitor whose EDID offers HDR10 (and only for an aux kext that answers them, aux 0.0.24); when macOS selects one it records the
// wish and the packet (dp2HdrWant). The VRR tick (navi48_vrr_tick.inc) looks here every 500 ms inside its quiet bracket (gVrrProg raised, no display
// operation holds the display): the HDR Static Metadata SDP (+ the VSC SDP with BT.2020 colorimetry when the sink lists it, DPCD 0x2210 bit 3) goes on
// the second stream while the link is up as DisplayPort, no rate change runs and the pipe's hold has passed; off when macOS leaves HDR.
// The packet layer is the main display's (../../dcn41/dcn41_dp_hdr.c, hard-wired to DP1/VPG1): its offsets get the stream encoder's distance from
// virtual connector 1 (0x124 per instance; the accessors exchange connectors on a board whose main monitor is elsewhere, so the VIRTUAL one is used).
// Every second-display operation calls vrrSuspendPipe(1, ...) first; that calls dp2HdrSuspend, which turns the packet off (after vrrOpWait: no look
// runs) and the hold keeps it off until 5 s after. A failed step latches the path off for the boot (Navi48,HDR2 says why).
#include "navi48_hdr2_look_pure.h"
static void vrrKick();   // navi48_vrr_tick.inc
namespace {
volatile uint64_t gHdr2WantSince = 0;        // when macOS selected HDR10 (0 = SDR): the mute's clock
uint32_t gHdr2Key = n48hdr2look::kIdentity, gHdr2KeyMask = 0, gHdr2KeySet = 0, gHdr2KeyFails = 0, gHdr2KeyLogs = 0;   // the remap now on MPCC1 (+ MPCC3)
volatile uint32_t gHdr2PacketOn = 0;
volatile uint64_t gHdr2KeyHoldUntil = 0;     // no remap before this (kOpHoldNs)
// The gamut remap of the second display's MPCC(s) (registers and coefficients: navi48_dp_hdr.inc, the main display's matrix). Called inside the look's quiet bracket or, to bypass, by an operation that waited for the look.
void hdr2KeyBypass(const char *why) {
	if (!gHdr2KeyMask || !gDcn.dev || !gDcn.armed) return;
	const char *saved = gDcn.tag; gDcn.tag = "hdr2look";
	for (uint32_t m = 0; m < 4u; ++m) if (gHdr2KeyMask & (1u << m)) {
		const uint32_t a = vividModeReg(m), v = dcn_rreg(&gDcn, a);
		if (v != UINT32_MAX && (v & 3u)) dcn_wreg(&gDcn, a, v & ~3u);
	}
	gDcn.tag = saved;
	if (gHdr2KeyLogs++ < 40u) N48LOG("HDR2: picture: %s ends (%s)", gHdr2Key == n48hdr2look::kMuteKey ? "black" : "the vivid matrix", why);
	gHdr2Key = n48hdr2look::kIdentity; gHdr2KeyMask = 0u; gHdr2KeySet = 0u;
}
void hdr2KeyApply(uint32_t key, const char *why) {
	if (key == n48hdr2look::kIdentity) { hdr2KeyBypass(why); return; }
	if (gHdr2KeyFails >= 3u) return;
	const uint32_t mask = n48hdr2look::mpcc_mask(gSXDescA.paired);
	if (gHdr2Key == key && gHdr2KeyMask == mask) {
		bool intact = true;
		for (uint32_t m = 0; m < 4u; ++m) if (mask & (1u << m)) { const uint32_t v = dcn_rreg(&gDcn, vividModeReg(m)); if (v == UINT32_MAX || (v & 3u) != gHdr2KeySet) intact = false; }
		if (intact) return;
	}
	if (gHdr2KeyMask & ~mask) hdr2KeyBypass("the pipes changed");
	uint32_t co[6]; vividCoefs(key, co);
	const uint32_t set = gHdr2KeySet == 1u ? 2u : 1u;   // a live change goes to the other set, then MODE switches at once
	bool ok = true;
	const char *saved = gDcn.tag; gDcn.tag = "hdr2look";
	for (uint32_t m = 0; m < 4u && ok; ++m) if (mask & (1u << m)) {      // both halves' coefficients first, then both switches
		const uint32_t a = vividModeReg(m), mode = dcn_rreg(&gDcn, a), fmt = dcn_rreg(&gDcn, a - 1u), base = a + (set == 1u ? 1u : 7u);
		if (mode == UINT32_MAX || fmt == UINT32_MAX || (mode & ~0x3ffu) || (fmt & ~0x3u)) { ok = false; break; }   // not the register expected
		if (fmt & 1u) dcn_wreg(&gDcn, a - 1u, fmt & ~1u);
		for (uint32_t i = 0; i < 6u; ++i) dcn_wreg(&gDcn, base + i, co[i]);
		for (uint32_t i = 0; i < 6u && ok; ++i) ok = dcn_rreg(&gDcn, base + i) == co[i];
	}
	for (uint32_t m = 0; m < 4u && ok; ++m) if (mask & (1u << m)) {
		const uint32_t a = vividModeReg(m);
		dcn_wreg(&gDcn, a, (dcn_rreg(&gDcn, a) & ~3u) | set); ok = (dcn_rreg(&gDcn, a) & 3u) == set;
	}
	gDcn.tag = saved;
	gHdr2Key = key; gHdr2KeyMask = mask; gHdr2KeySet = set;
	if (!ok) { ++gHdr2KeyFails; hdr2KeyBypass("a register did not read back"); return; }
	gHdr2KeyFails = 0u;
	if (gHdr2KeyLogs++ < 40u) {
		if (key == n48hdr2look::kMuteKey) N48LOG("HDR2: picture: black on MPCC mask %#x (%s)", mask, why);
		else N48LOG("HDR2: picture: saturation %u%% gain %u%% on MPCC mask %#x (%s)", key & 0xffffu, key >> 16, mask, why);
	}
}
volatile uint32_t gHdr2Want = 0, gHdr2Changes = 0, gHdr2Dead = 0;
uint8_t gHdr2Sdp[n48dphdr::SdpBytes] = {};
uint8_t gHdr2On[n48dphdr::SdpBytes] = {};   // the packet now sent
uint64_t gHdr2SdrUntil = 0;   // The SDR notice is being sent until then; 0 = none
uint32_t gHdr2SdrNotices = 0;
uint32_t gHdr2Vsc = 0, gHdr2VscBpc = 0, gHdr2Ons = 0, gHdr2Offs = 0, gHdr2Logs = 0;
IOLock *gHdr2Lock = nullptr;                 // gHdr2Sdp / gHdr2Want against the nub's writer
IOLock *hdr2LockGet() {
	IOLock *l = __atomic_load_n(&gHdr2Lock, __ATOMIC_ACQUIRE);
	if (l) return l;
	IOLock *n = IOLockAlloc(); if (!n) return nullptr;
	IOLock *exp = nullptr;
	if (__atomic_compare_exchange_n(&gHdr2Lock, &exp, n, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return n;
	IOLockFree(n); return exp;
}
inline uint32_t hdr2Delta() { return dp2e::R.kVidStream - n48dp2::regs(1u).kVidStream; }
bool hdr2Read(void *, uint32_t off, uint32_t *v) { return hdrRead(nullptr, off + hdr2Delta(), v); }
bool hdr2Write(void *, uint32_t off, uint32_t v) { return hdrWrite(nullptr, off + hdr2Delta(), v); }
const dcn41_dp_hdr_io kHdr2Io { nullptr, hdr2Read, hdr2Write, hdrWait };
void hdr2Publish(const char *text) {
	if (gDcn.owner) gDcn.owner->setProperty("Navi48,HDR2", text);
	if (gHdr2Logs++ < 48u) N48LOG("HDR2: %s", text);
}
bool hdr2Up() { return dp2e::gUp != 0u && dp2e::gLinkLive != 0u && !dp2e::gHdmiLive && !__atomic_load_n(&dp2e::gHdmic, __ATOMIC_ACQUIRE); }
void hdr2Fail(const char *what, int rc) {
	__atomic_store_n(&gHdr2Dead, 1u, __ATOMIC_RELEASE);
	char t[180]; snprintf(t, sizeof(t), "stopped for this boot: %s failed at step %d (1 read, 2 write, 3 wait, 4 VPG asleep, 5 VPG conflict, 6 read-back, 8 no video)", what, rc);
	hdr2Publish(t);
}
void hdr2OffNow(const char *why) {
	if (!__atomic_load_n(&gHdr2Lock, __ATOMIC_ACQUIRE)) return;   // never wanted in this boot: nothing was sent, no register is read
	if (gHdr2Key != n48hdr2look::kMuteKey) hdr2KeyBypass(why);   // the matrix belongs to the packet
	__atomic_store_n(&gHdr2PacketOn, 0u, __ATOMIC_RELEASE);
	gHdr2SdrUntil = 0;   // Whatever was being sent ends here
	if (!gDcn.dev || !gDcn.armed || __atomic_load_n(&gHdr2Dead, __ATOMIC_ACQUIRE) || !dp2e::gUp) return;
	dcn41_dp_hdr_state st {};
	if (dcn41_dp_hdr_read(&kHdr2Io, &st) != 0 || !st.gsp3_on) return;
	int rc = 0;
	{ AudioSecGuard ag; rc = dcn41_dp_hdr_off(&kHdr2Io); }      // DP_SEC_CNTL is shared with the sound packets (navi48_audio_path.inc)
	if (rc) { hdr2Fail("turning the packet off", rc); return; }
	++gHdr2Offs;
	char t[160]; snprintf(t, sizeof(t), "off (%s); on %u / off %u times this boot", why, gHdr2Ons, gHdr2Offs); hdr2Publish(t);
}
// While HDR is on: does the 4K still get frames, and do both halves scan the same format? Reads only, every 10 s, at most 30 lines per boot.
uint64_t gHdr2ReportNs = 0, gHdr2ReportSeq = 0, gHdr2ReportLatched = 0;
uint32_t gHdr2Reports = 0;
void hdr2Report(uint64_t now) {
	if (gHdr2Reports >= 30u || (gHdr2ReportNs && now - gHdr2ReportNs < 10000000000ull)) return;
	IOLock *l = gSXLock[1];
	if (!l) return;
	IOLockLock(l);
	const uint64_t seq = gSX[1].presentSeq, latched = gSX[1].tbl.latched;
	const bool acquired = gSX[1].acquired;
	IOLockUnlock(l);
	const uint32_t c1 = dcn_rreg(&gDcn, gDcn.seg[2] + 0xccfu + 0x16bu), c3 = dcn_rreg(&gDcn, gDcn.seg[2] + 0xccfu + 3u * 0x16bu);   // CNVC_SURFACE_PIXEL_FORMAT
	if (gHdr2ReportNs) {
		++gHdr2Reports;
		N48LOG("HDR2: frames while HDR is on: +%llu presented, +%llu latched in %llu ms (acquired %u); plane format pipe 1 %u, pipe 3 %u (8 = 8 bpc, 10 = 10 bpc)",
		       (unsigned long long)(seq >= gHdr2ReportSeq ? seq - gHdr2ReportSeq : seq), (unsigned long long)(latched >= gHdr2ReportLatched ? latched - gHdr2ReportLatched : latched),
		       (unsigned long long)((now - gHdr2ReportNs) / 1000000ull), (unsigned)acquired, c1 & 127u, c3 & 127u);
	}
	gHdr2ReportNs = now; gHdr2ReportSeq = seq; gHdr2ReportLatched = latched;
}
// The VRR tick's look (gVrrProg raised, vrrQuiet true, after vrrLookDp2: gVrrP[1].auxDelta is the link's).
void hdr2LookPacket() {
	IOLock *l = __atomic_load_n(&gHdr2Lock, __ATOMIC_ACQUIRE);   // no lock yet = macOS never selected an HDR10 row: nothing to do
	if (!l || __atomic_load_n(&gHdr2Dead, __ATOMIC_ACQUIRE) || !gDcn.dev || !gDcn.armed) return;
	const bool up = hdr2Up();
	uint8_t sdp[n48dphdr::SdpBytes];
	IOLockLock(l);
	const bool want = gHdr2Want != 0u; memcpy(sdp, gHdr2Sdp, sizeof(sdp));
	IOLockUnlock(l);
	if (!up) { if (want && gHdr2Logs < 8u) hdr2Publish("wanted, waiting: the second link is not up as DisplayPort"); return; }
	dcn41_dp_hdr_state st {};
	if (dcn41_dp_hdr_read(&kHdr2Io, &st) != 0) return;
	const uint64_t now = ::now_ns(), hold = __atomic_load_n(&gVrrP[1].holdUntilNs, __ATOMIC_SEQ_CST);
	const bool stable = !__atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE) && !dp2RateBusy() && st.video_on;
	const bool same = memcmp(sdp, gHdr2On, sizeof(sdp)) == 0;
	__atomic_store_n(&gHdr2PacketOn, want && st.gsp3_on && same ? 1u : 0u, __ATOMIC_RELEASE);
	const auto act = n48dphdr::decide(want && n48dphdr::sdp_ok(sdp), st.gsp3_on, same, stable, now, hold);
	if (act == n48dphdr::Act::None) { if (want && st.gsp3_on) hdr2Report(now); return; }
	if (act == n48dphdr::Act::Off) {
		// macOS selected an SDR row on a stable link: the SDR notice for 2 s first (Navi48DpHdr.h), then the packet stops
		const bool after = gHdr2SdrUntil != 0u;
		if (!want && stable && hdrSdrNoticeOn()) {
			if (after && now < gHdr2SdrUntil) return;   // the notice is on the wire: wait
			if (!after) {
				uint8_t sdr[n48dphdr::SdpBytes]; n48dphdr::build_sdr(sdr);
				int sdrRc = 0;
				{ AudioSecGuard ag; sdrRc = dcn41_dp_hdr_on(&kHdr2Io, sdr, nullptr); }
				if (sdrRc == 0) {   // slot 3 = the notice, the VSC SDP off, the colorimetry back in MISC0
					memcpy(gHdr2On, sdr, sizeof(sdr)); gHdr2Vsc = 0u; gHdr2VscBpc = 0u; gHdr2SdrUntil = now + n48dphdr::kSdrNoticeNs; ++gHdr2SdrNotices;
					char t[160]; snprintf(t, sizeof(t), "leaving HDR: SDR notice (EOTF 0) for 2 s, then the packet stops; notice %u, on %u / off %u times this boot", gHdr2SdrNotices, gHdr2Ons, gHdr2Offs);
					hdr2Publish(t); return;
				}
			}
		}
		hdr2OffNow(want ? "the link is not stable" : after ? "macOS selected an SDR mode, after the SDR notice" : "macOS selected an SDR mode"); return;
	}
	gHdr2SdrUntil = 0;   // on / reload: HDR again
	// On / Reload: the VSC SDP when the sink lists BT.2020 RGB colorimetry over VSC (DPCD 0x2210 bit 3), at the stream's real depth
	gVrrP[1].auxDelta = dp2e::R.kAuxDelta;   // the link's AUX line (vrrLookDp2 sets the same; it does not run inside a video hold)
	uint8_t b2210 = 0; const bool sinkVsc = vrr_dpcd(1u, false, 0x2210u, &b2210) == DCN41_AUX_OK && (b2210 & 0x08u);
	const uint32_t fmt = dp2e::rd(dp2e::abs2(dp2e::R.kPixelFormat)), col = dp2e::rd(dp2e::abs2(dp2e::R.kMsaColorimetry));
	const uint32_t bpc = n48maindepth::vsc_bpc(fmt, col);   // also the engine's DSC stream (120 / 144 / 160 Hz); without the VSC SDP the monitor takes BT.2020 PQ as BT.709 = pale
	const bool depthOk = bpc != n48maindepth::kUnknown;   // a depth that is not understood = no VSC SDP (the main display's rule)
	const bool vsc = sinkVsc && depthOk;
	uint8_t vscPkt[n48dphdr::SdpBytes]; n48dphdr::build_vsc(vscPkt, bpc);
	int rc = 0;
	{ AudioSecGuard ag; rc = dcn41_dp_hdr_on(&kHdr2Io, sdp, vsc ? vscPkt : nullptr); if (rc && rc != 8) (void)dcn41_dp_hdr_off(&kHdr2Io); }      // as the main display: nothing half-sent stays
	if (rc == 8) return;   // the video went away between the read and the write: the next look
	if (rc) { hdr2Fail("turning the packet on", rc); return; }
	memcpy(gHdr2On, sdp, sizeof(sdp)); gHdr2Vsc = vsc ? 1u : 0u; gHdr2VscBpc = bpc; ++gHdr2Ons;
	char t[200]; snprintf(t, sizeof(t), "ON: HDR static metadata (max %u cd/m2) on connector %u%s%s; on %u / off %u times this boot", (unsigned)(sdp[4 + 2 + 18] | (sdp[4 + 2 + 19] << 8)),
	                      dp2e::R.conn, vsc ? ", VSC SDP BT.2020 RGB " : sinkVsc ? " (no VSC SDP: the stream's depth is not understood)" : " (the sink lists no VSC colorimetry)", vsc ? (bpc == 8u ? "8 bpc" : bpc == 10u ? "10 bpc" : "12 bpc") : "", gHdr2Ons, gHdr2Offs);
	hdr2Publish(t);
	if (sinkVsc && !depthOk) N48LOG("HDR2: DP_PIXEL_FORMAT %08x MSA_COLORIMETRY %08x: no BT.2020 VSC SDP", fmt, col);
	gHdr2ReportNs = 0u;   // the presentation report starts over
	__atomic_store_n(&gHdr2PacketOn, 1u, __ATOMIC_RELEASE);
}
// The look = the packet, then the picture that goes with it (navi48_hdr2_look_pure.h).
bool hdr2Ours() { return dp2EngineTarget() && hdr2Up() && !__atomic_load_n(&gHdr2Dead, __ATOMIC_ACQUIRE) && !__atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE); }
void hdr2Look() {
	hdr2LookPacket();
	if (::now_ns() < __atomic_load_n(&gHdr2KeyHoldUntil, __ATOMIC_SEQ_CST)) return;      // an operation is about to start (its suspension stored this, then waited for a running look)
	if (!__atomic_load_n(&gHdr2Lock, __ATOMIC_ACQUIRE) || !gDcn.dev || !gDcn.armed) return;
	const bool want = __atomic_load_n(&gHdr2Want, __ATOMIC_ACQUIRE) != 0u, on = __atomic_load_n(&gHdr2PacketOn, __ATOMIC_ACQUIRE) != 0u;
	const uint32_t vivid = vividLevel();
	const auto look = n48hdr2look::decide(hdr2Ours() && !dp2RateBusy(), want, on, ::now_ns(), __atomic_load_n(&gHdr2WantSince, __ATOMIC_ACQUIRE), vivid);
	hdr2KeyApply(n48hdr2look::key_of(look, vivid), look == n48hdr2look::Look::Muted ? "HDR frames, the packet is not on yet" : look == n48hdr2look::Look::Vivid ? "the packet is on" : !want ? "SDR" : on ? "the packet is on" : "waited long enough");
}
uint32_t hdr2TickMs() {
	return n48hdr2look::tick_ms(hdr2Ours(), __atomic_load_n(&gHdr2Want, __ATOMIC_ACQUIRE) != 0u, __atomic_load_n(&gHdr2PacketOn, __ATOMIC_ACQUIRE) != 0u, ::now_ns(), __atomic_load_n(&gHdr2WantSince, __ATOMIC_ACQUIRE));
}
// 0.1.144's rule for the second display: a powered video engine keeps the display operation lock through its whole bracket, so the VRR tick is
// never "quiet" while a video plays; without this the packet could not follow macOS's HDR switch until the video ends (PQ on an SDR monitor =
// washed out, the 6 Dec bug of the main display). The packet is stream-encoder registers of the SECOND link only (no DMUB command, no link or
// clock change); every operation of that link raises dp2e::gBusy first and suspends the pipe, the connector move raises gMt.busy.
bool hdr2InsideVideoHold() {
	return hdrInsideVideoHold() && __atomic_load_n(&dp2e::gBusy, __ATOMIC_SEQ_CST) == 0u && __atomic_load_n(&gMainBusy, __ATOMIC_SEQ_CST) == 0u &&
	       !__atomic_load_n(&gMt.busy, __ATOMIC_SEQ_CST);
}
}
// vrrSuspendPipe(1, why) (navi48_vrr.inc), after vrrOpWait: before every operation of the second display and at the system sleep.
// mayStart: nothing moves yet (a boot round may start in a later tick): the packet goes off, a black picture stays black. Before a real operation the
// remap is bypassed too: the round's plan refuses an MPCC with a remap on.
void dp2HdrSuspend(const char *why, bool mayStart) { hdr2OffNow(why); if (!mayStart) hdr2KeyBypass(why); }
void dp2HdrKeyHold(bool on) { __atomic_store_n(&gHdr2KeyHoldUntil, on ? ::now_ns() + n48hdr2look::kOpHoldNs : 0ull, __ATOMIC_SEQ_CST); }
// The nub: macOS selected an HDR10 twin (on, with its packet) or an SDR row of the second display, or the display changed (off).
void dp2HdrWant(bool on, const uint8_t *sdp) {
	if (!on && !__atomic_load_n(&gHdr2Lock, __ATOMIC_ACQUIRE)) return;   // never wanted: nothing to forget
	IOLock *l = hdr2LockGet();
	if (!l) return;
	const bool ok = on && sdp && n48dphdr::sdp_ok(sdp);
	IOLockLock(l);
	const bool was = gHdr2Want != 0u;
	if (ok) memcpy(gHdr2Sdp, sdp, sizeof(gHdr2Sdp)); else memset(gHdr2Sdp, 0, sizeof(gHdr2Sdp));
	if (ok && !was) __atomic_store_n(&gHdr2WantSince, ::now_ns(), __ATOMIC_RELEASE); else if (!ok) __atomic_store_n(&gHdr2WantSince, 0ull, __ATOMIC_RELEASE);
	__atomic_store_n(&gHdr2Want, ok ? 1u : 0u, __ATOMIC_RELEASE);
	IOLockUnlock(l);
	__atomic_fetch_add(&gHdr2Changes, 1u, __ATOMIC_ACQ_REL);
	if (was != ok || ok) N48LOG("HDR2: second DisplayPort display: macOS selected %s", ok ? "an HDR10 mode (the packet goes on at the next quiet look)" : "an SDR mode (or the display changed)");
	if (was != ok) vrrKick();
}
void dp2HdrKick() { dp2HdrKeyHold(false); vrrKick(); }   // a look now, not in up to 500 ms
bool dp2HdrWanted() { return __atomic_load_n(&gHdr2Want, __ATOMIC_ACQUIRE) != 0u; }
