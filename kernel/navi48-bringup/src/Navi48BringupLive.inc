// 0.1.199: settings that change while the system runs: the busy boost, the undervolt / power limit and the fan curve.
//
// RDNA4 Control saves a setting in NVRAM (macOS asks for the administrator's password there) and then sets the property "Navi48,Apply" of this
// service to the NAME of what it saved: "tune", "fan" or "boost". The property carries no value: the driver reads the saved one from NVRAM and
// checks it exactly as at a start, so this door cannot ask for anything an administrator has not saved, and asking twice changes nothing.
// The answer is "Navi48,Live" = "<number> <word>: ..." (the number grows with every answer; the word: applied, waiting, refused, rejected, not now, failed).
//
// 0.1.202: only the busy boost changes while the system runs. An OverDrive import can replace the firmware's clock policy (kernel_smu_704_boot.inc says
// so of the start's own import, which is why every clock floor comes after it): with the displays at 160 / 165 Hz that policy is what holds the
// memory and display clocks. On the owner's card (25 Dec 2026) all three imports made at 160 Hz ended in a restart within minutes, once with the 4K
// picture coming and going, one of them a fan curve alone. "tune" and "fan" are therefore refused ("Navi48,LiveSettings" = "boost") and what is saved
// goes out at the next start, before any floor and any high refresh rate. NVRAM navi48-livetune=1 allows them again, for measuring only.
//
// 0.1.204: those three imports named too little (n48_tune_live_pure.h, 0.1.202): each put settings back to stock that were not to change, one of them the
// raised memory clock the displays were standing on. No import with the full mask has been made at 160 Hz yet. NVRAM navi48-livetune=2 allows "fan"
// alone, with the full mask, the clock floors sent again right behind it and the power limit and highest clock of the profile after that. A trial until
// it is measured.
//
// "stats" (0.1.200) asks for one reading of the card for the page that shows it: "Navi48,Stats", a dictionary with the keys the RX 9060 XT has in
// PerformanceStatistics (amd/n44_sensors.h) and "Status". It is the temperature reading of selector 35 (n48_thermal_monitor_pure.h: under the kept
// DisplayPort owner, three messages, at most once a second, no reading while the video engine is on); nobody asks, nothing is read.
//
// The card's settings are touched only by liveTick, on its own thread call: at most four short messages under the owners of kernel_smu_tune_live.inc. While
// the video engine or a display change has the mailbox it waits (2 s steps, at most ten minutes); what is saved is applied at the next start anyway.

#include "Navi48ThermalABI.h"
#include "amd/n48_thermal_monitor_pure.h"
#include "amd/n44_sensors.h"

static uint64_t navi48_uptime_s() {
	uint64_t t = 0, ns = 0;
	clock_get_uptime(&t);
	absolutetime_to_nanoseconds(t, &ns);
	return ns / 1000000000ull;
}

static constexpr uint32_t kLiveTune = 1u, kLiveFan = 2u, kLiveStats = 4u, kLiveStepMs = 2000u, kLiveTries = 300u;

void Navi48Bringup::boostSet(uint32_t nvram, bool on, bool smart) {
	amdgpu::idle_boost_set(on, smart);
	setProperty("Navi48,BusyBoost", !on ? "off"
	    : smart ? "on, smart (NVRAM navi48-boost=3): as with 2, but browsers, video and window-only programs do not arm it (12 ms in 100 ms, held 1 s)"
	    : nvram == 2u ? "on (NVRAM navi48-boost=2): no idle poke while application queues keep the GPU busy (12 ms in 100 ms, held 250 ms)"
	                  : "on for this boot (NVRAM navi48-boost=1): no idle poke while application queues keep the GPU busy (12 ms in 100 ms, held 250 ms)");
}

void Navi48Bringup::liveSay(const char *text) {
	char line[224];
	snprintf(line, sizeof line, "%u %s", __atomic_add_fetch(&liveSeq, 1u, __ATOMIC_RELAXED), text);
	setProperty("Navi48,Live", line);
}

void Navi48Bringup::liveStart() {
	if (liveCall) return;
	liveCall = thread_call_allocate_with_options(liveTick, this, THREAD_CALL_PRIORITY_KERNEL, THREAD_CALL_OPTIONS_ONCE);
	const uint32_t trial = ::navi48_nvram_u32("navi48-livetune");
	liveAllowed = trial == 1u ? kLiveTune | kLiveFan : trial == 2u ? kLiveFan : 0u;
	if (!liveCall) return;
	setProperty("Navi48,Live", "0 ready: settings can be changed while the system runs");
	setProperty("Navi48,LiveSettings", liveAllowed == (kLiveTune | kLiveFan) ? "boost tune fan" : liveAllowed ? "boost fan" : "boost");
}

void Navi48Bringup::liveQueue(uint32_t ms) {
	if (!liveCall || __atomic_load_n(&liveHeld, __ATOMIC_ACQUIRE)) return;
	uint64_t when = 0;
	clock_interval_to_deadline(ms, kMillisecondScale, &when);
	thread_call_enter_delayed(liveCall, when);
}

