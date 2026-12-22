// d26: the capability replies (AGDC 0x921 / 0x711) of the 4K on the second DisplayPort port. Host test, no hardware.
//   1. with the 4K engine and the 10-bit desktop on, its scaler entries list ARGB2101010, byte for byte as the main display's reply of that size;
//   2. without either, and for the monitor B, the reply is the 8-bit one of before; the main display's endpoint is never answered here;
//   3. the size is the 4K raster, never the table's 1920x1080, while the raster is known; the log helper reads back what was said;
//   4. the learn flow reports a new surface's size once, and nothing when the size cannot be read.
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include "../src/amd/native_disp_flow.h"
static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
using namespace n48m6;
static std::vector<uint8_t> ask(AgdcList &g, uint32_t cmd, uint32_t ep, uint32_t type, bool *mine) {
    std::vector<uint8_t> b(cmd == N48_AGDC_CMD_LINK_CONFIG ? 0xb0u : (size_t)N48_AGDC_PIPELINE_CAPS_LEN, 0u);
    memcpy(&b[0], &ep, 4); memcpy(&b[4], &type, 4);
    uint32_t kr = 99u; *mine = agdc_answer(g, cmd, b.data(), b.size(), 1ull, &kr);
    if (*mine) CHECK(kr == 0u);
    return b;
}
static std::vector<uint8_t> plain(uint32_t type, uint32_t w, uint32_t h, uint32_t fmt) {
    std::vector<uint8_t> b((size_t)N48_AGDC_PIPELINE_CAPS_LEN, 0u); memcpy(&b[4], &type, 4);
    CHECK(n48_agdc_fill_pipeline_caps_fmt(b.data(), b.size(), w, h, fmt) == 0); return b;
}
struct Env {                                   // the members m6_learn_flow and plane0_locate use
    std::map<uint64_t, uint64_t> mem; uint32_t verdict = kLNew; int sizes = 0; uint64_t w = 0, h = 0; uint32_t fmt = 0, inst = 9; bool noSize = false;
    template <class T> bool rd(uint64_t a, T *v) { auto i = mem.find(a); if (i == mem.end()) return false; *v = (T)i->second; return true; }
    bool rd64(uint64_t a, uint64_t *v) { return rd(a, v); }
    bool rd32(uint64_t a, uint32_t *v) { return rd(a, v); }
    bool rd16(uint64_t a, uint16_t *v) { return rd(a, v); }
    bool rd8(uint64_t a, uint8_t *v) { return rd(a, v); }
    bool class_derives(uint64_t, const char *) { return true; }
    void m6_note_submit(uint32_t) {}
    void m6_note_learn_skip(uint32_t why) { printf("skip %u\n", why); }
    uint32_t m6_learn(uint32_t, uint32_t) { return verdict; }
    void m6_note_size(uint32_t, uint32_t i, uint64_t W, uint64_t H, uint32_t f) { ++sizes; inst = i; w = W; h = H; fmt = f; }
};
int main() {
    AgdcList g {}; g.nfb = 3u; g.inst[0] = kInstDp; g.inst[1] = kInstMonB; g.inst[2] = kInstMonA;
    g.aHave = 1u; g.aT.w = 3840u; g.aT.h = 2160u; g.aT.pixel_clock = 533250000ull; g.aT.h_blank = 160u; g.aT.v_blank = 62u;
    bool mine = false; AgdcSaid said {};
    const uint32_t kCaps = N48_AGDC_CMD_PIPELINE_CAPS, kLink = N48_AGDC_CMD_LINK_CONFIG, kSc = N48_AGDC_SCALER_TYPE;
    // 1.
    g.aDeep = 1u;
    auto b = ask(g, kCaps, 2u, kSc, &mine);
    CHECK(mine && b == plain(kSc, 3840u, 2160u, N48_AGDC_FMT_10BPC));
    CHECK(agdc_said(kCaps, kSc, b.data(), b.size(), &said) && said.w == 3840u && said.h == 2160u && said.formats == N48_AGDC_FMT_10BPC);
    CHECK(ask(g, kCaps, 2u, N48_AGDC_IB_TYPE, &mine) == plain(N48_AGDC_IB_TYPE, 3840u, 2160u, N48_AGDC_FMT_8BPC));   // only the scaler entries carry formats
    // 2.
    N48DispGeom mb {}; CHECK(n48disp_geom_for_index(index_of_inst(kInstMonB), &mb) != 0);
    CHECK(ask(g, kCaps, 1u, kSc, &mine) == plain(kSc, mb.w, mb.h, N48_AGDC_FMT_8BPC) && mine);
    (void)ask(g, kCaps, 0u, kSc, &mine); CHECK(!mine);
    g.aDeep = 0u;
    CHECK(ask(g, kCaps, 2u, kSc, &mine) == plain(kSc, 3840u, 2160u, N48_AGDC_FMT_8BPC));
    g.aDeep = 1u; g.aHave = 0u;                                          // a 1080p second display: 0.10.5's reply, byte for byte
    CHECK(ask(g, kCaps, 2u, kSc, &mine) == plain(kSc, 1920u, 1080u, N48_AGDC_FMT_8BPC));
    g.aHave = 1u;
    // 3.
    b = ask(g, kLink, 2u, 0u, &mine);
    CHECK(mine && agdc_said(kLink, 0u, b.data(), b.size(), &said) && said.w == 3840u && said.h == 2160u);
    CHECK(!agdc_said(kCaps, 0x40u, b.data(), b.size(), &said) && !agdc_said(kLink, 0u, b.data(), 8u, &said) && !agdc_said(0x980u, kSc, b.data(), b.size(), &said));
    // 3b. (d27) the 0x921 call names its display in the INPUT buffer; the reply buffer reads 0
    auto link = [&](uint32_t outEp, bool haveIn, uint32_t inEp, bool *m) { std::vector<uint8_t> v(0xb0u, 0u); memcpy(&v[0], &outEp, 4); uint32_t kr = 99u;
        *m = agdc_answer(g, kLink, v.data(), v.size(), 1ull, &kr, haveIn, inEp); AgdcSaid a {}; if (*m) CHECK(kr == 0u && agdc_said(kLink, 0u, v.data(), v.size(), &a)); return a; };
    AgdcSaid k = link(0u, true, 2u, &mine); CHECK(mine && k.w == 3840u && k.h == 2160u && g.lastEp == 2u);      // the 4K: its own raster, not the main display's
    (void)link(0u, true, 0u, &mine); CHECK(!mine);                                                              // the main display: the caller's live-raster answer
    (void)link(0u, false, 2u, &mine); CHECK(!mine);                                                             // no usable input: as before
    (void)link(0u, true, 7u, &mine); CHECK(!mine);                                                              // an endpoint the list does not have
    (void)link(0u, true, 1u, &mine); CHECK(!mine);                                                              // the monitor B: as before
    g.aHave = 0u; (void)link(0u, true, 2u, &mine); CHECK(!mine); g.aHave = 1u;                                  // a 1080p second display: as before
    // 4.
    const uint64_t K = 0xffffff8000000000ull, pipe = K + 0x1000u, txn = K + 0x2000u, arr = K + 0x3000u, surf = K + 0x4000u, res = K + 0x5000u;
    Env e;
    e.mem = { { txn + kTxnPipe, pipe }, { txn + n48disp::kTxnDirty, n48disp::kDirtyPlane0 }, { txn + n48disp::kTxnPlanes, arr }, { arr + n48disp::kPlaneSurf, surf }, { arr + n48disp::kPlaneRes, res },
              { surf + kSurfId, 196u }, { surf + n48disp::kSurfW, 1920u }, { surf + n48disp::kSurfH, 1080u }, { surf + n48disp::kSurfFmt, 0x42475241u } };
    CHECK(n48disp::m6_learn_flow(e, pipe, txn, kInstMonA) == kLNew && e.sizes == 1 && e.w == 1920u && e.h == 1080u && e.fmt == 0x42475241u && e.inst == kInstMonA);
    e.verdict = kLSame; CHECK(n48disp::m6_learn_flow(e, pipe, txn, kInstMonA) == kLSame && e.sizes == 1);          // a known surface: no line
    e.verdict = kLNew; e.mem.erase(surf + n48disp::kSurfW);
    CHECK(n48disp::m6_learn_flow(e, pipe, txn, kInstMonA) == kLNew && e.sizes == 1);                              // the learn itself does not depend on the size
    if (!bad) puts("hdr2_caps_test: ok");
    return bad != 0;
}
