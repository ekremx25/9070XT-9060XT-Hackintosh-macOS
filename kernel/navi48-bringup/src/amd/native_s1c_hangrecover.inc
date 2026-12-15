// native_s1c_hangrecover.inc — part of native_s1c.cpp: G1 hang recovery and diagnostic test context
// ==== 0.0.623: GPU-apps stage G1, hang recovery (boot-arg navi48-g1=1; default OFF) ================================================================
// The pure half is native_g1_pure.h (decisions, plan, bounds, the run templates; host-tested by tests/native_g1_test.cpp). This is the kernel
// environment those templates run against. What it may touch, and nothing else:
//   - a kernel-owned TEST CONTEXT: the ordinary native session (n1c_open: every gate, the exclusivity CAS, a fresh VMID-8 tree) that no user client
//     owns (hello stays false, so no selector reaches it) with ONE 16 KiB visible-VRAM BO mapped R|W|X|UC at g1::kTestVa;
//   - the kernel GFX ring through ring_submit (the one ring writer; 0.0.623-0.0.626: ring_emit), and, for the recovery methods only: ring memory outside the live range (NOPs), the
//     MES RESET / REMOVE_QUEUE / ADD_QUEUE frames for GFX pipe 0 queue 0 (the queue amdgpu_init's PM4Test mapped with map_legacy_kq), the MQD memory
//     (cp_gfx_mqd_init: memory only), the CP write-back rptr / wptr words and the software ring counters;
//   - the HUNG latch: set through hang_from_wait (the client path), cleared ONLY by G1Env::clear_latch, which only recover_run calls after a VERIFIED probe.
// It writes no register ITSELF (no register-write macro appears in this block), but the calls it makes do (0.0.626 correction; see the header comment): the MES and ring doorbells, GRBM_GFX_CNTL (cp_dump_gfx_hqd), the TLB invalidate (flush_vmid), CONTEXT8 (program_root) and the HDP flush. It never touches PSP, SMU, DCN or a GRBM soft reset.
static volatile UInt32 gG1Latch = n48native::g1::kLatchUnset;
bool n1c_g1_latched_on() {
    UInt32 l = gG1Latch;
    if (l == n48native::g1::kLatchUnset) {
        uint32_t v = 0;
        const bool present = PE_parse_boot_argn("navi48-g1", &v, sizeof(v));
        if (OSCompareAndSwap(n48native::g1::kLatchUnset, n48native::g1::latch_value(present, v), &gG1Latch))
            N1C_LOG("boot-arg navi48-g1 %s: the G1 hang-recovery verbs (hangtest / hangrecover / hangstat) are %s for this boot",
                    present ? (v == 1u ? "=1" : "present but not 1") : "absent", n48native::g1::latch_is_on(gG1Latch) ? "ENABLED" : "OFF");
        l = gG1Latch;
    }
    return n48native::g1::latch_is_on(l);
}

namespace {
struct G1State {
    bool holds;                    // the test context holds the native session (written only under gG1Lock)
    bool resetAcked;               // the MOST RECENT MES RESET on THIS held hang was acked (remap then adds remove_queue_after_reset, sched >= 0x5a; a standalone remap needs it)
    uint64_t hungSeq;              // the seqno of the hang IB
    uint64_t liveStart;            // the write counter at the start of the oldest unretired submission (the hang IB's, or 0 after a remap)
    uint64_t boOff;                // the test BO's BAR0 offset
    uint32_t attempts;             // attempts made on this held hang
    n48native::g1::Attempt att[n48native::g1::kMaxAttempts];
    uint32_t attRptr[n48native::g1::kMaxAttempts], attCpStat[n48native::g1::kMaxAttempts];
    uint32_t lastCode, lastMethod, tests, recovered, failedRuns;
    N1cRef   ref;                  // The test context's session (slot 0, VMID 8)
};
G1State gG1;
IOLock *gG1Lock;
}