// Held: nothing starts, and an attempt that runs (some milliseconds, with the marker some hundred) has ended when this returns.
void Navi48Bringup::liveHold(bool on) {
	if (!liveCall) return;
	__atomic_store_n(&liveHeld, on ? 1u : 0u, __ATOMIC_RELEASE);
	if (on) {
		if (profCall) { thread_call_cancel_wait(profCall); thread_call_cancel_wait(profCall); }      // 0.1.203
		thread_call_cancel_wait(liveCall);
		thread_call_cancel_wait(liveCall);      // a running attempt may have queued itself again before it saw the flag
	} else {
		if (__atomic_load_n(&liveWant, __ATOMIC_ACQUIRE)) liveQueue(5000);
		__atomic_store_n(&profFrom, navi48_uptime_s(), __ATOMIC_RELEASE);
		profileQueue(5000);      // 0.1.203: after a sleep the power firmware is a new one: the profile (or the OC page's power limit) goes out again
	}
}

void Navi48Bringup::liveStop() {
	if (!liveCall) return;
	liveHold(true);
	thread_call_free(liveCall);
	liveCall = nullptr;
	if (profCall) { thread_call_free(profCall); profCall = nullptr; }
}

void Navi48Bringup::liveStats() {
	OSDictionary *d = OSDictionary::withCapacity(64);
	if (!d) return;
	auto number = [&](const char *key, uint64_t value, bool present, unsigned bits) {
		if (!present) return;
		if (OSNumber *n = OSNumber::withNumber(value, bits)) { (void)d->setObject(key, n); n->release(); }
	};
	const char *status = "no reading: no DisplayPort monitor holds the card's clocks";
	if (amdgpu::smu_dp_policy_owned()) {
		Navi48ThermalReading r;
		status = "no reading: the card is busy (video, a display change)";
		if (!n48dcn::thermalMonitorRead(&r) && r.rc == 0) {
			amdgpu::SmuMetrics m;
			static_assert(sizeof m <= sizeof r.raw, "the metrics are the first part of the copied table");
			memcpy(&m, r.raw, sizeof m);
			n44sensors::statistics(m, true, number);
			status = "read";
			{	// 0.1.202: the clocks the displays stand on, when one of them moves (the first 64 changes)
				static const uint8_t kWatch[] = {amdgpu::SMUClk::UCLK, amdgpu::SMUClk::FCLK, amdgpu::SMUClk::DISPCLK, amdgpu::SMUClk::DPPCLK, amdgpu::SMUClk::DCFCLK};
				static uint32_t last[sizeof kWatch], lines;
				bool moved = false;
				for (unsigned i = 0; i < sizeof kWatch; i++) { const uint32_t v = m.CurrClock[kWatch[i]]; if (v > last[i] + 8u || v + 8u < last[i]) moved = true; }
				if (moved && lines < 64u) {
					lines++;
					for (unsigned i = 0; i < sizeof kWatch; i++) last[i] = m.CurrClock[kWatch[i]];
					N48LOG("live stats: clocks now: memory %u, fabric %u, DISPCLK %u, DPPCLK %u, DCFCLK %u MHz (memory activity %u %%, average %u / %u MHz)", last[0], last[1], last[2], last[3], last[4],
					       m.AverageUclkActivity, m.AverageMemclkFrequencyPreDs, m.AverageMemclkFrequencyPostDs);
				}
			}
		} else if (r.refusal == uint32_t(n48tmon::Refusal::TooSoon)) {      // the last reading is less than a second old and stays
			d->release();
			return;
		} else if (r.refusal == uint32_t(n48tmon::Refusal::Faulted)) status = "no reading: the power firmware did not answer earlier in this session";
	}
	n44sensors::Vram vram{};
	vram.valid = amdgpu::n1c_vram_stats(dev, vram.used, vram.available);
	n44sensors::memoryStatistics(vram, number);
	number("Reading", __atomic_add_fetch(&liveReadings, 1u, __ATOMIC_RELAXED), true, 32);
	if (OSString *s = OSString::withCString(status)) { (void)d->setObject("Status", s); s->release(); }
	setProperty("Navi48,Stats", d);
	d->release();
}

