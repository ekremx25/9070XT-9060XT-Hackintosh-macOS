// depth: the colour depth of the desktop on every display, 24-bit ARGB8888 or 30-bit ARGB2101010 (10 bits per colour), at the same
// size and refresh rate. The driver offers the 30-bit variant only where the monitor's EDID and the link carry 10 bits.
//   depth               list every display, its current mode and the depth variants of that mode (changes nothing)
//   depth 30 | 24       switch every display that offers it, kept across restarts; 24 also tells "auto" to leave the displays alone
//   depth try           30-bit until the next log-out only
//   depth auto          the login agent (com.navi48.depth): displays that offer 30-bit are switched to it, also after a mode change
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <IOKit/IOKitLib.h>
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#define APP CFSTR("com.navi48.depth")
#define KEEP24 CFSTR("Keep24")

static int bits(CGDisplayModeRef m) {
    // CGDisplayModeCopyPixelEncoding says 8-bit for both variants on macOS 26; the mode description has BitsPerSample.
    CFStringRef d = CFCopyDescription(m); int b = 0;
    if (d) { char buf[4096]; if (CFStringGetCString(d, buf, sizeof buf, kCFStringEncodingUTF8)) {
        if (strstr(buf, "BitsPerSample = 10;")) b = 30; else if (strstr(buf, "BitsPerSample = 8;")) b = 24; } CFRelease(d); }
    return b;
}
static bool same(CGDisplayModeRef a, CGDisplayModeRef b) {   // the same row, drawing size and rate; only the depth may differ
    return CGDisplayModeGetIODisplayModeID(a) == CGDisplayModeGetIODisplayModeID(b) && CGDisplayModeGetWidth(a) == CGDisplayModeGetWidth(b) &&
           CGDisplayModeGetHeight(a) == CGDisplayModeGetHeight(b) && CGDisplayModeGetPixelWidth(a) == CGDisplayModeGetPixelWidth(b) &&
           CGDisplayModeGetPixelHeight(a) == CGDisplayModeGetPixelHeight(b);
}
static void show(const char *tag, CGDisplayModeRef m) {
    printf("%s %zux%zu (pixels %zux%zu) %.2f Hz, mode id 0x%x, %d-bit\n", tag, CGDisplayModeGetWidth(m), CGDisplayModeGetHeight(m),
           CGDisplayModeGetPixelWidth(m), CGDisplayModeGetPixelHeight(m), CGDisplayModeGetRefreshRate(m), CGDisplayModeGetIODisplayModeID(m), bits(m));
}
// The variant of the display's current mode with `want` bits, retained; NULL = none. *now = the current depth (0 = no mode).
static CGDisplayModeRef variant(CGDirectDisplayID d, int want, int *now, bool print) {
    CGDisplayModeRef cur = CGDisplayCopyDisplayMode(d), pick = NULL; *now = 0;
    if (!cur) return NULL;
    *now = bits(cur);
    if (print) show("  now:    ", cur);
    CFArrayRef all = CGDisplayCopyAllDisplayModes(d, (__bridge CFDictionaryRef)@{ (__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes: @YES });
    for (CFIndex i = 0; all && i < CFArrayGetCount(all); i++) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(all, i);
        if (!same(m, cur)) continue;
        if (print) show("  variant:", m);
        if (!pick && want && bits(m) == want) pick = CGDisplayModeRetain(m);
    }
    if (all) CFRelease(all);
    CGDisplayModeRelease(cur);
    return pick;
}
static bool apply(CGDirectDisplayID d, CGDisplayModeRef m, int want, CGConfigureOption how) {
    CGDisplayConfigRef cfg = NULL; CGError e = CGBeginDisplayConfiguration(&cfg);
    if (!e) { e = CGConfigureDisplayWithDisplayMode(cfg, d, m, NULL); if (!e) e = CGCompleteDisplayConfiguration(cfg, how); else CGCancelDisplayConfiguration(cfg); }
    int now = 0; CGDisplayModeRef v = variant(d, 0, &now, false); if (v) CGDisplayModeRelease(v);
    printf("display %u (%04x:%04x): %d-bit %s (CGError %d, now %d-bit)\n", d, CGDisplayVendorNumber(d), CGDisplayModelNumber(d), want,
           !e && now == want ? "on" : "FAILED", e, now);
    return !e && now == want;
}
static uint32_t displays(CGDirectDisplayID *d) { uint32_t n = 0; return CGGetOnlineDisplayList(8, d, &n) ? 0 : n; }

