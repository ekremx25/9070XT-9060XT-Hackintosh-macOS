//
//  n48log.h — the driver's own log ring.
//
//  Everything the bring-up code prints has gone through IOLog and been read
//  back with `log show`. That stopped working once the kext moved into the
//  boot kernel collection (OpenCore injection): the messages are simply not in
//  the unified log any more, at any level, while the driver is demonstrably
//  running (the IORegistry properties it publishes are all there). Worse, even
//  when it did work, `log show` drops kernel debug entries from the *previous*
//  boot, so a crash that took the machine down took its evidence with it.
//
//  So the driver keeps its own copy: a fixed circular buffer written by every
//  log macro, readable through the user client (`navi48test log`) with no
//  dependency on macOS logging at all. IOLog is still called, so nothing is
//  lost when the unified log does work.
//
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "../Navi48UserClientABI.h"   // NAVI48_LOG_BYTES, shared with navi48test

namespace amdgpu {

// Sized from the SHARED constant, because navi48test independently
// hardcoded the same figure to decide when to warn "AT CAPACITY" and the two could drift.
// 512 KiB was not enough: r96 and r97 both filled it mid-run and dropped their late-boot
// lines, so neither log could be claimed complete.
constexpr uint32_t kN48LogBytes = NAVI48_LOG_BYTES;

// Append one formatted line (a newline is added). Safe from any context that
// may take a spin lock — the interrupt handler's work-loop callback included.
void n48_logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// Copy out at most `max` bytes starting at `offset` into the ring's linear
// (oldest-first) view. Returns bytes copied; sets *total to the number of
// bytes currently held. Reading never disturbs the ring.
uint32_t n48_log_read(uint32_t offset, void *dst, uint32_t max, uint32_t *total);

// Drop everything. Used before a test so its output stands alone.
void n48_log_reset(void);

// (issue #27) While a timed SMU window runs, lines go to the ring only, not to IOLog: with the verbose boot (-v) every IOLog
// draws on the boot console and took tens of ms on a 2560x1440 screen, so the thermal sample's 100 ms window ran out
// (DP-THERMAL-WHY owns_why=1, left_us < 0) and the display clock was never raised. The ring (and so the RDNA4 Report) keeps every
// line. Nests; any thread may log meanwhile, its lines reach IOLog again once every window has closed.
void n48_log_quiet_enter(void);
void n48_log_quiet_leave(void);
struct N48LogQuiet { N48LogQuiet() { n48_log_quiet_enter(); } ~N48LogQuiet() { n48_log_quiet_leave(); } N48LogQuiet(const N48LogQuiet &) = delete; N48LogQuiet &operator=(const N48LogQuiet &) = delete; };

// True once the buffer filled and began DISCARDING new lines. Tracked since the
// log was written but never surfaced, so a truncated buffer read back as though
// it were complete.
bool n48_log_overflowed(void);

// Drop the first `upTo` bytes (clamped to what is held), shifting the rest down. Returns the
// bytes still held; reports the running totals of consumed and of dropped-while-full bytes.
uint32_t n48_log_consume(uint32_t upTo, uint64_t *consumedTotal, uint64_t *droppedTotal);

// 10 Dec 2026 (the "black box" of a main-display move trial): while the tap is on, every line is ALSO copied, with the uptime in ms in front,
// into a small side buffer that a recorder thread takes and writes to a file at once (dcn/navi48_mainmove.inc). Off: one load per line.
void n48_log_tap(bool on);
uint32_t n48_log_tap_take(void *dst, uint32_t max);   // copies and removes at most `max` bytes (whole buffer or nothing more); returns the bytes

} // namespace amdgpu
