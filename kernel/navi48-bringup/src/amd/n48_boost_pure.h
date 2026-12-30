//
//  n48_boost_pure.h - 0.0.988: the busy boost (pure: no kernel, no IO; host test tests/boost_test.cpp).
//
//  Measured 23 Nov 2026 (Geekbench 7 GPU, Metal 216/217, the same card and build): a boot WITH the idle fix (NVRAM navi48-idlex = 680:
//  the idle poke of 900 and the kick of 902 send the scheduler a QUERY_SCHEDULER_STATUS as soon as the core shows the stuck fetcher
//  pattern, so the firmware sees an idle core between jobs, gates its clocks and lets the GFX clock follow the load) scores ~140 000;
//  a boot WITHOUT it (the guard had cleared the experiment) scores ~157 000 .. 161 000. The workloads that lose are the bursty ones,
//  a few milliseconds of GPU work between tens of milliseconds of the application's own CPU work: Horizon Detection 84k vs 153-183k,
//  Photo Filter 139k vs 203k, Video Filter 106k vs 141-167k, Path Tracer 106k vs 133-136k. Their average activity is low, so the
//  firmware keeps the clock low and every burst starts on a gated, slow core. Without the idle fix the desktop draws 130 W at rest.
//
//  The boost keeps both: while APPLICATION queues (never WindowServer's) have kept the GPU busy for at least kBusyNs inside one
//  kWindowNs window (12 %), the idle poke and the kick are skipped for kHoldNs. The core then reports busy, exactly as in a boot without the
//  idle fix, and the firmware runs it at full clock. Light work (a user interface, video playback: under 10 % GPU time) never
//  reaches the threshold and the idle fix acts as before. Nothing is sent to the SMU and no register is written: the only effect is
//  that a poke which would have been sent is not sent.
//
#pragma once
#include <stdint.h>

