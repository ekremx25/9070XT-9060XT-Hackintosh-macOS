// d30: DDC/CI of the second DisplayPort display's monitor: which addresses may be asked for, and a brightness read / write phase by phase over a mock monitor (the real framing, as in the kext).
#include <cstdio>
#include <cstring>
#include "../src/dcn/navi48_dp2_i2c_pure.h"
static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
using namespace n48auxowner;
struct Mock {
    uint64_t us = 0; uint8_t got[64] = {}; unsigned gotN = 0, starts = 0, stops = 0, pos = 0, cut = ~0u, calls = 0; bool open = false;
    uint8_t answer[11] = { 0x6e, 0x88, 0x02, 0x00, 0x10, 0x00, 0x00, 0x64, 0x00, 0x46, 0 };      // VCP 10: maximum 100, now 70
};
static int xfer(void *p, uint8_t action, uint32_t, const uint8_t *data, uint8_t length, uint8_t *reply, uint8_t cap, uint8_t *actual) {
    Mock &m = *(Mock *)p; *actual = 0; m.us += 300; ++m.calls;
    const bool stop = !(action & 0x40u) && length == 0u;
    if (stop) { ++m.stops; m.open = false; return 0; }
    if (m.calls > m.cut) return -1;                       // a display operation came: only the STOP is sent from here on
    if (!m.open) { m.open = true; ++m.starts; }
    if (action & 0x10u) { uint8_t n = 0; while (n < length && n < cap && m.pos < sizeof m.answer) reply[n++] = m.answer[m.pos++]; *actual = n; return 0; }
    for (uint8_t i = 0; i < length && m.gotN < sizeof m.got; ++i) m.got[m.gotN++] = data[i];
    return 0;
}
static void delay(void *p, unsigned us) { ((Mock *)p)->us += us; }
static uint64_t now(void *p) { return ((Mock *)p)->us; }
static Request ask(uint32_t sendType, uint32_t sa, uint32_t sn, uint32_t replyType, uint32_t ra, uint32_t rn, uint32_t flags = 0) {
    Request q; q.lease = q.generation = 1u; q.sendType = sendType; q.sendAddress = sa; q.sendBytes = sn; q.replyType = replyType; q.replyAddress = ra; q.replyBytes = rn; q.flags = flags; return q;
}
int main() {
    using n48dp2i2c::allowed;
    // IOI2CInterface.h: 1 simple, 2 DDC/CI reply, 3 combined
    CHECK(allowed(ask(1, 0x6e, 6, 0, 0, 0)) && allowed(ask(1, 0x6e, 200, 0, 0, 0)) && allowed(ask(0, 0, 0, 2, 0x6f, 11)));
    CHECK(allowed(ask(1, 0xa0, 1, 1, 0xa1, 128)) && allowed(ask(1, 0x60, 1, 0, 0, 0)) && allowed(ask(0, 0, 0, 1, 0xa1, 128)));
    CHECK(!allowed(ask(1, 0xa0, 2, 0, 0, 0)) && !allowed(ask(1, 0xa0, 1, 0, 0, 0, 2)) && !allowed(ask(1, 0x60, 2, 0, 0, 0)));   // never EDID data
    CHECK(allowed(ask(0, 0, 0, 1, 0xa1, 128, 2)) && allowed(ask(1, 0x6e, 5, 0, 0, 0, 2)));
    for (uint32_t a = 0; a < 0x200u; ++a) {
        CHECK(allowed(ask(1, a, 1, 0, 0, 0)) == (a == 0x6eu || a == 0xa0u || a == 0x60u));
        CHECK(allowed(ask(0, 0, 0, 1, a, 1)) == (a == 0x6fu || a == 0xa1u));
    }
    CHECK(!allowed(ask(0, 0, 0, 0, 0, 0)) && !allowed(ask(1, 0x6e, 5, 1, 0x91, 4)));

    uint8_t sum = 0x50; Mock m; for (int i = 0; i < 10; ++i) sum ^= m.answer[i]; m.answer[10] = sum;
    const Environment env { &m, xfer, delay, now };
    Request q = ask(1, 0x6e, 5, 0, 0, 0); const uint8_t get[5] = { 0x51, 0x82, 0x01, 0x10, 0xac }; memcpy(q.data, get, 5);
    CHECK(validatePhase(q)); Reply r; CHECK(executePhase(env, q, r));
    CHECK(r.status == Ok && r.sent == 5u && m.gotN == 5u && !memcmp(m.got, get, 5) && m.starts == 1u && m.stops >= 1u && !m.open);
    CHECK(replyValid(r));
    Request a = ask(0, 0, 0, 2, 0x6f, 11); a.serial = 7u; a.round = 1u; a.attempts = r.attempts; a.windowUs = r.windowUs;      // the phase after the 40 ms
    CHECK(validatePhase(a)); CHECK(executePhase(env, a, r));
    CHECK(r.status == Ok && r.received == 11u && !memcmp(r.data, m.answer, 11) && !m.open);
    // both in one phase would sleep 40 ms inside the bracket: refused
    CHECK(!validatePhase(ask(1, 0x6e, 5, 2, 0x6f, 11)));
    // a display operation in the middle: no success, and the bus is closed
    for (unsigned cut = 0; cut < 3u; ++cut) {
        Mock c; c.cut = cut; const Environment e { &c, xfer, delay, now }; Request w = ask(1, 0x6e, 40, 0, 0, 0);
        CHECK(executePhase(e, w, r)); CHECK(r.status != Ok && !c.open && c.us < 100000u);
    }
    if (!bad) printf("dp2_i2c: ok\n");
    return bad != 0;
}
