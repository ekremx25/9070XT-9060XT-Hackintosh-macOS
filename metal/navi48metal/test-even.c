// Host test of n48_even.h: an application ahead of the GPU keeps the GPU's pace, at most one frame is queued, a GPU that is ahead is never waited for, and nothing waits for ever.
#include "n48_even.h"
#include <stdio.h>
#include <stdlib.h>
static int fails;
#define CK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint64_t R = 88172645463325252ull; static uint32_t rnd(uint32_t n) { R ^= R << 13; R ^= R >> 7; R ^= R << 17; return (uint32_t)(R >> 20) % n; }
static int cmp(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
// A frame as recorded in X-Plane over water: handed over at three places, 47 %, 46 % and 7 % of the GPU's time, in 3 or 4 buffers, 3 and 1. The application needs `cpu` ms for all
// of it, the GPU `gpu` ms. rule 0: buffers x average time over 30 ms, 1: n48_even.h
#define F 3000
static double step[F]; static struct { double med, p95, rate; int over, most, waits; } O;
static void fly(double cpu, double gpu, int rule) {
    static double end[F * 8 + 8]; static int fr[F * 8 + 8]; int head = 0, tail = 0, most = 0, waits = 0; double t = 0, free_ = 0, avg = 0, lastpop = 0, was = 0; n48ev e = { 0 };
    #define POP(T) while (head < tail && end[head] <= (T)) { const double from = head && end[head - 1] > lastpop ? end[head - 1] : lastpop; double s = end[head] - from; if (s < 0) s = 0; avg = avg ? (avg * 7 + s) / 8 : s; lastpop = end[head]; if (fr[head]) n48ev_done(&e, (uint64_t)fr[head]); head++; }
    for (int f = 0; f < F; f++) {
        step[f] = t - was; was = t;
        const int more = (int)rnd(2), nk = 7 + more;
        for (int k = 0; k < nk; k++) {
            const int part = k < 3 + more ? 0 : k < nk - 1 ? 1 : 2; if (k == 0 || k == 3 + more || k == nk - 1) t += cpu * (part == 0 ? 0.3 : part == 1 ? 0.5 : 0.2) * (0.95 + rnd(100) / 1000.0);
            POP(t); const int big = k == 2 + more || k == nk - 2; const double w = gpu * (part == 2 ? 0.07 : (part ? 0.46 : 0.47) * (big ? 0.4 : 0.6 / (part ? 2 : 2 + more))) * (0.97 + rnd(60) / 1000.0); if (free_ < t) free_ = t; free_ += w; end[tail] = free_; fr[tail] = 0; uint64_t n = 0;
            if (k == nk - 1) { n = n48ev_made(&e, (uint64_t)(t * 1e6), 100); fr[tail] = (int)n; }
            tail++; const double t0 = t;
            if (rule) { while (n && n48ev_early(&e, n)) { CK(head < tail, "waits, and nothing is queued"); if (head >= tail) return; t = end[head]; POP(t); } }
            else while (head < tail && tail - head >= 2 && (tail - head) * avg > 30) { t = end[head]; POP(t); }
            if (t > t0) waits++;
            CK(n48ev_steady(&e, (uint64_t)(t * 1e6)) || !e.made || t - (double)e.last / 1e6 >= 250, "not steady");
        }
        const int q = (int)(e.made - e.done); if (q > most) most = q; if (rule) CK(q <= 1, "%d frames queued", q);
    }
    const double all = t - step[0]; qsort(step + 100, F - 100, sizeof *step, cmp); O.med = step[100 + (F - 100) / 2]; O.p95 = step[100 + (F - 100) * 95 / 100]; O.rate = F * 1000.0 / all; O.most = most; O.waits = waits; O.over = 0; for (int i = 100; i < F; i++) O.over += step[i] > O.med * 1.2;
    printf("application %4.1f ms, GPU %4.1f ms, %s: step %5.1f usual, %5.1f at 95 %%, %4d of %d over 1.2 times | %5.1f frames/s | at most %d frames queued, %d waits\n", cpu, gpu, rule ? "one wait a frame " : "buffers x average", O.med, O.p95, O.over, F - 100, O.rate, O.most, O.waits);
}
int main(void) {
    n48ev e = { 0 }; CK(!n48ev_steady(&e, 5), "steady before the first frame"); const uint64_t a = n48ev_made(&e, 1000, 100), b = n48ev_made(&e, 2000, 100), c = n48ev_made(&e, 3000, 100), d = n48ev_made(&e, 4000, 100);
    CK(a == 1 && b == 2 && c == 3, "numbers"); CK(!n48ev_early(&e, a) && n48ev_early(&e, b) && n48ev_early(&e, c), "who waits"); CK(!n48ev_early(&e, 0), "no frame waits");
    n48ev_done(&e, b); CK(!n48ev_early(&e, c) && n48ev_early(&e, d), "after the second"); n48ev_done(&e, a); CK(e.done == b, "a late one takes the count back"); n48ev_done(&e, d); CK(!n48ev_early(&e, d), "a missing one is waited for");
    CK(n48ev_steady(&e, 3000) && n48ev_steady(&e, 4000 + N48EV_STALE - 1) && !n48ev_steady(&e, 4000 + N48EV_STALE), "steady");
    fly(13, 16.6, 0); CK(O.over > 100, "the old rule was expected to be uneven"); const double r = O.rate; fly(13, 16.6, 1); CK(O.over == 0 && O.p95 < O.med * 1.1 && O.rate > r * 0.99, "over water");
    fly(22, 14, 0); const double s = O.rate; fly(22, 14, 1); CK(O.rate > s * 0.97, "costs too much although the GPU is ahead"); fly(37, 8, 1); CK(O.waits == 0, "waits although the application is the slow one");
    fly(16, 16.6, 1); CK(O.over == 0, "level"); fly(5, 40, 1); CK(O.over == 0, "a slow GPU"); fly(30, 32, 0); const double u = O.rate; fly(30, 32, 1); CK(O.rate > u * 0.97, "a slow GPU and a slow application lose frames");
    // An instrument in its own window ends with the same pass. Only the largest window ends a frame, and a window made smaller counts again soon.
    n48ev w = { 0 }; CK(n48ev_made(&w, 1000, 2560u * 1080u) == 1 && !n48ev_made(&w, 2000, 640u * 480u) && n48ev_made(&w, 16000000, 2560u * 1080u) == 2 && !n48ev_made(&w, 17000000, 640u * 480u) && w.made == 2, "the small window counts");
    CK(n48ev_made(&w, 30000000, 2560u * 1440u) == 3 && !n48ev_made(&w, 31000000, 2560u * 1080u), "a larger one takes over"); CK(!n48ev_made(&w, 30000000 + N48EV_STALE - 1, 1280u * 720u) && n48ev_made(&w, 30000000 + N48EV_STALE, 1280u * 720u) == 4 && n48ev_made(&w, 30000000 + N48EV_STALE + 1, 1280u * 720u) == 5, "a window made smaller");
    n48ev v = { 0 }; CK(n48ev_made(&v, 1000, 640u * 480u) == 1 && n48ev_made(&v, 2000, 2560u * 1080u) == 2 && !n48ev_made(&v, 3000, 640u * 480u), "the small window comes first");
    printf(fails ? "test-even: %d FAILED\n" : "test-even: all passed\n", fails); return fails != 0;
}