namespace n48boost {

constexpr uint64_t kWindowNs    = 100000000ull;   // 100 ms: the window in which application GPU time is summed
constexpr uint64_t kBusyNs      = 12000000ull;    // 12 ms of it (12 %) arms the boost. A period is counted until the application's wait sees it
                                                  // finished, tens of microseconds late for tiny jobs: a 160 Hz user interface reads up to ~8 %
constexpr uint64_t kHoldNs      = 250000000ull;   // the pokes are skipped for 250 ms from the last arming
constexpr uint64_t kSampleCapNs = 50000000ull;    // one busy period counts for at most 50 ms (a hung or forgotten queue cannot hold the boost)

constexpr uint64_t kSmartHoldNs = 1000000000ull;  // 0.1.195, the smart mode: 1 s. Only heavy applications arm it, and their own CPU work between two bursts
                                                  // is often longer than 250 ms (Geekbench 7, 24 Dec 2026: ~2000 pokes in every 5000 ticks of a run with the boost on)

struct State { uint64_t winStartNs, busyNs, untilNs; };

// One finished busy period of an application queue: it became busy at startNs and was seen idle again at nowNs.
// Returns true when this period armed (or re-armed) the boost.
constexpr bool note(State &s, uint64_t startNs, uint64_t nowNs, uint64_t holdNs = kHoldNs) {
    if (startNs == 0ull || nowNs <= startNs) return false;
    uint64_t d = nowNs - startNs;
    if (d > kSampleCapNs) d = kSampleCapNs;
    if (nowNs < s.winStartNs || nowNs - s.winStartNs >= kWindowNs) { s.winStartNs = nowNs - d; s.busyNs = 0ull; }   // a new window, opened where this period began
    s.busyNs += d;
    if (s.busyNs < kBusyNs) return false;
    s.untilNs = nowNs + holdNs;
    return true;
}
constexpr bool active(uint64_t untilNs, uint64_t nowNs) { return nowNs < untilNs; }

// 0.1.225: the boost with aligned doorbells (issue #37, 0.1.217). All the boost did was not to clear the stuck fetcher; with aligned doorbells the core
// never gets stuck (0 of 218 log intervals on 29 Dec 2026, against nearly every one before), so there was nothing left to skip and the boost did
// nothing: Geekbench 7 Metal 159 678 against 195 957 with navi48-dbalign=2 on an XFX RX 9070 XT (one run each, reported 29 Dec 2026), power falling to
// ~40 W between the bursts. Now the boost asks the power firmware for a lowest GFX clock while it holds: the message and the range of a profile's
// "lowest clock" (0.1.206), so a burst starts at kFloorMHz and not at the bottom. An idle core still sleeps. It goes back kFloorHoldNs after the last
// heavy work, so two programs' pauses do not become messages: at most one up and one down in that time.
constexpr uint64_t kFloorHoldNs = 10000000000ull;
constexpr uint32_t kFloorMHz = 2000u;
constexpr bool floor_wanted(bool aligned, bool on, uint64_t untilNs, uint64_t nowNs) { return aligned && on && untilNs != 0ull && nowNs < untilNs + kFloorHoldNs; }
// base = the lowest clock of the settings in force, cap = their highest one (0 = none): never above the cap, never below the base.
constexpr uint32_t floor_mhz(uint32_t base, uint32_t cap) { const uint32_t f = cap != 0u && cap < kFloorMHz ? cap : kFloorMHz; return f > base ? f : base; }

// NVRAM navi48-boost: 1 = this boot only (the driver deletes the variable when it reads it), 2 = every boot until the variable is removed.
constexpr bool nvram_once(uint32_t v) { return v == 1u; }
constexpr bool nvram_always(uint32_t v) { return v == 2u; }

// 0.1.196: WindowServer behind a stuck core while the boost holds. 0.1.132 poked at every such look (Photoshop on the 4K: ~230 frames a second
// waited 7 .. 15 ms). Each poke also lets the core rest, and a program that works in short bursts then starts its next burst on a slow clock:
// Geekbench 7 Metal 165 000 - 167 123 with ~280 such pokes in a run, 175 246 with none (24 Dec 2026, RX 9070 XT, the same evening).
// The rule: a frame that a stuck core has kept waiting for 1 ms is late. A few late frames a second are left alone; from kWsLateFrames in a
// second on (in this one or the one before) every stuck look is poked at once, as 0.1.132 did, until the rate falls below that again.
constexpr uint64_t kWsStuckNs = 1000000ull, kWsWindowNs = 1000000000ull;
constexpr uint32_t kWsLateFrames = 20u;      // the benchmark above: about 5 such looks a second on average; Photoshop: 230
struct WsWait { uint64_t front, sinceNs, winStartNs; uint32_t late, latePrev; bool seen, counted; };
enum class WsDo : uint32_t { Wait, Leave, Poke };
// One look: the core shows the stuck pattern and WindowServer's ring has work. `front` = the ring's retired sequence number (it names the
// frame that waits next). Wait = look again when the frame has waited kWsStuckNs.
constexpr WsDo ws_stuck(WsWait &w, uint64_t front, uint64_t nowNs) {
    if (w.winStartNs == 0ull || nowNs < w.winStartNs || nowNs - w.winStartNs >= kWsWindowNs) {
        w.latePrev = w.winStartNs != 0ull && nowNs >= w.winStartNs && nowNs - w.winStartNs < 2ull * kWsWindowNs ? w.late : 0u;
        w.late = 0u; w.winStartNs = nowNs;
    }
    if (!w.seen || w.front != front || nowNs < w.sinceNs) { w.seen = true; w.counted = false; w.front = front; w.sinceNs = nowNs; }
    const bool often = w.late >= kWsLateFrames || w.latePrev >= kWsLateFrames;
    if (!often && nowNs - w.sinceNs < kWsStuckNs) return WsDo::Wait;
    if (!w.counted) { w.counted = true; w.late++; }
    return often ? WsDo::Poke : WsDo::Leave;
}
constexpr uint32_t ws_look_again_us(const WsWait &w, uint64_t nowNs) {
    const uint64_t waited = nowNs > w.sinceNs ? nowNs - w.sinceNs : 0ull;
    return waited >= kWsStuckNs ? 1u : (uint32_t)((kWsStuckNs - waited + 999ull) / 1000ull);
}
// NVRAM navi48-wspoke: 2 = never poke for WindowServer while the boost holds, 1 = at every look (0.1.132 .. 0.1.195), anything else = the rule above
enum class WsMode : uint32_t { Off, Always, Rule };
constexpr WsMode ws_mode(uint32_t v) { return v == 2u ? WsMode::Off : v == 1u ? WsMode::Always : WsMode::Rule; }

// 0.1.195: navi48-boost = 3, the smart boost (every boot): the same boost, but programs that only draw windows, pages and video do not arm it.
// With 2 a video in a browser keeps the card at full clock (120 - 135 W on an RX 9070 XT, ~55 W without the boost); with 0 every application
// starts each burst on a slow core (Geekbench 7 Metal 151 872 against 167 123 with 2, the same Mac and hour).
// The rule is the program's name: a program that is NOT listed here is heavy, so at worst it is treated as with 2. A listed one is treated as
// with 0. This is a clock choice, never an admission: whether a program may use the card is decided elsewhere (native_appident_pure.h).
constexpr bool nvram_smart(uint32_t v) { return v == 3u; }
struct LightName { const char *name; bool prefix; };       // compared with p_comm: the first 16 characters of the executable's name
constexpr LightName kLight[] = {
    // browsers: their own process and their GPU helper ("Microsoft Edge H", "Google Chrome He", "Firefox GPU Help")
    {"Microsoft Edge", true}, {"Google Chrome", true}, {"Chromium", true}, {"Brave Browser", true}, {"Opera", false}, {"Vivaldi", true},
    {"firefox", true}, {"Firefox", true}, {"Arc", false}, {"Orion", false}, {"zen", false}, {"Thorium", true}, {"Safari", true}, {"plugin-container", false},
    // macOS's own services and helpers: com.apple.WebKit.GPU, com.apple.Safari..., com.apple.appkit...
    {"com.apple.", true}, {"VTDecoderXPCServ", false}, {"VTEncoderXPCServ", false}, {"Wallpaper", true},
    // macOS's own applications that draw windows, maps and films
    {"Finder", false}, {"Dock", true}, {"Spotlight", false}, {"ControlCenter", false}, {"NotificationCent", false}, {"System Settings", false},
    {"System Informati", false}, {"system_profiler", false}, {"Activity Monitor", false}, {"Terminal", false}, {"Preview", false}, {"QuickTime Player", false},
    {"Maps", false}, {"Weather", true}, {"Music", false}, {"TV", false}, {"Mail", false}, {"Messages", false}, {"Notes", false}, {"Photo Booth", false},
    // video players
    {"IINA", false}, {"VLC", false}, {"mpv", false}, {"Movist", true}, {"Infuse", true}, {"PhoneCam", false},
    // messengers, music, AI chat windows
    {"Discord", true}, {"Telegram", true}, {"WhatsApp", true}, {"Slack", true}, {"Signal", false}, {"Spotify", true}, {"zoom.us", false}, {"Microsoft Teams", true},
    {"ChatGPT", true}, {"Claude", true}, {"Codex", true},
    // this project's tools, Steam's own window (a game is a program of its own) and small status programs
    {"RDNA4", true}, {"steam_osx", false}, {"RyzenStatus", false}, {"iStat Menus", true}, {"DisplayWidget Ce", false}, {"KeePassXC", false}, {"AmneziaWG", false}, {"NextDNS", false},
};
constexpr bool light_match(const LightName &l, const char *comm) {
    unsigned i = 0;
    for (; i < 16u && l.name[i] != 0; i++) if (comm[i] != l.name[i]) return false;
    return l.prefix || i == 16u || comm[i] == 0;
}
// Any "<App> Helper" (or "<app>-Helper") is Chromium's / Electron's process that draws the windows of a web-page application ("Steam Helper", "Discord Helper").
constexpr bool helper_name(const char *comm) {
    const char h[] = "Helper";
    for (unsigned i = 1; i < 16u && comm[i] != 0; i++) {
        if (comm[i - 1] != ' ' && comm[i - 1] != '-') continue;
        unsigned k = 0;
        while (h[k] != 0 && i + k < 16u && comm[i + k] == h[k]) k++;
        if (h[k] == 0) return true;
    }
    return false;
}
constexpr bool light_app(const char *comm) {
    if (comm == nullptr || comm[0] == 0) return false;
    for (const LightName &l : kLight) if (light_match(l, comm)) return true;
    return helper_name(comm);
}

namespace selftest {
constexpr uint64_t ms(uint64_t v) { return v * 1000000ull; }
// a user interface: 0.5 ms of GPU every 16 ms for a second -> never armed
constexpr bool ui_never() { State s {}; for (uint64_t t = ms(1000); t < ms(2000); t += ms(16)) if (note(s, t, t + 500000ull)) return false; return s.untilNs == 0ull; }
// a 160 Hz user interface whose jobs read as 0.5 ms each (8 %) -> never armed
constexpr bool ui160_never() { State s {}; for (uint64_t t = ms(1000); t < ms(2000); t += 6250000ull) if (note(s, t, t + 500000ull)) return false; return s.untilNs == 0ull; }
// a burst workload: 15 ms of GPU every 60 ms -> armed by the first burst, still held 200 ms after the last one, released 300 ms after it
constexpr bool burst_holds() {
    State s {}; uint64_t last = 0;
    for (uint64_t t = ms(1000); t < ms(2000); t += ms(60)) { if (!note(s, t, t + ms(15))) return false; last = t + ms(15); }
    return active(s.untilNs, last + ms(200)) && !active(s.untilNs, last + ms(300));
}
// many tiny jobs: 40 us each, 12 000 a second (48 % busy) -> armed inside the first 40 ms
constexpr bool tiny_jobs() { State s {}; for (uint64_t t = ms(1000); t < ms(1040); t += 83000ull) if (note(s, t, t + 40000ull)) return true; return false; }
// one endless period counts 50 ms at most, and a start of 0 or a clock that ran backwards is ignored
constexpr bool capped() { State s {}; const bool a = note(s, ms(1000), ms(9000)); return a && s.busyNs == kSampleCapNs && !note(s, 0, ms(9100)) && !note(s, ms(9200), ms(9100)); }
static_assert(ui_never(), "a user interface must not arm the boost");
static_assert(ui160_never(), "a 160 Hz user interface must not arm the boost");
static_assert(burst_holds(), "a burst workload arms the boost and it ends 250 ms after the last burst");
static_assert(tiny_jobs(), "a stream of tiny jobs arms the boost");
static_assert(capped(), "one period is capped; bad stamps are ignored");
// the smart mode's longer hold: still active 900 ms after the last burst, over after 1.1 s
constexpr bool smart_holds() { State s {}; return note(s, ms(1000), ms(1015), kSmartHoldNs) && active(s.untilNs, ms(1915)) && !active(s.untilNs, ms(2115)); }
static_assert(smart_holds(), "the smart hold is one second");
static_assert(nvram_smart(3) && !nvram_smart(2) && !nvram_smart(0) && !nvram_always(3) && !nvram_once(3), "3 is the smart boost only");
static_assert(light_app("Microsoft Edge H") && light_app("Microsoft Edge") && light_app("Google Chrome He") && light_app("Firefox GPU Help") && light_app("com.apple.WebKit") &&
              light_app("VTDecoderXPCServ") && light_app("Steam Helper") && light_app("steam_osx") && light_app("Discord Helper") && light_app("WallpaperAerials") && light_app("RDNA4Control"), "windows, pages, video");
static_assert(!light_app("Geekbench 7") && !light_app("geekbench_avx2") && !light_app("java") && !light_app("Resolve") && !light_app("steam_osx_game") && !light_app("eurotrucks2") &&
              !light_app("Archicad") && !light_app("Mapster") && !light_app("Zen Studio") && !light_app("Blender") && !light_app("") && !light_app(nullptr), "everything else is heavy");
static_assert(nvram_once(1) && !nvram_once(2) && nvram_always(2) && !nvram_always(0) && !nvram_once(0), "the NVRAM values");
}

} // namespace n48boost
