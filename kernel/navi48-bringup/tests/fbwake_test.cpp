// The end of a system sleep for the display clients (src/Navi48FbWake.h), against a model of IOAcceleratorFamily2's display machine:
// each "will sleep 0" from any frame buffer begins a display mode change on every display, each "did wake 0" ends one, and
// transactions are taken only while none is open and the "asleep" flag is clear. Then the restart guard's treatment of the kernel task.
#include <cstdio>
#include <initializer_list>
#include "../src/Navi48FbWake.h"
#include "../src/amd/native_disp_flow.h"
static int checks, bad;
#define CHECK(c) do { ++checks; if (!(c)) { ++bad; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
struct Family {
	int displays, open = 0, lowest = 0, enables = 0; bool asleep = false, on = true;
	void willSleep(bool info) { if (!info) { open += displays; on = false; } else asleep = true; }
	void didWake(bool info) {
		if (info) { asleep = false; return; }
		for (int i = 0; i < displays; i++) if (--open == 0) { on = true; enables++; }
		if (open < lowest) lowest = open;
	}
	bool takes() const { return on && !asleep && open == 0; }
};
struct Mac {
	Family fam; n48fbwake::State st[3] {}; int n;
	explicit Mac(int displays) : fam { displays }, n(displays) {}
	void sleep(int infos = 2) { for (int info = 0; info < infos; info++) for (int i = 0; i < n; i++) { n48fbwake::will_sleep(st[i], info != 0); fam.willSleep(info != 0); } }
	uint32_t on(int i) { return n48fbwake::did_wake(st[i], [this](bool info) { fam.didWake(info); }); }
	void wake() { for (int i = 0; i < n; i++) on(i); }
};
int main() {
	for (int displays : { 1, 2, 3 }) {
		Mac m(displays);
		CHECK(m.fam.takes());
		m.wake(); CHECK(m.fam.takes() && m.fam.enables == 0);              // a power-on with no sleep before it sends nothing
		for (int round = 1; round <= 5; round++) {
			m.sleep(); CHECK(!m.fam.takes() && n48fbwake::owed(m.st[0]));
			for (int i = 0; i < displays; i++) { CHECK(!m.fam.takes()); CHECK(m.on(i) == 1u); }
			CHECK(m.fam.takes() && m.fam.enables == round && m.fam.lowest == 0 && !n48fbwake::owed(m.st[0]));
			m.wake(); CHECK(m.fam.takes() && m.fam.lowest == 0);           // the same power-on again (doze and back): nothing is sent twice
		}
		m.sleep(); m.sleep(); m.wake();                                    // two sleeps with no power-on between them
		CHECK(m.fam.takes() && m.fam.lowest == 0);
		m.sleep(1); m.wake(); CHECK(m.fam.takes() && m.fam.lowest == 0);   // only the first half was sent
	}
	{   // without the fix: the state the log showed
		Mac m(3); m.sleep(); CHECK(m.fam.open == 9 && !m.fam.takes());
	}
	{   // the order: "awake" (info 1) before the counted halves, and the bound
		n48fbwake::State s {}; for (int i = 0; i < 100; i++) n48fbwake::will_sleep(s, false);
		n48fbwake::will_sleep(s, true);
		int k = 0; bool first = false;
		CHECK(n48fbwake::did_wake(s, [&](bool info) { if (k++ == 0) first = info; }) == n48fbwake::kMaxOwed);
		CHECK(first && k == (int)n48fbwake::kMaxOwed + 1 && !n48fbwake::owed(s));
	}
	{   // the restart guard
		using namespace n48disp; const uint64_t s = 1000000000ull;
		CrashGuard g {};
		CHECK(!guard_on_init_fb(g, 1 * s, 400u));                          // WindowServer starts
		for (uint64_t t = 2; t < 40; t++) CHECK(!guard_on_init_fb(g, t * s, kGuardKernelTask));    // sleeps in a row
		CHECK(!guard_on_init_fb(g, 41 * s, 400u));                         // the same WindowServer sets its modes: still no start
		CHECK(!guard_on_init_fb(g, 42 * s, 500u));                         // a new one
		CHECK(!guard_on_init_fb(g, 43 * s, kGuardKernelTask));
		CHECK(guard_on_init_fb(g, 44 * s, 600u));                          // the third start inside 120 s still trips, sleeps between or not
		CrashGuard u {};                                                   // no WindowServer known: the kernel task counts as before
		CHECK(!guard_on_init_fb(u, 1 * s, kGuardKernelTask));
		CHECK(!guard_on_init_fb(u, 2 * s, kGuardKernelTask));
		CHECK(guard_on_init_fb(u, 3 * s, kGuardKernelTask));
	}
	{   // the current mode while the card comes back
		using namespace n48fbwake; constexpr uint32_t busy = 1u, failed = 2u;
		LastMode l {}; uint32_t now = 9u, fl = 9u; int reads = 0; uint32_t raster = 1u, rfl = 0u;
		auto ask = [&](bool held) { return mode_state(l, held, &now, &fl, busy, failed, [&](uint32_t *n, uint32_t *f) { ++reads; *n = raster; *f = rfl; return 0; }); };
		CHECK(ask(true) == 0 && now == 0u && fl == busy && reads == 0);      // nothing known yet: "busy", never "failed"
		CHECK(ask(false) == 0 && now == 1u && fl == 0u && reads == 1);
		raster = 0u;                                                         // the card is off: its registers name no mode
		CHECK(ask(true) == 0 && now == 1u && fl == 0u && reads == 1);        // the last mode, and the card was not asked
		bool ok = false; uint32_t m = 0;
		CHECK(mode_set_held(l, true, 1u, &m, &ok) && ok && m == 1u);
		CHECK(mode_set_held(l, true, 2u, &m, &ok) && !ok && m == 1u);
		CHECK(!mode_set_held(l, false, 2u, &m, &ok));
		CHECK(ask(false) == 0 && now == 0u && reads == 2);                   // back, and really without a mode: reported as before
		raster = 2u; rfl = busy; (void)ask(false); CHECK(l.mode == 1u);      // a change under way is not remembered
		rfl = failed; (void)ask(false); CHECK(l.mode == 1u);
		rfl = 0u; (void)ask(false); CHECK(l.mode == 2u);
		mode_note(l, 0u); CHECK(l.mode == 2u);
	}
	printf("fbwake: %d checks, %d failed\n", checks, bad);
	return bad != 0;
}
