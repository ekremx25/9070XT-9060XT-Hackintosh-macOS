// RX 9060 XT at 75 Hz (369 us vertical blank < 404 us UCLK watermark):
// the runtime ring start must hold the p-state allow guard, release it
// before any failure stop sequence, and never take it for a stop-only call.
#include "vcn_ring.h"
#include "vcn_regs_5_0_0.h"
#include <cstdio>
#include <map>
#include <vector>

using namespace n48vcn;

static unsigned checks = 0, fails = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++fails; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

struct Mock {
    std::map<uint32_t, uint32_t> reg;
    std::vector<unsigned> events;
    uint32_t base = 0x7e00;
    bool advance = true, published = false;
    uint32_t lastWptr = 0, pstateToken = 0x1234u, endedToken = 0;
    unsigned powerCalls = 0, writes = 0, ringWrites = 0, stopModes = 0;
    unsigned pstateBegins = 0, pstateEnds = 0;

    RingIO io(bool pstateGuard) {
        RingIO io{};
        io.ctx = this;
        io.ownerPowerUp = [](void *p, unsigned) { auto &m = *static_cast<Mock *>(p); ++m.powerCalls; m.events.push_back(5); return true; };
        io.ownerCurrent = [](void *) { return true; };
        io.ownerVideoProfile = [](void *p) { static_cast<Mock *>(p)->events.push_back(8); return true; };
        io.routes = [](void *, unsigned, uint32_t, uint32_t, uint32_t, uint32_t) { return true; };
        io.read = [](void *p, uint32_t a, uint32_t *v) {
            auto &m = *static_cast<Mock *>(p);
            if (a == m.base + regUVD_RB_RPTR && m.published) { *v = m.advance ? m.lastWptr : 0u; return true; }
            if (a == m.base + regUVD_RB_WPTR && m.published) { *v = m.lastWptr; return true; }
            *v = m.reg[a]; return true;
        };
        io.write = [](void *p, uint32_t a, uint32_t v) {
            auto &m = *static_cast<Mock *>(p);
            if (!m.writes++) m.events.push_back(20);
            m.reg[a] = v;
            if (a == m.base + regUVD_RB_WPTR && v >= 64u && v % 64u == 0u) {
                m.published = true; m.lastWptr = v; m.events.push_back(7);
            }
            return true;
        };
        io.sharedInit = [](void *, uint64_t, const uint8_t *, uint32_t) { return true; };
        io.sharedMode = [](void *p, uint64_t, uint8_t mode) {
            auto &m = *static_cast<Mock *>(p);
            if (mode == 2u) { ++m.stopModes; m.events.push_back(30); }
            return true;
        };
        io.ringWrite = [](void *p, uint64_t, const uint32_t *, uint32_t) {
            auto &m = *static_cast<Mock *>(p); ++m.ringWrites; m.events.push_back(9); return true;
        };
        io.publish = [](void *p, uint32_t, uint32_t w) {
            auto &m = *static_cast<Mock *>(p);
            m.published = true; m.lastWptr = w; m.events.push_back(7); return true;
        };
        io.flush = [](void *) { return true; };
        io.delayUs = [](void *, unsigned) {};
        io.sramApply = [](void *p, uint64_t, const uint32_t *, uint32_t) {
            static_cast<Mock *>(p)->events.push_back(6); return true;
        };
        if (pstateGuard) {
            io.pstateBegin = [](void *p) {
                auto &m = *static_cast<Mock *>(p); ++m.pstateBegins; m.events.push_back(10); return m.pstateToken;
            };
            io.pstateEnd = [](void *p, uint32_t token) {
                auto &m = *static_cast<Mock *>(p); ++m.pstateEnds; m.endedToken = token; m.events.push_back(11);
            };
        }
        return io;
    }
};

static RingResources resources() {
    RingResources r{};
    for (auto &b : r.bases) b = 0x7e00;
    r.numBases = 16;
    r.mmioBytes = 0x100000;
    r.tmr = 0x1000000; r.workspace = 0x2000000; r.ring = 0x3000000; r.sram = 0x4000000;
    r.cacheBytes = 442368; r.ringBytes = 4096; r.gbAddrConfig = 0x8200545;
    r.allocationsPinned = r.tmrQualified = r.mmhubQualified = r.workspaceZeroed = true;
    r.useDoorbell = false;
    return r;
}

static size_t at(const std::vector<unsigned> &e, unsigned v) {
    for (size_t i = 0; i < e.size(); ++i) if (e[i] == v) return i;
    return static_cast<size_t>(-1);
}

int main() {
    {
        Mock m; RingResources r = resources(); r.keepRunning = true;
        const RingResult o = startDpgAndTest(r, m.io(true));
        CHECK(o.error == RingError::Ok);
        CHECK(m.pstateBegins == 1 && m.pstateEnds == 1 && m.endedToken == m.pstateToken);
        const size_t begin = at(m.events, 10), write = at(m.events, 20), end = at(m.events, 11);
        CHECK(begin != static_cast<size_t>(-1) && write != static_cast<size_t>(-1) && begin < write);
        CHECK(end != static_cast<size_t>(-1) && end > begin);
        CHECK(m.stopModes == 0);
    }
    {
        Mock m; m.advance = false; RingResources r = resources(); r.keepRunning = true;
        const RingResult o = startDpgAndTest(r, m.io(true));
        CHECK(o.error == RingError::RingTimeout);
        CHECK(m.pstateBegins == 1 && m.pstateEnds == 1);
        CHECK(m.ringWrites == 1);
        const size_t end = at(m.events, 11), stop = at(m.events, 30);
        CHECK(end != static_cast<size_t>(-1) && stop != static_cast<size_t>(-1) && end < stop);
    }
    {
        Mock m; RingResources r = resources(); r.stopOnly = true;
        m.reg[m.base + regUVD_POWER_STATUS] = 1;
        const RingResult o = startDpgAndTest(r, m.io(true));
        CHECK(o.error == RingError::Ok && o.stopped);
        CHECK(m.pstateBegins == 0 && m.pstateEnds == 0 && m.stopModes == 1);
    }
    {
        Mock m; RingResources r = resources(); r.keepRunning = true;
        const RingResult o = startDpgAndTest(r, m.io(false));
        CHECK(o.error == RingError::Ok && m.pstateBegins == 0 && m.pstateEnds == 0);
    }
    {
        Mock m; RingResources r = resources(); r.keepRunning = true;
        RingIO io = m.io(false);
        io.pstateBegin = [](void *) { return 0xdeadbeefu; };
        const RingResult o = startDpgAndTest(r, io);
        CHECK(o.error == RingError::Ok);
    }
    if (fails) { std::printf("vcn_ring_pstate_test: %u of %u checks FAILED\n", fails, checks); return 1; }
    std::printf("vcn_ring_pstate_test: %u checks ok\n", checks);
    return 0;
}