static bool g1_holds() { return gG1.holds; }   // (G2) n1c_open refuses every open while a test context holds the GPU (switch ON)
static uint32_t g1_cp_stat() { return RREG32(*gCtx->dev, SOC15_REG_OFFSET_BIDX(*gCtx->dev, IPBlock::GC, 0, 0x0F40u)); }   // CP_STAT (read only), as hang_log
static uint32_t g1_rptr() { sysmem_rmb(); return gCtx->cp.rptr_cpu ? *gCtx->cp.rptr_cpu : 0u; }

// NOP every ring dword outside the live range [gG1.liveStart, gWc). Caller holds gCliLock; the ring lock is taken here.
static void g1_scrub_ring() {
    CPContext &cp = gCtx->cp;
    IOLockLock(gRingLock);
    const uint32_t mask = cp.ring_ptr_mask;
    auto *ring = static_cast<volatile uint32_t *>(cp.ring_cpu);
    uint32_t n = 0;
    if (gWc - gG1.liveStart <= (uint64_t)cp.ring_size_dwords) {
        for (uint32_t i = 0; i < cp.ring_size_dwords; i++)
            if (!n48native::g1::in_live_range(i, gG1.liveStart, gWc, mask)) { ring[i] = cp_p3_nop1(); n++; }
    }
    sysmem_wmb();
    IOLockUnlock(gRingLock);
    N1C_LOG("g1: ring scrub: %u of %u dwords outside the live range [%llu, %llu) set to NOP", n, cp.ring_size_dwords,
            (unsigned long long)gG1.liveStart, (unsigned long long)gWc);
}

struct G1Env {
    BringupContext *ctx;
    uint64_t now_ns() { return amdgpu::now_ns(); }
    void relax(uint64_t el) { wait_relax(el); }   // C3c-1
    uint64_t retired() { return retired_now(emitted_now()); }

