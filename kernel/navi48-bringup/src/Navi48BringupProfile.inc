// 0.1.203: the settings of the running application (amd/n48_app_profile_pure.h; the idea is LACT's settings profiles, MIT).
//
// NVRAM navi48-profiles holds the slots (an administrator saves them once in RDNA4 Control). RDNA4 Control watches which application runs and sets
// "Navi48,Apply" to "profile:N"; slot 0 is the settings of this start. The property names a slot and carries no value, as for the other live settings.
// "profiles" reads the NVRAM text again after a save.
//
// The answer is "Navi48,Profile" = "<number> <slot> <word>: ..." (word: in force, waiting, refused, failed). A slot that is not asked for again within
// kHoldS goes back to 0: a game's settings do not outlive RDNA4 Control. The same slot asked for again sends nothing to the card.

// When a message may go out: never while a start or a wake is still bringing the displays to their rates, whose own sequence counts the messages of the
// power firmware. With a DisplayPort owner (the 160 / 165 Hz desk) kProfOwnerS after it is there, without one kProfNoOwnerS after the start or the wake.
static constexpr uint64_t kProfOwnerS = 15u, kProfNoOwnerS = 120u;
static constexpr uint32_t kProfBoostLookMs = 500u;      // 0.1.225: how often the busy boost is looked at (no register, no message unless its state changed)

void Navi48Bringup::profileSay(uint32_t slot, const char *text) {
	char line[224];
	snprintf(line, sizeof line, "%u %u %s", ++profSeq, slot, text);
	setProperty("Navi48,Profile", line);
}

void Navi48Bringup::profileQueue(uint32_t ms) {
	if (!profCall || __atomic_load_n(&liveHeld, __ATOMIC_ACQUIRE)) return;
	uint64_t when = 0;
	clock_interval_to_deadline(ms, kMillisecondScale, &when);
	thread_call_enter_delayed(profCall, when);
}

void Navi48Bringup::profileStart() {
	if (profCall) return;
	profCall = thread_call_allocate_with_options(profileTick, this, THREAD_CALL_PRIORITY_KERNEL, THREAD_CALL_OPTIONS_ONCE);
	if (!profCall) return;
	__atomic_store_n(&profReload, 1u, __ATOMIC_RELEASE);
	__atomic_store_n(&profFrom, navi48_uptime_s(), __ATOMIC_RELEASE);
	setProperty("Navi48,ProfileFields", "percent:MHz:boost:floor");      // 0.1.206: RDNA4 Control saves a fourth field only for a driver that reads it
	setProperty("Navi48,Profile", "0 0 ready: the settings of this start");
	profileQueue(5000);      // the power limit of the OC page goes out as soon as the displays' own start is over
}

