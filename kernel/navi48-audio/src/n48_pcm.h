// n48_pcm.h: what the audio engine computes, without floating point (kernel code): the mixer's 32-bit floats to 16-bit samples with a volume, and the
// time of each buffer wrap from the stream position. Host-tested (tests/pcm_test.cpp).
#pragma once
#include <stdint.h>
namespace n48pcm {
constexpr uint32_t kRate = 48000, kFrames = 16384, kFrameBytes = 4, kParts = 4;      // 341 ms, stereo, 16 bit
constexpr uint32_t kBytes = kFrames * kFrameBytes, kPartBytes = kBytes / kParts;
constexpr int32_t kVolumeMax = 100;                                                   // half-dB steps, 0 = silent, 100 = 0 dB
constexpr uint32_t kGain[101] = { 0, 220, 233, 246, 261, 276, 293, 310, 328, 348, 369, 390, 414, 438, 464, 491, 521, 551, 584, 619, 655, 694, 735, 779, 825, 874, 926, 981, 1039, 1100, 1165, 1234, 1308, 1385, 1467, 1554, 1646, 1744, 1847, 1957, 2072, 2195, 2325, 2463, 2609, 2764, 2927, 3101, 3285, 3479, 3685, 3904, 4135, 4380, 4640, 4915, 5206, 5514, 5841, 6187, 6554, 6942, 7353, 7789, 8250, 8739, 9257, 9806, 10387, 11002, 11654, 12345, 13076, 13851, 14672, 15541, 16462, 17437, 18471, 19565, 20724, 21952, 23253, 24631, 26090, 27636, 29274, 31008, 32846, 34792, 36854, 39037, 41350, 43801, 46396, 49145, 52057, 55142, 58409, 61870, 65536 };

// IEEE 754 single (its bits) x gain (65536 = 1) -> 16 bit, rounded to nearest, clipped; NaN = silence.
inline int16_t sample(uint32_t bits, uint32_t gain) {
	const uint32_t e = bits >> 23 & 255u; const bool neg = bits >> 31;
	if (e == 255u && (bits & 0x7fffffu)) return 0;
	if (e < 103u || !gain) return 0;                          // below 2^-24
	int64_t v = (bits & 0x7fffffu) | 0x800000u;               // x = v * 2^(e - 150)
	if (e >= 135u) v = int64_t(1) << 40;                      // 256 and more: clipped below at any gain
	else if (e >= 126u) v <<= e - 126u; else v >>= 126u - e;  // now x * 2^24
	v = (v * int64_t(gain) + (int64_t(1) << 24)) >> 25;       // x 2^24 x 2^16 -> x 2^15
	if (neg) v = -v;
	return v > 32767 ? int16_t(32767) : v < -32768 ? int16_t(-32768) : int16_t(v);
}

// The host time (ns) at which the stream passed the start of the buffer, from positions polled every few ms. The stream runs on the card's clock, so the
// loop length follows it slowly; single readings only nudge the estimate.
struct Loop {
	uint64_t base { 0 }; int64_t period { 0 }; bool first { true };
	static constexpr int64_t kNominal = int64_t(kFrames) * 1000000000ll / kRate;
	void start(uint64_t now) { base = now; period = kNominal; first = true; }
	// Returns how many wraps to report (their times in out[0..]).
	unsigned poll(uint64_t now, uint32_t frame, uint64_t out[4]) {
		const int64_t wrap = int64_t(now) - int64_t(frame) * 1000000000ll / kRate;      // the latest wrap as this reading sees it
		const int64_t loops = (wrap - int64_t(base) + period / 2) / period;
		if (loops <= 0) return 0;
		const unsigned n = loops > 4 ? 4u : unsigned(loops);
		int64_t error = wrap - (int64_t(base) + loops * period);
		const int64_t limit = kNominal / 1000;                       // 0.1 %
		for (unsigned i = 0; i < n; i++) out[i] = base + uint64_t((loops - n + 1 + i) * period);
		const int64_t step = first ? error : error / 8;
		out[n - 1] += uint64_t(step); base = out[n - 1]; first = false;
		error = error > limit ? limit : error < -limit ? -limit : error;
		period += error / 64;
		if (period > kNominal + limit) period = kNominal + limit;
		if (period < kNominal - limit) period = kNominal - limit;
		return n;
	}
};
}  // namespace n48pcm