    // ---- hangtest ----
    uint32_t open_test() {
        const IOReturn rc = n1c_open(*ctx, false, &gG1.ref);
        if (rc == kIOReturnSuccess) { gG1.holds = true; gG1.resetAcked = false; gG1.attempts = 0; }
        return (uint32_t)rc;
    }
    uint32_t setup_bo() {
        using namespace n48native::g1;
        DeviceContext &dev = *gCtx->dev;
        IOLockLock(gCliLock);
        Session *s = &gSess;
        uint32_t rc = kOk;
        do {
            if (!s->open || s->id != gG1.ref.id || gG1.ref.slot != 0u || s->hello || s->nBos != 0u) { rc = kNotReady; break; }   // the context is ours: fresh, no client, no BO
            VRAMAllocation a {};
            if (!gCtx->gmc.vram_alloc.alloc(kTestBytes, kArenaBlockBytes, &a)) { rc = kNoMemory; break; }
            const uint64_t off = a.gpu_va - gCtx->gmc.vram_start;
            if (a.size < kTestBytes || off + a.size > dev.bar0Size) { gCtx->gmc.vram_alloc.free(a); rc = kNoMemory; break; }
            bar0_memset_vram(dev, off, 0, kTestBytes);
            Bo b {};
            b.kind = kBoVis; b.uc = true; b.size = kTestBytes; b.mc = a.gpu_va; b.a = a;
            s->bo[1] = b; s->boUsed[1] = 1; s->nBos = 1; if (s->bosHi < 2u) s->bosHi = 2u; s->vramBytes += kTestBytes;   // an ordinary BO of the session: close frees it, HUNG leaks it
            gG1.boOff = off;
            const uint32_t vmf = N48N_VM_PAGE_READABLE | N48N_VM_PAGE_WRITEABLE | N48N_VM_PAGE_EXECUTABLE | N48N_VM_MTYPE_UC;
            PtMem mem{ s };
            rc = pt_map(s->rootPa, kTestVa, kTestBytes / kPage, pa_of_mc(a.gpu_va), leaf_flags(vmf, true, false), mem);
            if (rc != kOk) break;
            s->maps[0] = VaEnt{ kTestVa, kTestBytes, 0, 1u, vmf };
            if (s->mapsHi < 1u) s->mapsHi = 1u;
            amdgpu_hdp_flush(dev);
            rc = flush_vmid(kNativeVmid);
        } while (false);
        IOLockUnlock(gCliLock);
        N1C_LOG("g1 hangtest: test BO %s (rc %#x): 16 KiB visible VRAM at BAR0 %#llx mapped R|W|X|UC at VMID-8 VA %#llx",
                rc == kOk ? "ready" : "NOT ready", rc, (unsigned long long)gG1.boOff, (unsigned long long)kTestVa);
        return rc;
    }
    n48native::g1::ProbeSub submit_hang() {
        using namespace n48native::g1;
        DeviceContext &dev = *gCtx->dev;
        ProbeSub ps{ kOk, 0ull, 0u };
        IOLockLock(gCliLock);
        uint32_t ib[kWaitDw];
        const uint32_t ndw = emit_wait_never(ib, kTestVa + kPollOff);
        bar0_memcpy_to_vram(dev, gG1.boOff + kHangIbOff, ib, ndw * 4u);
        amdgpu_hdp_flush(dev);
        const uint64_t va = kTestVa + kHangIbOff;
        const uint32_t by = ndw * 4u;
        uint64_t seq = 0;
        gG1.liveStart = gWc;
        ps.rc = ring_submit(&gSess, &va, &by, 1u, false, 0ull, &seq);   // The one submit path (seqno, packet and ring under gRingLock), VMID 8 (slot 0)
        ps.seq = seq;
        gG1.hungSeq = seq;
        IOLockUnlock(gCliLock);
        N1C_LOG("g1 hangtest: WAIT_REG_MEM(equal %#x, poll VA %#llx) IB at VA %#llx submitted as seq %llu (rc %#x), ring [%llu, %llu)",
                kWaitRefNever, (unsigned long long)(kTestVa + kPollOff), (unsigned long long)va, (unsigned long long)seq, ps.rc,
                (unsigned long long)gG1.liveStart, (unsigned long long)gWc);
        return ps;
    }
    void latch_hang() {
        N1C_LOG("g1 hangtest: seq %llu did not retire in 2 s: latching HUNG through the client path (rptr %u, CP_STAT %#x)",
                (unsigned long long)gG1.hungSeq, g1_rptr(), g1_cp_stat());
        hang_from_wait();
    }
    void close_test(const char *how) {
        n1c_close(gG1.ref, how);
        gG1.holds = false;
    }