void Navi48Bringup::profileTick(thread_call_param_t p, thread_call_param_t) {
	auto *self = static_cast<Navi48Bringup *>(p);
	if (self->isInactive() || __atomic_load_n(&self->liveHeld, __ATOMIC_ACQUIRE)) return;
	bool fresh = false;      // the values behind the slot may be new ones
	if (__atomic_exchange_n(&self->profReload, 0u, __ATOMIC_ACQ_REL)) {
		char t[160] = {}; const size_t n = ::navi48_nvram_text("navi48-profiles", t, sizeof t - 1);
		const bool ok = n48prof::parse(t, n, self->profTable);      // a wrong text: no slot at all
		fresh = true;
		char line[64]; snprintf(line, sizeof line, ok ? "%u saved" : "navi48-profiles malformed: no profile", self->profTable.count);
		self->setProperty("Navi48,Profiles", line);
	}
	uint32_t want = __atomic_load_n(&self->profWant, __ATOMIC_ACQUIRE);
	const uint64_t now = navi48_uptime_s();
	if (want && now >= __atomic_load_n(&self->profUntil, __ATOMIC_ACQUIRE)) {
		uint32_t expected = want;
		if (__atomic_compare_exchange_n(&self->profWant, &expected, 0u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
			N48LOG("app profile: slot %u was not asked for again for %u s: back to the settings of this start", want, n48prof::kHoldS);
			want = 0;
		} else want = expected;
	}
	const bool holds = amdgpu::smu_app_profile_current(self->dev);
	const bool same = want == self->profNow && !fresh && (holds || !amdgpu::smu_app_profile_needed(self->profTable, want) || self->profFailed);
	const bool boostFloor = amdgpu::idle_boost_floor(self->dev.doorbell.index.aligned), floorDue = same && amdgpu::smu_boost_floor_due(self->dev, boostFloor);      // 0.1.225
	// looks for the end of the slot's time, and for the start or the end of heavy work while the busy boost is on (or its floor is still in the card)
	const uint32_t nextLook = amdgpu::idle_boost_on() || boostFloor || floorDue ? kProfBoostLookMs : want ? 10000u : 0u;
	if (same && !floorDue) { if (nextLook) self->profileQueue(nextLook); return; }
	const n48captureboot::ReadTicket ticket(self->clockCaptureGate, &self->dev);
	const auto phase = __atomic_load_n(&self->s3Phase, __ATOMIC_ACQUIRE);
	const bool ready = (phase == 0 || phase == 3) && ticket.current(&self->dev) && self->pciDevice && self->rmmioMap && self->bar0Map &&
	    self->dev.rmmio == self->rmmio && self->dev.rmmioSize == self->rmmioSize && self->dev.bar0 == self->bar0 && self->dev.bar0Size == self->bar0Size &&
	    self->bar0WriteCombined() && gBringup.dev == &self->dev && gBringup.lastResult == kIOReturnSuccess &&
	    gBringup.reached == amdgpu::BringupStage::ComputeDispatch && !amdgpu::n1c_hung();
	const bool owned = amdgpu::smu_dp_policy_owned();
	if (!owned) self->profOwned = 0; else if (!self->profOwned) self->profOwned = now ? now : 1u;
	const bool settled = owned ? now >= self->profOwned + kProfOwnerS : now >= __atomic_load_n(&self->profFrom, __ATOMIC_ACQUIRE) + kProfNoOwnerS;
	if (floorDue) {      // only the boost's lowest clock: no profile line, no pause of a video
		const bool busy = !ready || !settled || amdgpu::smu_boost_floor_attempt(self->dev, ticket, boostFloor);
		self->profileQueue(busy && !n48vcnrt::besideVideo() ? 2000u : kProfBoostLookMs);
		return;
	}
	char text[176] = "waiting: the card is not ready";
	if (ready && !settled) snprintf(text, sizeof text, "waiting: the displays are still starting");
	bool done = true, again = false;
	if (!amdgpu::smu_app_profile_needed(self->profTable, want) && !want) snprintf(text, sizeof text, "in force: the settings of this start");
	else if (ready && settled) {
		// 0.1.208: beside a video on the DisplayPort desk the messages go out between two pictures. Where that way is not there (0.1.207): a video engine
		// that is only kept on for the next picture (or a playing video, for a profile that gives more) steps aside
		bool paused = false;
		if (owned && n48vcnrt::powerReserved() && !n48vcnrt::besideVideo()) {
			const auto video = n48vcnrt::use();
			const uint64_t asked = __atomic_load_n(&self->profAskedS, __ATOMIC_ACQUIRE);
			if (n48prof::mayPause(video, amdgpu::smu_app_profile_change(self->dev, self->profTable, want), now > asked ? now - asked : 0) && n48vcnrt::yieldBegin()) {
				paused = true;
				unsigned waited = 0;
				while (n48vcnrt::powerReserved() && waited < 3000u) { IOSleep(10); waited += 10u; }
				if (++self->profPauses <= 32u) N48LOG("app profile: the video engine (%s) %s after %u ms for slot %u", video == n48prof::Video::Playing ? "playing" : "resting",
				                                      n48vcnrt::powerReserved() ? "is STILL ON" : "is off", waited, want);
			}
		}
		again = amdgpu::smu_app_profile_attempt(self->dev, ticket, self->profTable, want, &done, text, sizeof text);
		if (paused) n48vcnrt::yieldSet(false);
	}
	else again = true;
	if (again) {
		if (fresh) __atomic_store_n(&self->profReload, 1u, __ATOMIC_RELEASE);
		if (self->profWaiting != want + 1u) { self->profWaiting = want + 1u; self->profileSay(want, text); }
		self->profileQueue(n48vcnrt::besideVideo() ? 250u : 2000u);
		return;
	}
	self->profWaiting = 0;
	self->profNow = want; self->profFailed = !done;
	const int own = want && done ? self->profTable.slot[want].boost : -1;
	const uint32_t bst = own >= 0 ? uint32_t(own) : ::navi48_nvram_u32("navi48-boost");
	if (!n48boost::nvram_once(bst) && (own >= 0 || self->profBoost)) {      // the saved mode comes back when a profile had its own
		const bool smart = n48boost::nvram_smart(bst);
		self->boostSet(bst, n48boost::nvram_always(bst) || smart, smart);
	}
	self->profBoost = own >= 0;
	char line[320];
	amdgpu::smu_tune_describe(line, sizeof line); self->setProperty("Navi48,Tune", line);
	self->profileSay(want, text);
	if (nextLook || amdgpu::idle_boost_on()) self->profileQueue(amdgpu::idle_boost_on() ? kProfBoostLookMs : nextLook);
	if (__atomic_load_n(&self->profWant, __ATOMIC_ACQUIRE) != want || __atomic_load_n(&self->profReload, __ATOMIC_ACQUIRE)) self->profileQueue(10);
}

// "profile:N" / "profiles" of setProperties; the caller has looked at the client's privilege.
IOReturn Navi48Bringup::profileAsk(const char *name) {
	if (!strcmp(name, "profiles")) {
		profFailed = false;
		__atomic_store_n(&profReload, 1u, __ATOMIC_RELEASE);
		profileQueue(1);
		return kIOReturnSuccess;
	}
	const int slot = n48prof::asked(name);
	if (slot < 0) return kIOReturnBadArgument;
	if (!profCall) return kIOReturnNotReady;
	__atomic_store_n(&profUntil, navi48_uptime_s() + n48prof::kHoldS, __ATOMIC_RELEASE);
	const uint32_t before = __atomic_exchange_n(&profWant, uint32_t(slot), __ATOMIC_ACQ_REL);
	if (before != uint32_t(slot)) { __atomic_store_n(&profAskedS, navi48_uptime_s(), __ATOMIC_RELEASE); profFailed = false; profileQueue(profPace.next(navi48_uptime_s())); }
	return kIOReturnSuccess;
}
