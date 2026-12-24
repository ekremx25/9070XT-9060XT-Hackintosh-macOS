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
    const char *heavy[] = {"Geekbench 7", "geekbench_avx2", "java", "steam_osx", "MC_Client", "Skydive", "n48enctest", "launcher", "OBS", "Resolve", "heaven_x64.macos", "RDNA3", "Operator", "Arcade"};
    for (const char *n : light) if (!light_app(n)) { bad++; std::printf("%s should be light\n", n); }
    for (const char *n : heavy) if (light_app(n)) { bad++; std::printf("%s should be heavy\n", n); }
    return armed > 0 && bad == 0 ? 0 : 1;
}