    // ---- hangrecover ----
    uint32_t act(uint32_t method, bool resetAcked) {
        using namespace n48native::g1;
        DeviceContext &dev = *gCtx->dev;
        CPContext &cp = gCtx->cp;
        MESContext &mes = gCtx->mes;
        if (method == kMethRelease) {
            IOLockLock(gCliLock);
            const uint32_t v = kWaitRefNever;
            bar0_memcpy_to_vram(dev, gG1.boOff + kPollOff, &v, sizeof(v));
            amdgpu_hdp_flush(dev);
            IOLockUnlock(gCliLock);
            N1C_LOG("g1 hangrecover release: the CPU wrote %#x to the poll dword (a harness control: the WAIT_REG_MEM may now end)", v);
            return kOk;
        }
        if (method == kMethMesReset) {
            IOLockLock(gCliLock);
            g1_scrub_ring();
            IOLockUnlock(gCliLock);
            const kern_return_t r = mes_reset_legacy_gfx_queue(dev, mes, 0u, 0u, kNativeVmid, cp.mqd_bus, cp.doorbell_index, cp.wptr_gpu_addr);
            gG1.resetAcked = (r == kIOReturnSuccess);   // (F2) the MOST RECENT RESET's verdict (a later failed RESET clears it), never sticky-true
            N1C_LOG("g1 hangrecover mesreset: MES RESET(reset_legacy_gfx, pipe 0 queue 0 vmid %u) %s (%#x); rptr %u CP_STAT %#x", kNativeVmid,
                    r == kIOReturnSuccess ? "ACKED" : "NOT acked", r, g1_rptr(), g1_cp_stat());
            return (uint32_t)r;
        }
        if (method == kMethRemap) {
            const bool after = unmap_after_reset(resetAcked || gG1.resetAcked, mes.sched_version & kMES_VERSION_MASK);
            const uint32_t fl = kRemoveQueueFlag_unmap_legacy_queue | (after ? kRemoveQueueFlag_remove_after_reset : 0u);
            kern_return_t r = mes_remove_hw_queue_flags(dev, mes, kMESQueueType_GFX, 0u, 0u, cp.doorbell_index, fl);
            N1C_LOG("g1 hangrecover remap: MES REMOVE_QUEUE(GFX pipe 0 queue 0, flags %#x) %s (%#x)", fl, r == kIOReturnSuccess ? "ACKED" : "NOT acked", r);
            if (r != kIOReturnSuccess) return (uint32_t)r;    // the queue's state is unknown: no re-init, no ADD_QUEUE
            cp.kgq_mapped = false; gCtx->kgqMapped = false;
            // amdgpu_gfx_mqd_reset_restore: ring->wptr = 0, *wptr_cpu_addr = 0, amdgpu_ring_clear_ring (the whole ring to NOP).
            IOLockLock(gCliLock);
            IOLockLock(gRingLock);
            auto *ring = static_cast<volatile uint32_t *>(cp.ring_cpu);
            for (uint32_t i = 0; i < cp.ring_size_dwords; i++) ring[i] = cp_p3_nop1();
            *cp.rptr_cpu = 0u;
            *reinterpret_cast<volatile uint64_t *>(static_cast<uint8_t *>(cp.wb_cpu) + kCPWBOffsetWptr) = 0ull;
            gWc = 0ull; cp.wptr = 0u; gG1.liveStart = 0ull;
            sysmem_wmb();
            IOLockUnlock(gRingLock);
            IOLockUnlock(gCliLock);
            r = cp_gfx_mqd_init(dev, cp);                       // memory only: the MQD as the boot built it (rptr 0, wptr 0, active 1)
            if (r == kIOReturnSuccess) r = cp_map_gfx_kgq_mes(dev, cp, mes);   // MES ADD_QUEUE(map_legacy_kq), as PM4Test at boot
            if (r == kIOReturnSuccess) gCtx->kgqMapped = true;
            N1C_LOG("g1 hangrecover remap: ring cleared, counters 0, MQD re-initialised, ADD_QUEUE(map_legacy_kq) %s (%#x); rptr %u CP_STAT %#x",
                    r == kIOReturnSuccess ? "ACKED" : "NOT acked", r, g1_rptr(), g1_cp_stat());
            return (uint32_t)r;
        }
        return kBadArg;
    }
    n48native::g1::ProbeSub submit_probe(uint32_t idx) {
        using namespace n48native::g1;
        DeviceContext &dev = *gCtx->dev;
        ProbeSub ps{ kOk, 0ull, probe_magic(idx) };
        IOLockLock(gCliLock);
        const uint32_t zero = 0u;
        bar0_memcpy_to_vram(dev, gG1.boOff + kProbeOff, &zero, sizeof(zero));
        uint32_t ib[5];
        ib[0] = pm4_header(kPM4OpWriteData, 3u);
        ib[1] = pm4_write_data_control(kPM4WriteDataEngineME, kPM4WriteDataDstSelMemory, true);
        ib[2] = (uint32_t)((kTestVa + kProbeOff) & 0xFFFFFFFFull);
        ib[3] = (uint32_t)((kTestVa + kProbeOff) >> 32);
        ib[4] = ps.magic;
        bar0_memcpy_to_vram(dev, gG1.boOff + kProbeIbOff, ib, sizeof(ib));
        amdgpu_hdp_flush(dev);
        const uint64_t va = kTestVa + kProbeIbOff;
        const uint32_t by = (uint32_t)sizeof(ib);
        uint64_t seq = 0;
        ps.rc = ring_submit(&gSess, &va, &by, 1u, false, 0ull, &seq);   // The one submit path
        ps.seq = seq;
        IOLockUnlock(gCliLock);
        return ps;
    }
    uint32_t probe_data() { return RBAR0_32(*gCtx->dev, gG1.boOff + n48native::g1::kProbeOff); }
    // The ONLY place HUNG is cleared. recover_run calls it only when may_clear (this attempt's probe retired AND read back).
    void clear_latch() {
        const uint64_t em = emitted_now(), re = retired_now(em);
        IOLockLock(gHangLock);
        gHang.hung = false;
        gHang.lastRetired = re;
        gHang.tProgress = amdgpu::now_ns();
        IOLockUnlock(gHangLock);
        N1C_LOG("g1: HUNG CLEARED after a verified probe (seq emitted %llu retired %llu); Navi48,Ready on the Metal nub stays 0 until reboot (sticky)",
                (unsigned long long)em, (unsigned long long)re);
    }
    void note(const n48native::g1::Attempt &a) {
        const uint32_t k = gG1.attempts;
        if (k < n48native::g1::kMaxAttempts) { gG1.att[k] = a; gG1.attRptr[k] = g1_rptr(); gG1.attCpStat[k] = g1_cp_stat(); gG1.attempts = k + 1u; }
        N1C_LOG("g1 attempt %u: method %u status %u act rc %#x (%llu us), probe rc %#x seq %llu retired %d data %d (%llu us); rptr %u CP_STAT %#x",
                k, a.method, a.status, a.actRc, (unsigned long long)(a.actNs / 1000ull), a.probeRc, (unsigned long long)a.probeSeq, (int)a.retired,
                (int)a.dataOk, (unsigned long long)(a.verifyNs / 1000ull), g1_rptr(), g1_cp_stat());
    }
};