// ---- auto -------------------------------------------------------------------------------------------------------------------------------
// RDNA4FB says whether the 10-bit desktop is on for this card (off: NVRAM rdna4-10bit=0, and RX 9060 XT by default).
static bool gate(void) {
    io_service_t s = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("RDNA4FB")); if (!s) return false;
    CFTypeRef v = IORegistryEntryCreateCFProperty(s, CFSTR("RDNA4,10BitGate"), NULL, 0); IOObjectRelease(s);
    const bool on = v && CFGetTypeID(v) == CFStringGetTypeID() && CFStringHasPrefix(v, CFSTR("on"));
    if (v) CFRelease(v);
    return on;
}
static bool keep24(void) { CFPreferencesAppSynchronize(APP); return CFPreferencesGetAppBooleanValue(KEEP24, APP, NULL); }
static NSMutableDictionary<NSString *, NSNumber *> *failed; static int switches; static dispatch_source_t timer;
static void later(int seconds) { dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC), DISPATCH_TIME_FOREVER, NSEC_PER_SEC / 10); }
static void pass(void) {
    if (keep24() || switches >= 40) return;   // 40: never fight with whatever keeps putting 24-bit back
    CGDirectDisplayID d[8]; const uint32_t n = displays(d); bool again = n == 0, asleep = false;
    for (uint32_t k = 0; k < n; k++) {
        if (CGDisplayIsAsleep(d[k])) { asleep = true; continue; }
        int now = 0; CGDisplayModeRef m = variant(d[k], 30, &now, false);
        if (m && now == 24) {
            NSString *key = [NSString stringWithFormat:@"%x:%x:%x:%x", CGDisplayVendorNumber(d[k]), CGDisplayModelNumber(d[k]), CGDisplaySerialNumber(d[k]), CGDisplayModeGetIODisplayModeID(m)];
            if (failed[key].intValue < 5) { switches++; if (!apply(d[k], m, 30, kCGConfigurePermanently)) { failed[key] = @(failed[key].intValue + 1); again = true; } }
        }
        if (m) CGDisplayModeRelease(m);
    }
    if (again || asleep) later(again ? 3 : 20);
}
static void changed(CGDirectDisplayID d, CGDisplayChangeSummaryFlags f, void *x) {
    (void)d; (void)x;
    if (!(f & kCGDisplayBeginConfigurationFlag) && (f & (kCGDisplaySetModeFlag | kCGDisplayAddFlag | kCGDisplayEnabledFlag))) later(1);
}
static int automatic(void) {
    if (!gate()) { printf("depth auto: the 10-bit desktop is off for this card, nothing done\n"); return 0; }
    failed = [NSMutableDictionary dictionary];
    timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(timer, ^{ pass(); fflush(stdout); });
    later(0);    // at once: only the depth of the frames changes (same mode, same link). A mode macOS sets later comes through changed()
    dispatch_resume(timer);
    CGDisplayRegisterReconfigurationCallback(changed, NULL);
    CFRunLoopRun();
    return 0;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        const char *a = argc > 1 ? argv[1] : "";
        if (!strcmp(a, "auto")) return automatic();
        const bool try30 = !strcmp(a, "try"); const int want = try30 ? 30 : atoi(a);
        if (*a && want != 30 && want != 24) { fprintf(stderr, "usage: depth [30 | 24 | try | auto]\n"); return 64; }
        if (want && !try30) { CFPreferencesSetAppValue(KEEP24, want == 24 ? kCFBooleanTrue : NULL, APP); CFPreferencesAppSynchronize(APP); }
        CGDirectDisplayID d[8]; const uint32_t n = displays(d); int rc = n ? 0 : 1;
        for (uint32_t k = 0; k < n; k++) {
            printf("display %u (%04x:%04x)%s\n", d[k], CGDisplayVendorNumber(d[k]), CGDisplayModelNumber(d[k]), CGDisplayIsMain(d[k]) ? ", main" : "");
            int now = 0; CGDisplayModeRef m = variant(d[k], want, &now, true);
            if (want && now != want) {
                if (!m) printf("  no %d-bit variant: left as it is\n", want);
                else if (!apply(d[k], m, want, try30 ? kCGConfigureForSession : kCGConfigurePermanently)) rc = 3;
            }
            if (m) CGDisplayModeRelease(m);
        }
        return rc;
    }
}
