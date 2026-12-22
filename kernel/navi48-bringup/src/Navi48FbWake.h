#pragma once
// The two halves of a system sleep, as IOFramebuffer clients see them (used by RDNA4FB and Navi48Framebuffer).
// IOGraphics sends every client kIOFBNotifyWillSleep before a system sleep, twice: info 0, then info 1. kIOFBNotifyDidWake after the wake
// is the framebuffer driver's to send (IOGraphics' own IONDRVFramebuffer does), and these two drivers never did. IOAcceleratorFamily2
// counts each "will sleep 0" as a display mode change that has begun and takes display transactions again only when the count is back at
// zero, so after the first sleep every transaction was refused for the rest of the boot: the surface table (which IOSurface belongs to
// which display) stood still, and a log-out, which hands the IDs out afresh, put one display's picture on another.
// The count is kept from the notifications themselves: a sleep that is called off, or two sleeps with no power-on between them, still end
// at exactly zero (one DidWake too many would be as wrong as one too few).
#include <stdint.h>
namespace n48fbwake {
struct State { volatile uint32_t begun, full; };                // "will sleep" with info 0 / with info 1, not answered yet
constexpr uint32_t kMaxOwed = 64u;                              // a bound for the loop below, never reached by a real machine
inline void will_sleep(State &s, bool info) { __atomic_add_fetch(info ? &s.full : &s.begun, 1u, __ATOMIC_ACQ_REL); }
inline bool owed(const State &s) { return __atomic_load_n(&s.begun, __ATOMIC_ACQUIRE) != 0u || __atomic_load_n(&s.full, __ATOMIC_ACQUIRE) != 0u; }
// The display is on again after a system sleep: send(true) once if the accelerator was stopped, then send(false) once for each begun
// sleep (the order IONDRVFramebuffer uses). Returns how many were sent with info 0; nothing is owed after it.
template <class Send> inline uint32_t did_wake(State &s, Send send) {
	const uint32_t full = __atomic_exchange_n(&s.full, 0u, __ATOMIC_ACQ_REL), begun = __atomic_exchange_n(&s.begun, 0u, __ATOMIC_ACQ_REL);
	if (full) send(true);
	const uint32_t n = begun < kMaxOwed ? begun : kMaxOwed;
	for (uint32_t i = 0; i < n; ++i) send(false);
	return n;
}
// The mode of a display while its card is being brought back. The clients above ask for the current mode as soon as they hear "awake", about
// ten seconds before the card answers: a register read then says "no mode", and the second and third display's framebuffer takes "no mode" as
// a lost display for the rest of the boot (its pipe is never set up again: the picture stands still, the pointer does not appear on it).
// From the save before the sleep to the end of the resume the answer is therefore the last mode known, and nothing on the card is touched.
struct LastMode { volatile uint32_t mode; };
inline void mode_note(LastMode &l, uint32_t mode) { if (mode) __atomic_store_n(&l.mode, mode, __ATOMIC_RELEASE); }
// read(&now, &flags) is the display's own answer, asked only while the card is there. busy / failed: N48_MST_BUSY / N48_MST_FAILED.
template <class Read> inline int mode_state(LastMode &l, bool held, uint32_t *now, uint32_t *flags, uint32_t busy, uint32_t failed, Read read) {
	if (!now || !flags) return -1;
	if (held) { *now = __atomic_load_n(&l.mode, __ATOMIC_ACQUIRE); *flags = *now ? 0u : busy; return 0; }      // "busy" is asked again later, never latched
	const int rc = read(now, flags);
	if (rc == 0 && !(*flags & (busy | failed))) mode_note(l, *now);
	return rc;
}
// A mode asked for meanwhile: the one it has is simply confirmed (true, ok), any other has to wait (true, not ok). false = the card is there, ask it.
inline bool mode_set_held(const LastMode &l, bool held, uint32_t mode, uint32_t *now, bool *ok) {
	if (!held || !now || !ok) return false;
	*now = __atomic_load_n(&l.mode, __ATOMIC_ACQUIRE); *ok = *now != 0u && *now == mode;
	return true;
}
}