static void g1_summary(uint64_t *o) {
    n48native::g1::Summary s {};
    const uint64_t em = emitted_now();
    s.lastCode = gG1.lastCode; s.phase = gG1.holds ? 1u : 0u; s.hung = hung_now(); s.testHolds = gG1.holds;
    s.hungSeq = gG1.hungSeq; s.emitted = em; s.retired = gCtx ? retired_now(em) : 0ull; s.wc = gWc;
    s.attempts = gG1.attempts; s.lastMethod = gG1.lastMethod; s.tests = gG1.tests; s.recovered = gG1.recovered; s.failedRuns = gG1.failedRuns;
    n48native::g1::summary_out(s, o);
}

// The three verbs (accel actions 100..102). The caller (accelExperiment) has checked the latch and the action bound; `o` has kOutN scalars.
// Returns the IOReturn for the user client; the verdict rides in o[0].
IOReturn n1c_g1_verb(uint32_t action, uint64_t arg, BringupContext &ctx, uint64_t *o) {
    using namespace n48native::g1;
    for (uint32_t i = 0; i < kOutN; i++) o[i] = 0;
    if (!args_ok(action, arg)) return kIOReturnBadArgument;
    if (lazy_lock(&gG1Lock) == nullptr) return kIOReturnNoMemory;
    IOLockLock(gG1Lock);
    IOReturn ret = kIOReturnSuccess;
    if (action == kActHangStat) {
        if (gCtx == nullptr) { o[0] = 0; }
        else if (arg == 0ull) g1_summary(o);
        else {
            const uint32_t k = (uint32_t)arg - 1u;
            if (k < gG1.attempts) attempt_out(gG1.att[k], gG1.attRptr[k], gG1.attCpStat[k], o);
        }
    } else if (action == kActHangTest) {
        const bool open = __atomic_load_n(&gOpenFlag, __ATOMIC_SEQ_CST) != 0u;
        const bool ws = open && __atomic_load_n(&gSessWs, __ATOMIC_SEQ_CST) != 0u;
        const uint32_t d = test_decide(n1c_g1_latched_on(), (uint32_t)arg, gG1.holds, open, ws, hung_now());
        if (d != kTestOk) {
            N1C_LOG("g1 hangtest REFUSED (%u): %s", d, d == kTestWsSession ? "a WindowServer native session is open" : d == kTestActive ? "a test context already holds the GPU"
                    : d == kTestSessionOpen ? "a native session is open" : d == kTestHung ? "the GPU is HUNG" : d == kTestBadMode ? "unknown mode" : "boot-arg navi48-g1 is not 1");
            o[0] = d; gG1.lastCode = d;
        } else {
            gG1.tests++;
            G1Env e{ &ctx };
            const TestRep t = hangtest_run(e);
            o[0] = t.outcome; o[1] = t.rc; o[2] = t.seq;
            gG1.lastCode = t.outcome;
            if (gCtx != nullptr) {
                const uint64_t em = emitted_now();
                o[3] = em; o[4] = retired_now(em); o[5] = g1_cp_stat(); o[6] = g1_rptr(); o[7] = gWc; o[8] = hub_rd(0x15d0);
            }
            N1C_LOG("g1 hangtest: outcome %u (rc %#x, seq %llu)", t.outcome, t.rc, (unsigned long long)t.seq);
        }
    } else {   // kActHangRecover
        const Plan p = plan_for((uint32_t)arg);
        const uint32_t d = recover_decide(n1c_g1_latched_on(), (uint32_t)arg, gG1.holds, hung_now(), gG1.attempts, p.n, mes_timeout_seen(), gG1.resetAcked);   // 0.0.626 F2/F3
        if (d != kRecOk) {
            N1C_LOG("g1 hangrecover %llu REFUSED (%u): %s", (unsigned long long)arg, d, d == kRecNoTest ? "no test context holds a hang (run hangtest 1 first)"
                    : d == kRecNotHung ? "HUNG is not latched" : d == kRecTooMany ? "the attempt budget for this hang is spent (abandon, or reboot)"
                    : d == kRecMesTimedOut ? "a MES frame timed out earlier in this boot: no further MES frame (only release and abandon remain)"
                    : d == kRecRemapNeedsReset ? "remap needs the most recent MES RESET on this hang to have been acknowledged (run mesreset first)"
                    : d == kRecBadMethod ? "unknown method" : "boot-arg navi48-g1 is not 1");
            o[0] = d; gG1.lastCode = d;
        } else if ((uint32_t)arg == kMethAbandon) {
            G1Env e{ &ctx };
            e.close_test("g1 hangrecover: abandoned (HUNG stays latched)");
            o[0] = kRecAbandoned; gG1.lastCode = kRecAbandoned; gG1.lastMethod = kMethAbandon; gG1.failedRuns++;
        } else {
            G1Env e{ &ctx };
            const RecoverRep r = recover_run(e, (uint32_t)arg, gG1.attempts);
            gG1.lastMethod = (uint32_t)arg; gG1.lastCode = r.outcome;
            if (r.cleared) gG1.recovered++; else gG1.failedRuns++;
            o[0] = r.outcome; o[1] = r.n;
            for (uint32_t i = 0; i < r.n && i < kMaxPlan; i++) { o[2 + 3 * i] = r.a[i].status; o[3 + 3 * i] = r.a[i].actRc; o[4 + 3 * i] = r.a[i].verifyNs / 1000ull; }
            const uint64_t em = emitted_now();
            o[8] = r.cleared ? 1u : 0u; o[9] = hung_now() ? 1u : 0u; o[10] = em; o[11] = retired_now(em); o[12] = gG1.attempts;
            N1C_LOG("g1 hangrecover %llu: outcome %u after %u attempt(s); HUNG %s", (unsigned long long)arg, r.outcome, r.n,
                    hung_now() ? "STILL LATCHED (the test context keeps the GPU; try another method, hangrecover 4, or reboot)" : "cleared");
        }
    }
    IOLockUnlock(gG1Lock);
    return ret;
}
