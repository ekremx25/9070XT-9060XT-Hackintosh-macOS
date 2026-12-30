// Recorder first (n48_recprio_pure.h): off = the old values for everybody; on = only the recorders and the encoder service, below WindowServer.
#include <cstdio>
#include <initializer_list>
#include "../src/Navi48AppKey.h"
#include "../src/amd/n48_recprio_pure.h"
using namespace n48recprio;
static int bad, n;
#define CHECK(c) do { n++; if (!(c)) { bad++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
int main() {
    uint64_t keys[kNames];
    for (uint32_t i = 0; i < kNames; i++) keys[i] = n48a_comm_key(kName[i].name);
    CHECK(keys[0] == 0xfcda019bf4954e5ull && keys[2] == 0x434f6f67faf5b87ull && keys[3] == 0xd2c11d70b387b1aull);   // the driver's log of 29 Dec 2026
    auto w = [&](const char *name) { return who(n48a_comm_key(name), keys); };
    CHECK(w("OBS") == 1u && w("obs") == 1u && w("obs64") == 1u && w("VTEncoderXPCService") == 2u);
    for (const char *x : { "Shadow of the Tomb Raider", "Rise of the Tomb Raider", "OBS Helper", "Streamlabs Desktop", "WindowServer", "VTDecoderXPCService", "Safari", "Telegram", "obsidian", "Observer", "mtl", "" }) CHECK(w(x) == 0u);
    CHECK(who(0ull, keys) == 0u);
    CHECK(starts_gate(w("OBS")) && starts_gate(w("obs64")) && !starts_gate(w("VTEncoderXPCService")) && !starts_gate(0u));      // an export is not a recording
    for (uint32_t v = 0; v < 64u; v++) CHECK(mode_of(true, v) == (v ? 2u : 0u) && mode_of(false, v) == 2u);      // on by itself; only a stored 0 is off
    for (uint32_t m = 0; m <= 4u; m++) {
        CHECK(hqd_level(m, false) == 0u && mes_level(m, false) == 1u);          // everyone else: unchanged in every mode
        CHECK(hqd_level(m, true) < kHqdWindowServer && !preemptible(m, true));
        CHECK(preemptible(m, false) == (m == 3u));
        for (uint64_t el : { 0ull, 60000ull, 4999999ull }) CHECK(relax_ns(m, true, el, 5000000ull) == el);
        CHECK(relax_ns(m, false, 9000000ull, 5000000ull) == 9000000ull);
        CHECK(relax_ns(m, true, 9000000ull, 5000000ull) == (m ? 4999999ull : 9000000ull));
    }
    CHECK(hqd_level(0, true) == 0u && mes_level(0, true) == 1u);
    CHECK(hqd_level(1, true) == 8u && mes_level(1, true) == 2u);
    CHECK(hqd_level(2, true) == 8u && mes_level(2, true) == 2u);
    CHECK(hqd_level(4, true) == 8u && mes_level(4, true) == 2u);
    for (uint32_t m = 0; m <= 4u; m++) CHECK(slice(m, true) == 0u && slice(m, false) == (m == 4u ? 1u : 0u));
    CHECK(hqd_level(3, true) == 8u && mes_level(3, true) == 2u);
    // the watch: one long job, then two short ones
    Watch g {};
    watch(g, 100, true, 1000000); watch(g, 100, true, 9000000); CHECK(g.moves == 0u && g.gapNs == 8000000ull);
    watch(g, 140, true, 15000000); CHECK(g.moves == 1u && g.gapNs == 14000000ull);
    watch(g, 180, true, 17000000); watch(g, 220, false, 19000000); CHECK(g.moves == 3u && g.gapNs == 14000000ull);
    watch(g, 220, false, 90000000); CHECK(g.moves == 3u && g.gapNs == 14000000ull);     // nobody had work: not a long job
    watch(g, 220, true, 91000000); watch(g, 260, true, 93000000); CHECK(g.moves == 4u && g.gapNs == 14000000ull);
    { Watch b {}; watch(b, 5, true, 10); watch(b, 5, true, 4); CHECK(b.gapNs == 0ull); }   // a clock that ran backwards
    // mode 2: who waits for a hand-over
    const uint64_t S = 1000000000ull;
    for (uint32_t m = 0; m <= 4u; m++) CHECK(gate_applies(m, false, 0u, 2 * S, 2 * S - 1000ull) == (m == 2u));
    CHECK(!gate_applies(2, true, 0u, 2 * S, 2 * S) && !gate_applies(2, false, 1u, 2 * S, 2 * S) && !gate_applies(2, false, 2u, 2 * S, 2 * S));   // WindowServer and the recorders never
    CHECK(!gate_applies(2, false, 0u, 2 * S, 0ull) && gate_applies(2, false, 0u, 2 * S + kRecorderNs - 1ull, 2 * S) && !gate_applies(2, false, 0u, 2 * S + kRecorderNs, 2 * S));
    {   // jobs of 5 ms: after the first ones the next is handed over only when the queue is empty
        Gate q {}; uint64_t now = S;
        CHECK(gate_open(q)); gate_handed(q, 9, 10, now); CHECK(q.n == 1u && gate_open(q));      // nothing is known yet
        gate_update(q, 9, 0, now + 2000000ull); CHECK(q.n == 1u && q.avgNs == 0ull);
        gate_update(q, 9, 10, now + 5000000ull); CHECK(q.n == 0u && q.avgNs == 5000000ull && gate_open(q));
        gate_handed(q, 9, 20, now + 5000000ull); CHECK(!gate_open(q));
        gate_update(q, 9, 19, now + 9000000ull); CHECK(!gate_open(q));
        gate_update(q, 9, 20, now + 10000000ull); CHECK(gate_open(q));
    }
    {   // jobs of 1 ms: up to two and a half milliseconds of them are left together
        Gate q {}; uint64_t now = S, seq = 0;
        for (int i = 0; i < 12; i++) { gate_handed(q, 9, ++seq, now); now += 1000000ull; gate_update(q, 9, seq, now); }
        CHECK(q.avgNs == 1000000ull && q.n == 0u);
        gate_handed(q, 9, ++seq, now); CHECK(gate_open(q)); gate_handed(q, 9, ++seq, now); CHECK(gate_open(q)); gate_handed(q, 9, ++seq, now); CHECK(!gate_open(q));
        gate_update(q, 9, seq - 1, now + 2000000ull); CHECK(q.n == 1u && q.avgNs == 1000000ull && gate_open(q));    // two seen at once share the time
    }
    {   // a full list still closes and opens again; another session in the slot starts afresh; time that ran backwards adds nothing
        Gate q {}; for (uint32_t i = 1; i <= kGateJobs + 5u; i++) gate_handed(q, 9, i, S);
        CHECK(q.n == kGateJobs && !gate_open(q)); gate_update(q, 9, kGateJobs + 5u, S - 5ull); CHECK(q.n == 0u && gate_open(q));
        gate_handed(q, 9, 100, S); gate_update(q, 10, 0, S); CHECK(q.n == 0u && q.session == 10u && gate_open(q));
        gate_handed(q, 11, 5, S); CHECK(q.n == 1u && q.session == 11u);
    }
    static Stat s; Report r {}; const Watch none {};
    submitted(s, 7, 100, 1000000);
    CHECK(!finished(s, 7, 101, 2000000, none, r) && s.n == 0u);                       // another job
    CHECK(!finished(s, 8, 100, 2000000, none, r) && s.n == 0u);                       // another session with the same seqno
    CHECK(!finished(s, 7, 100, 21000000, none, r) && s.n == 1u && s.maxUs == 20000u && s.late16 == 1u && s.late33 == 0u);
    CHECK(!finished(s, 7, 100, 90000000, none, r) && s.n == 1u);                      // counted once
    submitted(s, 7, 101, 5000000);
    CHECK(!finished(s, 7, 101, 4000000, none, r) && s.n == 2u && s.sumUs == 20000u);  // a clock that ran backwards counts 0, never a huge number
    s = Stat {};
    for (uint64_t i = 1; i <= 70; i++) submitted(s, 1, i, i * 1000000ull);            // 70 jobs in 64 places: the oldest six are forgotten
    CHECK(!finished(s, 1, 6, 80000000, none, r) && s.n == 0u);
    CHECK(!finished(s, 1, 7, 80000000, none, r) && s.n == 1u);
    s = Stat {}; bool full = false; uint32_t at = 0;
    for (uint32_t i = 1; i <= kWindow && !full; i++) {
        const uint64_t t = (uint64_t)i * 16000000ull;
        Watch v {}; v.moves = i % 2 ? 1u : 2u; v.gapNs = i % 2 ? 4000000ull : 12000000ull;
        submitted(s, 3, i, t); full = finished(s, 3, i, t + (i % 2 ? 10000000ull : 40000000ull), v, r); at = i;
    }
    CHECK(full && at == kWindow && r.n == 600u && r.meanUs == 25000u && r.maxUs == 40000u && r.late16 == 300u && r.late33 == 300u);
    CHECK(r.others10 == 15u && r.gapMeanUs == 8000u && r.gapMaxUs == 12000u);
    CHECK(s.n == 0u && s.sumUs == 0u && s.maxUs == 0u && s.late16 == 0u && s.late33 == 0u && s.moves == 0u && s.gapSumUs == 0u && s.gapMaxUs == 0u);
    printf("recprio_test: %d checks, %d failed\n", n, bad);
    return bad != 0;
}
