// The console surfaces are black when WindowServer goes away (rules: navi48_ws_close_clean_pure.h). Boot-arg navi48-wsclean=0 = off.
// Only memory is written: no display register, no flip, no link.
static bool wsCleanMayRepeat() {
	return !__atomic_load_n(&gDpWantClosing, __ATOMIC_ACQUIRE) &&
	       n48wsclean::repeat_ok(amdgpu::n1c_ws_active(), amdgpu::n1c_system_shutting_down(), __atomic_load_n(&amdgpu::gN48NoHwAccess, __ATOMIC_ACQUIRE) != 0u);
}
static uint32_t wsCleanRanges(n48wsclean::Range (&r)[5]) {
	if (!gDcn.dev || !gDcn.dev->bar0) return 0u;
	const uint64_t base = gDcn.dev->vramMcBase, window = gDcn.dev->bar0Size;
	uint32_t n = 0u;
	auto add = [&](uint64_t mc, uint64_t bytes) { if (n < 5u && n48wsclean::range_ok(mc, bytes, base, window)) r[n++] = { mc - base, bytes }; };
	if (gScan.haveConsole) add(gScan.consoleMc, gScan.consoleBytes);
	for (uint32_t i = 1u; i < 3u; ++i) {
		const n48scanx::ScanX &x = gSX[i];
		if (!x.haveConsole) continue;
		const uint64_t bytes = (uint64_t)x.pitchPx * 4ull * x.height;
		add(x.bufA, bytes); add(x.bufB, bytes);
	}
	return n;
}
// *dirty = surfaces that were not black in a small sample (diagnostic). Returns false when a stop condition ended it early.
static bool wsCleanOnce(bool repeat, uint32_t *surfaces, uint32_t *dirty, uint32_t *sample) {
	n48wsclean::Range r[5] {};
	const uint32_t n = wsCleanRanges(r);
	*surfaces = n; *dirty = 0u; *sample = 0u;
	for (uint32_t i = 0; i < n; ++i) {
		for (uint32_t k = 0; k < 64u; ++k) {
			const uint32_t v = *reinterpret_cast<volatile uint32_t *>(gDcn.dev->bar0 + r[i].off + ((r[i].bytes / 64u * k + 2048u) & ~3ull));
			if (v & 0x00FFFFFFu) { *dirty |= 1u << i; if (!*sample) *sample = v; break; }
		}
		for (uint64_t at = 0; at < r[i].bytes; at += n48wsclean::kChunk) {
			const bool fenced = __atomic_load_n(&amdgpu::gN48NoHwAccess, __ATOMIC_ACQUIRE) != 0u;
			if (fenced || (repeat && !wsCleanMayRepeat())) return false;
			const uint64_t left = r[i].bytes - at;
			amdgpu::bar0_memset_vram(*gDcn.dev, r[i].off + at, 0u, left < n48wsclean::kChunk ? left : n48wsclean::kChunk);
		}
	}
	if (n) amdgpu::amdgpu_hdp_flush(*gDcn.dev);
	return true;
}
// The frames a display still scans: at the high refresh rates the main display is not flipped to its console, it keeps the last frame.
// A slot is written only while its display is still acquired by the same generation, judged under that display's own lock before every chunk:
// the memory is freed only after the restore ended the acquisition, so a buffer that went to somebody else is never touched.
static uint32_t wsCleanSlots(bool repeat) {
	const uint64_t base = gDcn.dev->vramMcBase, window = gDcn.dev->bar0Size;
	uint32_t done = 0u;
	for (uint32_t inst = 0; inst < 3u; ++inst) {
		IOLock *l = inst == 0u ? gScan.lock : gSXLock[inst];
		if (!l) continue;
		uint32_t gen = 0u;
		for (uint32_t k = 0; k < n48scan::kMaxSlots; ++k) {
			uint64_t at = 0ull, mc = 0ull;
			for (;;) {
				if (__atomic_load_n(&amdgpu::gN48NoHwAccess, __ATOMIC_ACQUIRE) || (repeat && !wsCleanMayRepeat())) return done;
				IOLockLock(l);
				const n48scan::Table &t = inst == 0u ? gScan.tbl : gSX[inst].tbl;
				const bool mine = inst == 0u ? gScan.acquired && !gScan.restoring : gSX[inst].acquired && !gSX[inst].restoring;
				const uint32_t g = inst == 0u ? gScan.gen : gSX[inst].gen;
				const n48scan::Slot &slot = t.s[k];
				if (at == 0ull) { mc = slot.mc; if (!gen) gen = g; }
				bool more = mine && g == gen && slot.used && slot.mc == mc && at < slot.bytes && n48wsclean::range_ok(mc, slot.bytes, base, window);
				if (more) {
					const uint64_t left = slot.bytes - at, n = left < n48wsclean::kChunk ? left : n48wsclean::kChunk;
					amdgpu::bar0_memset_vram(*gDcn.dev, mc - base + at, 0u, n);
					at += n;
					if (at >= slot.bytes) { done |= 1u << (inst * 4u + k); more = false; }
				}
				IOLockUnlock(l);
				if (!more) break;
			}
		}
	}
	if (done) amdgpu::amdgpu_hdp_flush(*gDcn.dev);
	return done;
}
static void wsCleanRepeat(void *, wait_result_t) {
	uint32_t at = 0u, done = 0u, dirtyAll = 0u, first = 0u, slots = 0u;
	for (uint32_t i = 0; i < n48wsclean::kRepeats; ++i) {
		IOSleep(n48wsclean::kRepeatAtMs[i] - at); at = n48wsclean::kRepeatAtMs[i];
		if (!wsCleanMayRepeat()) break;
		uint32_t n = 0u, d = 0u, s = 0u;
		if (!wsCleanOnce(true, &n, &d, &s)) break;
		slots |= wsCleanSlots(true);
		++done; dirtyAll |= d; if (!first) first = s;
	}
	N48LOG("ws-close: console surfaces made black %u more time(s); drawn on again since the close: mask %#x (first pixel %08x); frames still held by a display: %#x", done, dirtyAll, first, slots);
	__atomic_store_n(&gWsCleanBusy, 0u, __ATOMIC_RELEASE);
	thread_terminate(current_thread());
}
void wsCloseClean() {
	uint32_t on = 1u;
	if (PE_parse_boot_argn("navi48-wsclean", &on, sizeof(on)) && !on) return;
	if (!gDcn.dev || !gDcn.dev->bar0 || __atomic_load_n(&amdgpu::gN48NoHwAccess, __ATOMIC_ACQUIRE)) return;
	const uint64_t t0 = ::now_ns();
	uint32_t n = 0u, d = 0u, s = 0u;
	const bool ok = wsCleanOnce(false, &n, &d, &s);
	const uint32_t slots = ok ? wsCleanSlots(false) : 0u;
	N48LOG("ws-close: %u console surface(s) made black before they are shown (%s, %llu us); not black before: mask %#x (first pixel %08x); shown frames black: %#x",
	       n, ok ? "complete" : "stopped", (unsigned long long)((::now_ns() - t0) / 1000ull), d, s, slots);
	if (!n || __atomic_exchange_n(&gWsCleanBusy, 1u, __ATOMIC_ACQ_REL)) return;
	thread_t th = nullptr;
	if (kernel_thread_start(&wsCleanRepeat, nullptr, &th) == KERN_SUCCESS) thread_deallocate(th);
	else __atomic_store_n(&gWsCleanBusy, 0u, __ATOMIC_RELEASE);
}