void Navi48Bringup::liveTick(thread_call_param_t p, thread_call_param_t) {
	auto *self = static_cast<Navi48Bringup *>(p);
	if (self->isInactive() || __atomic_load_n(&self->liveHeld, __ATOMIC_ACQUIRE)) return;
	uint32_t want = __atomic_exchange_n(&self->liveWant, 0u, __ATOMIC_ACQ_REL);
	if (!want) return;
	const bool stats = (want & kLiveStats) != 0u;
	want &= ~kLiveStats;
	if (stats && !want) {      // a reading alone: a change that waits keeps its own clock
		const auto phase = __atomic_load_n(&self->s3Phase, __ATOMIC_ACQUIRE);
		if ((phase == 0 || phase == 3) && gBringup.dev == &self->dev && gBringup.reached == amdgpu::BringupStage::ComputeDispatch && !amdgpu::n1c_hung()) self->liveStats();
		return;
	}
	const bool last = ++self->liveTries >= kLiveTries;
	const n48captureboot::ReadTicket ticket(self->clockCaptureGate, &self->dev);
	const auto phase = __atomic_load_n(&self->s3Phase, __ATOMIC_ACQUIRE);
	const bool ready = (phase == 0 || phase == 3) && ticket.current(&self->dev) && self->pciDevice && self->rmmioMap && self->bar0Map &&
	    self->dev.rmmio == self->rmmio && self->dev.rmmioSize == self->rmmioSize && self->dev.bar0 == self->bar0 && self->dev.bar0Size == self->bar0Size &&
	    self->bar0WriteCombined() && gBringup.dev == &self->dev && gBringup.lastResult == kIOReturnSuccess &&
	    gBringup.reached == amdgpu::BringupStage::ComputeDispatch && !amdgpu::n1c_hung();
	char text[192] = "not now: the card is not ready";
	const bool again = ready ? amdgpu::smu_tune_live_attempt(self->dev, ticket, (want & kLiveTune) != 0u, (want & kLiveFan) != 0u, last, text, sizeof text) : !last;
	if (again) {
		(void)__atomic_fetch_or(&self->liveWant, want, __ATOMIC_ACQ_REL);
		if (self->liveTries == 1u) self->liveSay(ready ? text : "waiting: the card is not ready");
		self->liveQueue(kLiveStepMs);
		return;
	}
	self->liveTries = 0;
	char line[320];
	amdgpu::smu_tune_describe(line, sizeof line); self->setProperty("Navi48,Tune", line);
	amdgpu::smu_fan_generic_describe(line, sizeof line); self->setProperty("Navi48,FanSettings", line);
	{ bool zeroOn = false; uint64_t epoch = 0;
	  if (amdgpu::smu_zero_rpm_policy(&zeroOn, &epoch)) self->setProperty("Navi48,FanPolicy", zeroOn ? "zero-rpm on (firmware default: fans stand still while cool)" : "zero-rpm off (fans always turn)"); }
	self->liveSay(text);
	N48LOG("live settings: %s", text);
	__atomic_store_n(&self->profReload, 1u, __ATOMIC_RELEASE);      // 0.1.204: the profile's power limit and highest clock are read and, where they moved, sent again
	self->profileQueue(1);
	if (__atomic_load_n(&self->liveWant, __ATOMIC_ACQUIRE)) self->liveQueue(10);      // asked for again meanwhile
}

IOReturn Navi48Bringup::setProperties(OSObject *properties) {
	OSDictionary *probe = OSDictionary::withCapacity(1);      // the class object is taken from an instance: no new link-time symbol (Navi48UserClient.cpp)
	if (!probe) return kIOReturnNoMemory;
	OSDictionary *d = static_cast<OSDictionary *>(OSMetaClassBase::safeMetaCast(properties, probe->getMetaClass()));
	probe->release();
	OSObject *v = d ? d->getObject("Navi48,Apply") : nullptr;
	OSString *s = v ? static_cast<OSString *>(OSMetaClassBase::safeMetaCast(v, OSString::metaClass)) : nullptr;
	if (!s) return super::setProperties(properties);
	if (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess &&
	    IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeLocalUser) != kIOReturnSuccess) return kIOReturnNotPrivileged;
	if (!liveCall || isInactive() || __atomic_load_n(&liveHeld, __ATOMIC_ACQUIRE)) return kIOReturnNotReady;
	if (s->isEqualTo("boost")) {
		const uint32_t bst = ::navi48_nvram_u32("navi48-boost");
		if (n48boost::nvram_once(bst)) return kIOReturnUnsupported;      // 1 = "the next start only": not a mode to switch to
		const bool smart = n48boost::nvram_smart(bst), on = n48boost::nvram_always(bst) || smart;
		if (!profBoost) boostSet(bst, on, smart);      // 0.1.203: a running profile keeps its own until it ends
		char text[64];
		snprintf(text, sizeof text, "applied: busy boost %s%s", !on ? "off" : smart ? "smart" : "always", profBoost ? " (after the profile)" : "");
		liveSay(text);
		N48LOG("live settings: %s", text);
		return kIOReturnSuccess;
	}
	if (const char *name = s->getCStringNoCopy()) if (!strncmp(name, "profile", 7)) return profileAsk(name);
	const uint32_t bit = s->isEqualTo("tune") ? kLiveTune : s->isEqualTo("fan") ? kLiveFan : s->isEqualTo("stats") ? kLiveStats : 0u;
	if (!bit) return kIOReturnBadArgument;
	if (bit != kLiveStats && !(bit & liveAllowed)) return kIOReturnUnsupported;      // saved for the next start
	const uint32_t before = __atomic_fetch_or(&liveWant, bit, __ATOMIC_ACQ_REL);
	if (bit == kLiveStats) {
		if (!before) liveQueue(1);      // while a change waits for the card, its own next step comes first and no reading is taken
		return kIOReturnSuccess;
	}
	__atomic_store_n(&liveTries, 0u, __ATOMIC_RELEASE);
	liveQueue(1);
	return kIOReturnSuccess;
}
