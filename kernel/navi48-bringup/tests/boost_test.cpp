// Host test of n48_boost_pure.h (the static_asserts are the test; this file only has to compile and run).
#include <cstdio>
#include "../src/amd/n48_boost_pure.h"
int main() {
    using namespace n48boost;
    State s {}; int armed = 0;
    for (uint64_t t = 1000000000ull; t < 3000000000ull; t += 85000000ull) armed += note(s, t, t + 20000000ull) ? 1 : 0;   // Photo Filter shape: 20 ms GPU per 85 ms
    std::printf("boost_test: Photo-Filter-shaped load armed the boost %d times; static_asserts passed\n", armed);
    // 0.1.195: every listed name matches itself as p_comm gives it (16 characters at most), once
    int bad = 0;
    for (const LightName &l : kLight) { char c[17] = {}; for (int i = 0; i < 16 && l.name[i]; i++) c[i] = l.name[i]; if (!light_app(c) || (l.prefix && !light_match(l, c))) { bad++; std::printf("light name %s does not match itself\n", l.name); } }
    // the programs seen in the drivers' logs of 23 - 24 Dec 2026
    const char *light[] = {"Microsoft Edge H", "Google Chrome He", "Claude Helper", "Spotify Helper", "launcher-Helper ", "iStat Menus help", "com.apple.Safari", "WallpaperMacinto", "Codex (Aperitif)", "System Informati"};
    const char *heavy[] = {"Geekbench 7", "geekbench_avx2", "java", "eurotrucks2", "cs2_osx64", "MC_Client", "Skydive", "n48enctest", "launcher", "OBS", "Resolve", "heaven_x64.macos", "RDNA3", "Operator", "Arcade"};
    for (const char *n : light) if (!light_app(n)) { bad++; std::printf("%s should be light\n", n); }
    for (const char *n : heavy) if (light_app(n)) { bad++; std::printf("%s should be heavy\n", n); }
    // 0.1.225: the lowest clock with aligned doorbells
    {
        const uint64_t s1 = 1000000000ull, until = 50 * s1;
        const bool ok = floor_wanted(true, true, until, 49 * s1) && floor_wanted(true, true, until, 59 * s1) && !floor_wanted(true, true, until, 60 * s1) &&
                        !floor_wanted(false, true, until, 49 * s1) && !floor_wanted(true, false, until, 49 * s1) && !floor_wanted(true, true, 0, s1) &&
                        floor_mhz(0, 0) == 2000u && floor_mhz(600, 1500) == 1500u && floor_mhz(0, 3000) == 2000u && floor_mhz(1200, 1000) == 1200u;
        if (!ok) { bad++; std::printf("the boost's lowest clock is wrong\n"); }
        // a benchmark: a second of work, five seconds of its own CPU work, for five minutes: one up and one down
        unsigned changes = 0; bool was = false;
        for (uint64_t t = s1; t < 400 * s1; t += s1 / 2) { const uint64_t k = t / (6 * s1), last = (k > 49 ? 49 : k) * 6 * s1 + s1; const bool w = floor_wanted(true, true, last + kSmartHoldNs, t); if (w != was) changes++; was = w; }
        if (changes != 2u || was) { bad++; std::printf("the boost's lowest clock changed %u times\n", changes); }
    }
    // 0.1.196: the WindowServer poke. frames(rate, stuckUs): `rate` frames a second for 5 s, each kept waiting `stuckUs` unless poked; a look every 100 us
    auto frames = [](unsigned rate, unsigned stuckUs, unsigned *late) {
        WsWait w {}; unsigned pokes = 0; *late = 0; uint64_t front = 7;
        for (unsigned f = 0; f < rate * 5u; f++) {
            const uint64_t t0 = 1000000000ull + (uint64_t)f * 1000000000ull / rate; front++;
            for (unsigned us = 0; us <= stuckUs; us += 100u) {
                const WsDo d = ws_stuck(w, front, t0 + (uint64_t)us * 1000ull);
                if (d == WsDo::Poke) { pokes++; break; }      // the poke frees the core
                if (us >= 1000u) (*late)++;
                if (d == WsDo::Leave) break;
            }
        }
        return pokes;
    };
    unsigned late = 0;
    const unsigned photoshop = frames(230, 7000, &late), lateP = late;       // 0.1.132's case: 230 frames a second, 7 ms and more
    if (photoshop < 230u * 5u - 21u || lateP > 21u) { bad++; std::printf("Photoshop-shaped: %u pokes, %u frames late\n", photoshop, lateP); }
    const unsigned burst = frames(15, 7000, &late);                          // a benchmark's window: some late frames a second
    if (burst != 0u) { bad++; std::printf("burst-shaped: %u pokes\n", burst); }
    const unsigned brief = frames(230, 300, &late);                          // stuck looks that end by themselves in 0.3 ms
    if (brief != 0u) { bad++; std::printf("brief: %u pokes\n", brief); }
    WsWait w {};                                                             // after the busy second is over the rule goes back to leaving frames alone
    for (unsigned f = 0; f < 60u; f++) for (uint64_t us = 0; us <= 1100ull; us += 1100ull) (void)ws_stuck(w, f + 1u, 1000000000ull + f * 10000000ull + us * 1000ull);
    if (ws_stuck(w, 100, 1700000000ull) != WsDo::Poke) { bad++; std::printf("the rule did not switch on\n"); }
    if (ws_stuck(w, 101, 9000000000ull) != WsDo::Wait || ws_stuck(w, 101, 9001000000ull) != WsDo::Leave) { bad++; std::printf("the rule did not switch off again\n"); }
    if (ws_look_again_us(w, 9000400000ull) != 600u) { bad++; std::printf("look again\n"); }
    if (ws_mode(0) != WsMode::Rule || ws_mode(1) != WsMode::Always || ws_mode(2) != WsMode::Off) bad++;
    std::printf("WindowServer poke: Photoshop-shaped %u pokes (%u late), burst-shaped %u, brief %u\n", photoshop, lateP, burst, brief);
    return armed > 0 && bad == 0 ? 0 : 1;
}
