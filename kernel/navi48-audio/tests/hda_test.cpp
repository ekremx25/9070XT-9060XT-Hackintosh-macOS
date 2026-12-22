// n48_hda.h against a small model of a controller with one display codec, including the ways it can fail.
#include "n48_hda.h"
#include "n48_pcm.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
using namespace n48hda;
struct Model {
	std::map<uint32_t, uint32_t> set; uint8_t reg[0x100] {}; uint32_t page[1024] {}; uint8_t rp = 0, wp = 0; int sent = 0;
	bool dead = false, noCodec = false, mute = false, wontStop = false, chatty = false; int muteAfter = -1;
	Model() { w(GCAP, 0x1001, 2); reg[VMAJ] = 1; }
	void w(uint32_t o, uint32_t v, int n) { memcpy(reg + o, &v, n); }
	uint32_t r(uint32_t o, int n) { uint32_t v = 0; if (dead) return n == 4 ? ~0u : (1u << n * 8) - 1; memcpy(&v, reg + o, n); return v; }
	uint8_t r8(uint32_t o) { return r(o, 1); } uint16_t r16(uint32_t o) { return r(o, 2); } uint32_t r32(uint32_t o) { return r(o, 4); }
	void w8(uint32_t o, uint8_t v) { if (o == CORBCTL && !v && wontStop) return; if (o != RIRBSTS) w(o, v, 1); }
	void w16(uint32_t o, uint16_t v) {
		if (o == STATESTS) return;
		if (o == RIRBWP) { wp = 0; w(o, 0, 2); return; }
		if (o == CORBRP) { rp = 0; w(o, v, 2); return; }
		w(o, v, 2); if (o == CORBWP) run();
	}
	void w32(uint32_t o, uint32_t v) { w(o, v, 4); if (o == GCTL) w(STATESTS, (v & 1) && !noCodec ? 1 : 0, 2); }
	void us(uint32_t) {}
	void answer(uint32_t v, uint32_t ex) { wp++; page[512 + wp * 2] = v; page[513 + wp * 2] = ex; w(RIRBWP, wp, 2); }
	void run() {
		while ((reg[CORBCTL] & 2) && rp != reg[CORBWP]) {
			const uint32_t c = page[++rp]; if (mute || sent++ == muteAfter) return;
			assert(c >> 28 == 0); if (chatty) { answer(0xBAD, 0x10); answer(0xBAD, 3); }
			answer(say(c >> 20 & 255, c >> 8 & 0xFFF, c & 255), 0);
		}
	}
	uint32_t say(uint32_t n, uint32_t verb, uint32_t p) {
		if (verb == GetPinSense) return n == 3 ? 0x80000000u : 0;
		if (verb == GetConfig) return 0x18560010u + n;
		if (verb == GetConnections) return n - 1;
		if (verb < 0xF00) set[n << 12 | verb] = p;
		if (verb != GetParam) return 0;
		if (p == Vendor) return 0x1002AA01;
		if (p == GroupType) return 1;
		if (p == Nodes) return n == 0 ? 0x00010001 : 0x00020004;
		if (p == WidgetCaps) return n % 2 ? 0x00400381 : 0x00000221;
		if (p == PinCaps) return 0x01000094;
		return p == ConnectionCount;
	}
};
static bool go(Model &m, Codec *c, Link<Model> &l) { const uint16_t k = l.begin(0x1000, m.page); return k && l.read(k, c); }
int main() {
	{ Model m; Link<Model> l(m); Codec c; assert(go(m, &c, l));
	  assert(c.vendor == 0x1002AA01 && c.group == 1 && c.outputs == 2 && c.pins == 2 && c.pin[0].node == 3 && c.pin[0].sense >> 31 && !c.pin[1].sense && c.pin[1].firstInput == 4);
	  uint32_t v; for (int i = 0; i < 600; i++) { assert(l.param(0, 0, Vendor, &v) && v == 0x1002AA01); }      // both rings wrap
	  assert(l.halt() && !(m.r32(GCTL) & 1)); }
	{ Model m; Link<Model> l(m); Codec c; assert(go(m, &c, l)); static uint32_t bdl[16];
	  assert(l.route(0, 2, 3, 1) && m.set[2 << 12 | 0x200] == 0x11 && m.set[2 << 12 | 0x706] == 0x10 && m.set[3 << 12 | 0x707] == 0x40 && m.set[3 << 12 | 0x785] == 0x11);
	  assert(l.play(0, 1, 0x2000, bdl, 0x3000, n48pcm::kPartBytes, n48pcm::kParts) && m.r32(0x88) == 65536 && m.r16(0x8C) == 3 && m.r16(0x92) == 0x11 && m.r32(0x98) == 0x2000);
	  assert(m.r8(0x80) == 2 && m.r8(0x82) == 0x10 && bdl[4] == 0x3000 + 16384 && bdl[14] == 16384 && bdl[12] == 0x3000 + 49152);
	  assert(l.silence() && !m.r8(0x80)); l.unroute(0, 2, 3); assert(m.set[2 << 12 | 0x706] == 0 && l.halt()); }
	{ Model m; m.chatty = true; Link<Model> l(m); Codec c; assert(go(m, &c, l) && c.pins == 2); }
	{ Model m; m.noCodec = true; Link<Model> l(m); Codec c; assert(!go(m, &c, l) && !strcmp(l.failed, "no codec") && l.halt()); }
	{ Model m; m.muteAfter = 5; Link<Model> l(m); Codec c; assert(!go(m, &c, l) && !strcmp(l.failed, "answer"));
	  const int n = m.sent; uint32_t v; assert(!l.param(0, 0, Vendor, &v) && m.sent == n && l.halt()); }       // nothing is sent after a missing answer
	{ Model m; m.dead = true; Link<Model> l(m); Codec c; assert(!go(m, &c, l) && !l.halt()); }
	{ Model m; Link<Model> l(m); Codec c; assert(go(m, &c, l)); m.wontStop = true; assert(!l.halt()); }
	puts("hda_test: PASS");
}
