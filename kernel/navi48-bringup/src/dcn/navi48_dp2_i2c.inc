// d30: DDC/CI (I2C over AUX) of the monitor on the SECOND DisplayPort link, for the aux framebuffer's IOFramebuffer::doI2CRequest. One phase per call
// (Navi48AuxOwner.h: a send or a reply, closed by its STOP; the 40 ms a monitor needs between the two are slept by the caller, outside every bracket). The
// framing, the DEFER rules and the budgets are the main display's (navi48_aux_owner_policy.cpp over RDNA4FB's i2cowner.hpp); the transport is the VRR look's
// (AUX registers of this link only; no lane, clock, stream or firmware access).
// A phase runs like a look of the VRR tick: gVrrProg raised under gVrrLookLock, then no display operation may hold the display. An operation that starts
// meanwhile waits for it (vrrOpWait, at most 400 ms; a phase ends within 100 ms) and the phase stops at its next transfer, after the STOP.
// Off: boot-arg navi48-d2ddc=0.
#include "navi48_dp2_i2c_pure.h"
namespace {
uint32_t gD2I2cLogs = 0; uint64_t gD2I2cOk = 0, gD2I2cBad = 0;
struct D2I2c { VrrAux aux; bool yielded; };
bool d2I2cOn() { static int k = -1; if (k < 0) { uint32_t v = 1; k = PE_parse_boot_argn("navi48-d2ddc", &v, sizeof(v)) && v == 0u ? 0 : 1; } return k == 1; }
bool d2I2cQuiet() {
	return gDcn.dev && gDcn.armed && !__atomic_load_n(&gVrrClosing, __ATOMIC_ACQUIRE) && !__atomic_load_n(&gDpWantS3Hold, __ATOMIC_ACQUIRE) && hdr2Up() && !dp2RateBusy() &&
	       (vrrQuiet() || hdr2InsideVideoHold());
}
int d2I2cXfer(void *p, uint8_t action, uint32_t address, const uint8_t *data, uint8_t length, uint8_t *reply, uint8_t capacity, uint8_t *actual) {
	D2I2c &c = *static_cast<D2I2c *>(p);
	*actual = 0;
	const bool stop = !(action & 0x40u) && length == 0u;      // the STOP goes out whatever happened: the monitor's bus is never left open
	if (!stop && !d2I2cQuiet()) { c.yielded = true; return -1; }
	if (!gDcn.dev) return -1;
	uint8_t wire[20] = {}; size_t bytes = 0; unsigned n = 0;
	if (!EdidAux::encodeRequest(action, address, data, length, wire, bytes)) return -1;
	const int rc = dcn41_aux1_raw(&c.aux.io, &c.aux.st, wire, (unsigned)bytes, reply, capacity, &n);
	*actual = (uint8_t)n;
	return rc;
}
void d2I2cDelay(void *, unsigned us) { vrrAuxDelay(nullptr, us); }
uint64_t d2I2cNow(void *) { return ::now_ns() / 1000ull; }
}
// d31: the aux framebuffer asks this ONCE, at its start, which is before vrrArm makes the lock: the answer is the switch alone (d30 also asked for the lock, so it
// said "no" and the bus was never published). A phase that comes before the lock exists is answered "not ready".
bool dp2I2cOffered() {
	N48LOG("DP2 DDC: the aux framebuffer asks for the monitor's control bus: %s", d2I2cOn() ? "offered" : "off (boot-arg navi48-d2ddc=0)");
	return d2I2cOn();
}
bool dp2I2cPhase(const n48auxowner::Request &q, n48auxowner::Reply &r) {
	r = n48auxowner::Reply{};
	if (!d2I2cOn()) { r.status = n48auxowner::Unsupported; return true; }
	IOLock *const lock = __atomic_load_n(&gVrrLookLock, __ATOMIC_ACQUIRE);
	if (!lock) { r.status = n48auxowner::NotReady; return true; }
	if (!n48auxowner::validatePhase(q)) { r.status = n48auxowner::Argument; return true; }
	if (!n48dp2i2c::allowed(q)) { r.status = n48auxowner::Unsupported; return true; }
	D2I2c c {};
	c.aux.io = dcn41_aux1_io{ &c.aux, vrrAuxRead, vrrAuxWrite, vrrAuxGuard, vrrAuxDelay };
	const n48auxowner::Environment env { &c, d2I2cXfer, d2I2cDelay, d2I2cNow };
	IOLockLock(lock);
	__atomic_store_n(&gVrrProg, 1u, __ATOMIC_SEQ_CST);
	if (!d2I2cQuiet()) r.status = n48auxowner::Busy;
	else {
		c.aux.delta = dp2e::R.kAuxDelta;
		(void)n48auxowner::executePhase(env, q, r);
		if (c.yielded && r.status != n48auxowner::Ok) r.status = n48auxowner::Busy;      // a display operation came first: the caller asks again
	}
	__atomic_store_n(&gVrrProg, 0u, __ATOMIC_SEQ_CST);
	static uint64_t serial = 0;
	r.serial = q.serial ? q.serial : ++serial; r.round = q.round + 1u;      // the caller's second phase (the reply) names them
	const uint64_t ok = r.status == n48auxowner::Ok ? ++gD2I2cOk : gD2I2cOk, badN = r.status == n48auxowner::Ok ? gD2I2cBad : ++gD2I2cBad;
	const bool say = gD2I2cLogs < 24u; if (say) ++gD2I2cLogs;
	IOLockUnlock(lock);
	if (say) N48LOG("DP2 DDC: send %02x (%u bytes, first %02x) reply %02x (%u): status %u (0 ok 1 busy 2 not ready 5 no device 6 timeout 7 io), sent %u received %u; ok %llu, not ok %llu",
	                q.sendAddress, q.sendBytes, q.sendBytes ? q.data[0] : 0u, q.replyAddress, q.replyBytes, r.status, r.sent, r.received, (unsigned long long)ok, (unsigned long long)badN);
	return true;
}
