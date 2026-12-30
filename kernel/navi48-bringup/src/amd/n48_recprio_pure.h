// Recorder first (on by itself while OBS or Streamlabs draws; NVRAM navi48-recprio=0 turns it off): the queues of OBS, of Streamlabs and of macOS's encoder service go before
// the queue of a game (pure part: the levels, who is meant, and the submit-to-done measurement).
//
// WHY (29 Dec 2026, RX 9070 XT): with a game that keeps the card busy OBS renders a frame in 0.3 ms, but the read-back of the frame ends
// 15 - 28 ms after its Submit (kernel 0.1.221, 600 jobs at a time; 0.2 - 1 ms without a game), and macOS's encoder waits as long for its
// Metal work. The video engine itself needs 2.3 ms a frame. OBS keeps one frame in flight, so above 16.7 ms it falls behind at 60 frames a
// second and says "Encoding overloaded". The clock settings and the doorbell layout of 0.1.217 make no difference (same evening).
// Every application queue has the same priority. WindowServer's ring has gone first since 0.1.151 (navi48-wsprio: its longest wait
// 104 -> 40 ms); it still does: its level is above the one used here.
//
// Two places carry a priority: the queue's own descriptor (CP_GFX_HQD_QUEUE_PRIORITY, 0..15: 0 for applications, 15 for
// WindowServer's ring) and the scheduler's ADD_QUEUE frame (gang_global_priority_level, AMD_PRIORITY_LEVEL_*: Linux sends NORMAL,
// and MEDIUM for a queue created with the "normal high" flag). A priority decides who goes next; it does not interrupt a job that already
// runs. Measured the same night with Shadow of the Tomb Raider (jobs of ~5 ms, ~3.3 of them a frame): the descriptor level is in the
// hardware queue (read back: 8 against 0) and OBS still waits ~16 ms, one whole frame of the game, with modes 1 and 3 alike; with Euro Truck
// Simulator 2 (jobs of ~1.5 ms) ~4 ms, one frame again. So the command processor leaves a queue when it runs EMPTY, not at the end of a job.
// Two ways to make it leave earlier:
//   mode 2: while a recorder works, another application's next job is handed over only when little of its earlier work is left (kBudgetNs):
//           the queue runs empty between long jobs and the recorder's turn comes after one job, not after a frame;
//   mode 4: the other applications' queues get the shortest time slice (CP_GFX_HQD_QUANTUM.QUANTUM_DURATION 1; the default is 10, and Linux
//           gives a high-priority graphics queue 20). It is in the descriptor, so it counts for queues made while the mode is on.
// Mode 3 also marks the other applications' indirect buffers preemptible (INDIRECT_BUFFER pre_ena, what navi48-wsprio bit 1 does): the
// command processor may then switch at a draw inside a long job.
//
// Run on the card the same day: mode 2 brought OBS's wait beside Shadow of the Tomb Raider from ~16 ms to 4 - 5 ms (8 - 10 ms in the heaviest
// scenes); mode 4 changed nothing. So mode 2 is what every Mac gets, and any value but 0 means it: 1, 3 and 4 were trials and may still be stored.
// Without a recorder's Submit in the last kRecorderNs no game job waits.
//
// The switch is read when a recorder makes its queue: quit the program and open it again. No restart, and nothing is read at the start.
#pragma once
#include <stdint.h>
namespace n48recprio {
enum Mode : uint32_t { kOff = 0u, kFirst = 1u, kOneByOne = 2u, kPreempt = 3u, kShortSlice = 4u };
constexpr uint32_t mode_of(bool stored, uint32_t nvram) { return stored && nvram == 0u ? (uint32_t)kOff : (uint32_t)kOneByOne; }
constexpr uint32_t kHqdApp = 0u, kHqdRecorder = 8u, kHqdWindowServer = 15u;
constexpr uint32_t kMesNormal = 1u, kMesMedium = 2u;      // AMD_PRIORITY_LEVEL_NORMAL / _MEDIUM
constexpr uint32_t hqd_level(uint32_t mode, bool recorder) { return recorder && mode != (uint32_t)kOff ? kHqdRecorder : kHqdApp; }
constexpr uint32_t mes_level(uint32_t mode, bool recorder) { return recorder && mode != (uint32_t)kOff ? kMesMedium : kMesNormal; }
constexpr bool preemptible(uint32_t mode, bool recorder) { return !recorder && mode == (uint32_t)kPreempt; }
constexpr const char *mode_text(uint32_t mode) {
    return mode == (uint32_t)kFirst ? "TRIAL: the recorder's queues go first" :
           mode == (uint32_t)kOneByOne ? "the recorder's queues go first, other applications hand over their long jobs one by one" :
           mode == (uint32_t)kPreempt ? "TRIAL: the recorder's queues go first and the other applications' jobs may be interrupted" :
           mode == (uint32_t)kShortSlice ? "TRIAL: the recorder's queues go first, queues other applications make from now on get a short time slice" : "off";
}
static_assert(kHqdApp < kHqdRecorder && kHqdRecorder < kHqdWindowServer && kHqdWindowServer <= 15u, "WindowServer stays first");
static_assert(hqd_level(kOff, true) == 0u && mes_level(kOff, true) == 1u && !preemptible(kOff, false) && hqd_level(kFirst, false) == 0u && mes_level(kFirst, false) == 1u,
              "off, or any other application: the values every queue had before");

// The time slice of a queue in its descriptor: 0 = the default (10).
constexpr uint32_t kSliceDefault = 0u, kSliceShort = 1u;
constexpr uint32_t slice(uint32_t mode, bool recorder) { return !recorder && mode == (uint32_t)kShortSlice ? kSliceShort : kSliceDefault; }
static_assert(slice(kOff, false) == kSliceDefault && slice(kShortSlice, true) == kSliceDefault, "only another application's queue, only in mode 4");

// Mode 2, the hand-over. One Gate per queue: the jobs handed over and not seen finished, and the average time of one.
constexpr uint64_t kBudgetNs = 2500000ull;       // this much estimated work may be left when the next job is handed over
constexpr uint64_t kGateCapNs = 25000000ull;     // a job never waits longer than this for its hand-over
constexpr uint64_t kRecorderNs = 200000000ull;   // a recorder "works" for this long after its last Submit
constexpr uint32_t kGateJobs = 64u;
struct Gate { uint32_t session, n; uint64_t end[kGateJobs], startNs, avgNs; };
constexpr bool gate_applies(uint32_t mode, bool ws, uint32_t who, uint64_t nowNs, uint64_t recorderNs) {
    return mode == (uint32_t)kOneByOne && !ws && who == 0u && recorderNs != 0ull && nowNs < recorderNs + kRecorderNs;
}
// Jobs up to `retired` are over. The time since the first of them could start is shared among them.
inline void gate_update(Gate &g, uint32_t session, uint64_t retired, uint64_t nowNs) {
    if (g.session != session) { g = Gate {}; g.session = session; return; }
    uint32_t k = 0;
    while (k < g.n && g.end[k] <= retired) k++;
    if (k == 0u) return;
    const uint64_t each = (nowNs > g.startNs ? nowNs - g.startNs : 0ull) / k;
    g.avgNs = g.avgNs == 0ull ? each : (g.avgNs * 3ull + each) / 4ull;
    for (uint32_t i = k; i < g.n; i++) g.end[i - k] = g.end[i];
    g.n -= k; g.startNs = nowNs;
}
constexpr bool gate_open(const Gate &g) { return g.n == 0u || (g.n < kGateJobs && (uint64_t)g.n * g.avgNs <= kBudgetNs); }
inline void gate_handed(Gate &g, uint32_t session, uint64_t endSeq, uint64_t nowNs) {
    if (g.session != session) { g = Gate {}; g.session = session; }
    if (g.n == 0u) g.startNs = nowNs;
    if (g.n < kGateJobs) g.end[g.n++] = endSeq; else g.end[kGateJobs - 1u] = endSeq;
}

// Who is meant: 1 = the recorder's own process, 2 = macOS's encoder service, 0 = anyone else. The names are p_comm (16 characters), as the
// allow-list has them. Streamlabs Desktop draws and records in a process of its own, obs64; its windows are not meant.
constexpr unsigned kWho = 3u;
struct Name { const char *name; uint32_t who; };
constexpr Name kName[] = { {"OBS", 1u}, {"obs", 1u}, {"obs64", 1u}, {"VTEncoderXPCServ", 2u} };
constexpr uint32_t kNames = sizeof(kName) / sizeof(kName[0]);
constexpr uint32_t who(uint64_t key, const uint64_t (&keys)[kNames]) {
    if (key == 0ull) return 0u;
    for (uint32_t i = 0; i < kNames; i++) if (key == keys[i]) return kName[i].who;
    return 0u;
}
// Whose work makes the other programs hand over their jobs one by one: the recorder's own. Not the encoder service's: it also works for a program that
// exports a video (Final Cut Pro, HandBrake), and there the "other application" is the very program the export waits for.
constexpr bool starts_gate(uint32_t w) { return w == 1u; }
constexpr const char *who_text(uint32_t w) { return w == 1u ? "OBS" : w == 2u ? "the encoder service" : "?"; }

// A recorder's wait looks again every 0.2 ms to its end while the mode is on; everyone else's falls back to 1 ms steps after 5 ms.
constexpr uint64_t relax_ns(uint32_t mode, bool recorder, uint64_t elapsedNs, uint64_t napUntilNs) {
    return recorder && mode != (uint32_t)kOff && elapsedNs >= napUntilNs ? napUntilNs - 1ull : elapsedNs;
}

// What the other applications did while a recorder waited: how often one of them was seen to finish something, and the longest time in which
// none did although one had work. A long time = one long job was in the way; many short ones = the recorder stood behind several jobs.
struct Watch { uint64_t sum, sinceNs, gapNs; uint32_t moves; bool started, busy; };
inline void watch(Watch &w, uint64_t sum, bool busy, uint64_t nowNs) {
    if (!w.started) { w.started = true; w.sum = sum; w.sinceNs = nowNs; w.busy = busy; return; }
    const uint64_t d = nowNs > w.sinceNs ? nowNs - w.sinceNs : 0ull;
    if (w.busy && d > w.gapNs) w.gapNs = d;
    if (sum != w.sum) { w.moves++; w.sum = sum; w.sinceNs = nowNs; }
    else if (!busy) w.sinceNs = nowNs;
    w.busy = busy;
}

// How long a recorder's job takes from its Submit to its end, for the jobs somebody waited for (one Stat per `who`, one lock around it).
constexpr uint32_t kStamps = 64u, kWindow = 600u;
struct Stamp { uint32_t session; uint64_t seq, ns; };
struct Stat {
    Stamp st[kStamps];
    uint32_t next, n, late16, late33;
    uint64_t sumUs, maxUs, moves, gapSumUs, gapMaxUs;
};
struct Report { uint32_t n, meanUs, late16, late33, others10, gapMeanUs; uint64_t maxUs, gapMaxUs; };
inline void submitted(Stat &s, uint32_t session, uint64_t seq, uint64_t nowNs) {
    s.st[s.next % kStamps] = Stamp{ session, seq, nowNs };
    s.next = (s.next + 1u) % kStamps;
}
// The wait for `seq` ended just now. true = a window is full: `r` holds it and the counters start again. An unknown seq counts nothing.
inline bool finished(Stat &s, uint32_t session, uint64_t seq, uint64_t nowNs, const Watch &w, Report &r) {
    for (uint32_t i = 0; i < kStamps; i++) {
        Stamp &t = s.st[i];
        if (t.ns == 0ull || t.session != session || t.seq != seq) continue;
        const uint64_t us = nowNs > t.ns ? (nowNs - t.ns) / 1000ull : 0ull, gap = w.gapNs / 1000ull;
        t = Stamp{ 0u, 0ull, 0ull };                         // a second waiter of the same job does not count it again
        s.sumUs += us; s.n++; s.moves += w.moves; s.gapSumUs += gap;
        if (us > s.maxUs) s.maxUs = us;
        if (gap > s.gapMaxUs) s.gapMaxUs = gap;
        if (us > 16666ull) s.late16++;
        if (us > 33333ull) s.late33++;
        if (s.n < kWindow) return false;
        r = Report{ s.n, (uint32_t)(s.sumUs / s.n), s.late16, s.late33, (uint32_t)(s.moves * 10ull / s.n), (uint32_t)(s.gapSumUs / s.n), s.maxUs, s.gapMaxUs };
        s.n = s.late16 = s.late33 = 0u; s.sumUs = s.maxUs = s.moves = s.gapSumUs = s.gapMaxUs = 0ull;
        return true;
    }
    return false;
}
}  // namespace n48recprio
