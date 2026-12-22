// The surface table when macOS makes its display surfaces again under old numbers (native_m6_pure.h forget_surface): the sequence of 22 Dec 2026.
#include <cstdio>
#include <initializer_list>
#include "../src/amd/native_m6_pure.h"
using namespace n48m6;
static int checks, bad;
#define CHECK(c) do { ++checks; if (!(c)) { ++bad; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool on(const SurfTable &t, uint32_t id, uint32_t inst) { const Look l = lookup_surface(t, id); return l.found && !l.ambiguous && l.inst == inst; }
int main() {
	static SurfTable t {};
	auto frames = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t inst, int n) { for (int i = 0; i < n; i++) { const uint32_t s[3] = { a, b, c }; (void)learn_surface(t, s[i % 3], inst, true); } };
	frames(6, 7, 12, 0, 30); frames(4, 9, 126, 1, 30); frames(2, 8, 26, 2, 6);
	CHECK(on(t, 2, 2) && on(t, 8, 2) && on(t, 12, 0) && on(t, 4, 1));
	// without the word: a number that moves to another display while its old owner still counts as live is ambiguous
	{ static SurfTable u {}; u = t; (void)learn_surface(u, 8, 1, true); CHECK(lookup_surface(u, 8).ambiguous); }
	// with it: every new surface is announced before its first transaction
	for (uint32_t id : { 2u, 8u, 12u, 26u }) CHECK(forget_surface(t, id) && !lookup_surface(t, id).found);
	CHECK(t.n == 5u && on(t, 6, 0) && on(t, 7, 0) && on(t, 4, 1) && on(t, 9, 1) && on(t, 126, 1) && t.busy == 0u);
	CHECK(learn_surface(t, 2, 0, true) == kLNew && learn_surface(t, 8, 1, true) == kLNew && learn_surface(t, 12, 2, true) == kLNew && learn_surface(t, 26, 1, true) == kLNew);
	CHECK(on(t, 2, 0) && on(t, 8, 1) && on(t, 12, 2) && on(t, 26, 1) && count_ambiguous(t) == 0u);
	CHECK(!forget_surface(t, 77) && !forget_surface(t, 0) && t.n == 9u);
	// a full table: the hole is used again, nothing else moves away
	for (uint32_t id = 200; t.n < kMaxSurf; id++) (void)learn_surface(t, id, 0, true);
	CHECK(forget_surface(t, 6) && t.n == kMaxSurf - 1u && on(t, 2, 0) && on(t, 200, 0));
	CHECK(learn_surface(t, 6, 2, true) == kLNew && t.n == kMaxSurf && on(t, 6, 2));
	uint8_t b[kBlobMax2]; const uint32_t len = blob_build_v2(t, 9u, b, sizeof b);
	CHECK(len == kBlobHdr2 + kMaxSurf * kBlobEnt);
	bool zero = false; for (uint32_t i = 0; i < kMaxSurf; i++) zero |= (b[kBlobHdr2 + i * kBlobEnt] | b[kBlobHdr2 + i * kBlobEnt + 1]) == 0;
	CHECK(!zero);
	while (t.n) CHECK(forget_surface(t, t.e[0].id));
	CHECK(!lookup_surface(t, 2).found && learn_surface(t, 2, 1, true) == kLNew && on(t, 2, 1));
	printf("m6 forget: %d checks, %d failed\n", checks, bad);
	return bad != 0;
}
