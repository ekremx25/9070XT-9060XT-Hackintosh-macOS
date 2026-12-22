// n48_hda.h: the part of Intel's High Definition Audio specification 1.0a this kext needs: controller reset, the command
// rings (CORB / RIRB) and codec questions. Io supplies r8/r16/r32, w8/w16/w32 and us(); tests/hda_test.cpp runs it on a model.
#pragma once
#include <stdint.h>

namespace n48hda {
// 3.3 registers
enum : uint32_t { GCAP = 0x00, VMIN = 0x02, VMAJ = 0x03, GCTL = 0x08, WAKEEN = 0x0C, STATESTS = 0x0E, INTCTL = 0x20,
	CORBLBASE = 0x40, CORBUBASE = 0x44, CORBWP = 0x48, CORBRP = 0x4A, CORBCTL = 0x4C, CORBSIZE = 0x4E,
	RIRBLBASE = 0x50, RIRBUBASE = 0x54, RIRBWP = 0x58, RINTCNT = 0x5A, RIRBCTL = 0x5C, RIRBSTS = 0x5D, RIRBSIZE = 0x5E };
enum : uint32_t { kRingBytes = 4096, kRirbAt = 2048 };       // one page: 256 commands, then 256 answers of 8 bytes
// 7.3 verbs and parameters
enum : uint32_t { GetParam = 0xF00, GetConnections = 0xF02, SetPower = 0x705, GetPinSense = 0xF09, GetConfig = 0xF1C };
enum : uint16_t { kFormat48k16x2 = 0x0011 };      // 3.7.1
enum : uint8_t { Vendor = 0x00, Nodes = 0x04, GroupType = 0x05, WidgetCaps = 0x09, PinCaps = 0x0C, ConnectionCount = 0x0E };

struct Pin { uint8_t node; uint32_t caps, pinCaps, sense, config; uint8_t inputs, firstInput; };
struct Codec { uint8_t address, group, outputs, pins; uint32_t vendor; Pin pin[16]; };

template <class Io> class Link {
public:
	explicit Link(Io &i) : io(i) {}
	const char *failed { nullptr };       // the first step that did not work

	// Controller reset (4.3), then the rings (4.4). `page` is zeroed, 4 KiB, at `bus` for the card. Returns the codec mask.
	uint16_t begin(uint64_t bus, volatile uint32_t *page) {
		ring = page; wp = seen = 0;
		if (!halt()) return fail("stop");
		io.us(200);
		io.w32(GCTL, 1);
		if (!until([&] { return (io.r32(GCTL) & 1) && io.r32(GCTL) != ~0u; })) return fail("leave reset");
		io.us(1000);                  // codecs announce themselves within 521 us
		const uint16_t mask = io.r16(STATESTS) & 0x7FFF;
		if (!mask || mask == 0x7FFF) return fail("no codec");
		io.w32(INTCTL, 0);
		io.w32(CORBLBASE, uint32_t(bus)); io.w32(CORBUBASE, uint32_t(bus >> 32)); io.w8(CORBSIZE, 2);
		io.w32(RIRBLBASE, uint32_t(bus + kRirbAt)); io.w32(RIRBUBASE, uint32_t((bus + kRirbAt) >> 32)); io.w8(RIRBSIZE, 2);
		io.w16(CORBWP, 0); io.w16(CORBRP, 0x8000);
		(void)until([&] { return (io.r16(CORBRP) & 0x8000) != 0; }, 20);      // many controllers never show the bit as set
		io.w16(CORBRP, 0);
		if (!until([&] { return io.r16(CORBRP) == 0; })) return fail("command ring reset");
		io.w16(RIRBWP, 0x8000); io.w16(RINTCNT, 1); io.w8(RIRBSTS, 5);
		io.w8(RIRBCTL, 2); io.w8(CORBCTL, 2);
		if (!until([&] { return (io.r8(CORBCTL) & 2) && (io.r8(RIRBCTL) & 2); })) return fail("command ring start");
		return mask;
	}
	// One command, one answer. Nothing is sent again; after the first missing answer nothing more is sent at all.
	bool ask(uint8_t codec, uint8_t node, uint32_t verb, uint8_t data, uint32_t *answer) {
		if (failed) return false;
		wp = uint8_t(wp + 1); ring[wp] = uint32_t(codec) << 28 | uint32_t(node) << 20 | verb << 8 | data;
		__atomic_thread_fence(__ATOMIC_SEQ_CST);
		io.w16(CORBWP, wp);
		for (;;) {
			if (!until([&] { const uint16_t p = io.r16(RIRBWP); return p != 0xFFFF && uint8_t(p) != seen; })) { fail("answer"); return false; }
			__atomic_thread_fence(__ATOMIC_SEQ_CST);
			seen = uint8_t(seen + 1);
			const uint32_t value = ring[kRirbAt / 4 + seen * 2u], from = ring[kRirbAt / 4 + seen * 2u + 1];
			io.w8(RIRBSTS, 5);
			if ((from & 0x10) || (from & 15) != codec) continue;      // unsolicited, or another codec's
			if (answer) *answer = value;
			return true;
		}
	}
	bool param(uint8_t codec, uint8_t node, uint8_t which, uint32_t *v) { return ask(codec, node, GetParam, which, v); }

	bool read(uint16_t mask, Codec *c) {
		*c = Codec {};
		while (c->address < 15 && !(mask >> c->address & 1)) c->address++;
		const uint8_t a = c->address; uint32_t v = 0, list = 0;
		if (!param(a, 0, Vendor, &c->vendor) || !param(a, 0, Nodes, &list)) return false;
		for (uint32_t n = list >> 16 & 255, e = n + (list & 255); n < e && n < 256 && !c->group; n++) {
			if (!param(a, uint8_t(n), GroupType, &v)) return false;
			if ((v & 255) == 1) c->group = uint8_t(n);
		}
		if (!c->group) return fail("no audio group") != 0;
		if (!ask(a, c->group, SetPower, 0, nullptr) || !param(a, c->group, Nodes, &list)) return false;
		for (uint32_t n = list >> 16 & 255, e = n + (list & 255); n < e && n < 256; n++) {
			if (!param(a, uint8_t(n), WidgetCaps, &v)) return false;
			if ((v >> 20 & 15) == 0) c->outputs++;
			if ((v >> 20 & 15) != 4 || c->pins == 16) continue;
			Pin &p = c->pin[c->pins++]; p.node = uint8_t(n); p.caps = v; uint32_t in = 0;
			if (!param(a, p.node, PinCaps, &p.pinCaps) || !param(a, p.node, ConnectionCount, &in) ||
			    !ask(a, p.node, GetPinSense, 0, &p.sense) || !ask(a, p.node, GetConfig, 0, &p.config)) return false;
			p.inputs = in & 127;
			if (p.inputs) { if (!ask(a, p.node, GetConnections, 0, &v)) return false; p.firstInput = v & 127; }
		}
		return true;
	}
	// A 2-channel 48 kHz 16-bit stream from `pcm` (looped; `parts` blocks of `partBytes`, each a multiple of 128) to one display pin.
	// AMD's own verbs (0x770-0x789): Linux sound/hda/codecs/hdmi/atihdmi.c; the rest is 7.3.3 / 3.3 of the specification.
	bool route(uint8_t a, uint8_t converter, uint8_t pin, uint8_t tag) {
		return ask(a, converter, SetPower, 0, nullptr) && ask(a, pin, SetPower, 0, nullptr) &&
		       ask(a, pin, 0x772, 0, nullptr) && ask(a, pin, 0x789, 1, nullptr) &&                       // no downmix note; channels mapped one by one
		       ask(a, pin, 0x771, 0, nullptr) && ask(a, pin, 0x777, 0x01, nullptr) && ask(a, pin, 0x785, 0x11, nullptr) &&      // front left, front right
		       ask(a, converter, 0x770, 180, nullptr) &&
		       ask(a, converter, 0x200, kFormat48k16x2, nullptr) && ask(a, converter, 0x72D, 1, nullptr) &&
		       ask(a, converter, 0x706, uint8_t(tag << 4), nullptr) && ask(a, converter, 0x70D, 1, nullptr) &&
		       ask(a, pin, 0x707, 0x40, nullptr);
	}
	void unroute(uint8_t a, uint8_t converter, uint8_t pin) { (void)(ask(a, converter, 0x706, 0, nullptr) && ask(a, converter, 0x70D, 0, nullptr) && ask(a, pin, 0x707, 0, nullptr)); }
	bool play(uint32_t stream, uint8_t tag, uint64_t bdlBus, volatile uint32_t *bdl, uint64_t pcmBus, uint32_t partBytes, uint32_t parts) {
		sd = 0x80 + stream * 0x20;
		if (!resetStream()) return fail("stream reset") != 0;
		for (uint32_t i = 0; i < parts; i++) {
			const uint64_t at = pcmBus + uint64_t(i) * partBytes;
			bdl[i * 4] = uint32_t(at); bdl[i * 4 + 1] = uint32_t(at >> 32); bdl[i * 4 + 2] = partBytes; bdl[i * 4 + 3] = 0;
		}
		__atomic_thread_fence(__ATOMIC_SEQ_CST);
		io.w32(sd + 8, partBytes * parts); io.w16(sd + 0xC, uint16_t(parts - 1)); io.w16(sd + 0x12, kFormat48k16x2);
		io.w32(sd + 0x18, uint32_t(bdlBus)); io.w32(sd + 0x1C, uint32_t(bdlBus >> 32));
		io.w8(sd + 3, 0x1C); io.w8(sd + 2, uint8_t(tag << 4)); io.w8(sd, 2);
		if (!until([&] { return (io.r8(sd) & 2) != 0; })) return fail("stream start") != 0;
		return true;
	}
	uint32_t position() { return sd ? io.r32(sd + 4) : 0; }
	uint8_t status() { return sd ? io.r8(sd + 3) : 0; }
	// False = the stream's DMA did not stop.
	bool silence() { if (!sd) return true; io.w8(sd, 0); const bool off = until([&] { return !(io.r8(sd) & 2); }); return resetStream() && off; }

	// Rings off, then controller in reset: from here on it does no DMA. False = it did not obey, keep the page.
	bool halt() {
		if (io.r32(GCTL) == ~0u) return false;
		io.w8(CORBCTL, 0); io.w8(RIRBCTL, 0);
		const bool rings = until([&] { return !(io.r8(CORBCTL) & 2) && !(io.r8(RIRBCTL) & 2); });
		io.w16(WAKEEN, 0); io.w16(STATESTS, 0x7FFF);
		io.w32(GCTL, 0);
		return until([&] { return !(io.r32(GCTL) & 1); }) && rings;
	}
private:
	bool resetStream() {
		io.w8(sd, 1); if (!until([&] { return (io.r8(sd) & 1) != 0; })) return false;
		io.w8(sd, 0); return until([&] { return !(io.r8(sd) & 1); });
	}
	template <class F> bool until(F ready, unsigned tries = 1000) { while (tries--) { if (ready()) return true; io.us(20); } return ready(); }
	uint16_t fail(const char *what) { if (!failed) failed = what; return 0; }
	Io &io; volatile uint32_t *ring { nullptr }; uint8_t wp { 0 }, seen { 0 }; uint32_t sd { 0 };
};
}  // namespace n48hda
