#include "n48_pcm.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
using namespace n48pcm;
static uint32_t bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
int main() {
	assert(kGain[0] == 0 && kGain[100] == 65536 && kGain[88] == 32846);
	srand(1);
	for (int i = 0; i < 2000000; i++) {
		const float f = (rand() / float(RAND_MAX) * 2 - 1) * (i % 3 ? 1.f : i % 2 ? 1e-3f : 3.f); const uint32_t g = kGain[i % 101];
		double want = std::floor(std::fabs(double(f)) * g / 65536 * 32768 + 0.5); if (f < 0) want = -want;
		want = want > 32767 ? 32767 : want < -32768 ? -32768 : want;
		assert(std::fabs(sample(bits(f), g) - want) <= 1);
	}
	assert(sample(bits(1.f), 65536) == 32767 && sample(bits(-1.f), 65536) == -32768 && sample(bits(0.5f), 65536) == 16384 && sample(bits(-0.f), 65536) == 0);
	assert(sample(bits(INFINITY), 65536) == 32767 && sample(bits(-INFINITY), 65536) == -32768 && sample(bits(NAN), 65536) == 0 && sample(bits(1e9f), kGain[1]) == 32767 && sample(bits(1.f), 0) == 0);
	for (double ppm : { 0., 120., -300. }) {      // the card's clock against the host's; readings every 10 ms with up to 0.7 ms of position jitter
		const double rate = kRate * (1 + ppm * 1e-6); Loop l; uint64_t t0 = 5000000000ull, out[4]; l.start(t0);
		unsigned wraps = 0; double worst = 0; uint64_t last = t0;
		for (uint64_t t = t0; t < t0 + 120000000000ull; t += 10000000ull + rand() % 300000) {
			if (t > t0 + 60000000000ull && t < t0 + 60010000000ull) t += 900000000ull;      // the poll was held up for 0.9 s once
			const double played = (t - t0) * 1e-9 * rate; const uint64_t f = uint64_t(played > 32 ? played - rand() % 32 : 0);
			const unsigned n = l.poll(t, uint32_t(f % kFrames), out);
			for (unsigned i = 0; i < n; i++) {
				wraps++; const double truth = t0 + wraps * double(kFrames) / rate * 1e9; const double e = std::fabs(double(out[i]) - truth); if (wraps > 40 && e > worst) worst = e;
				assert(out[i] > last && out[i] < t + 2000000ull); last = out[i];
			}
		}
		const unsigned want = unsigned(120. * rate / kFrames); assert(wraps >= want - 1 && wraps <= want + 3 && worst < 1500000); 
		printf("%+.0f ppm: %u wraps, worst error %.3f ms\n", ppm, wraps, worst / 1e6);
	}
	puts("pcm_test: PASS");
}
