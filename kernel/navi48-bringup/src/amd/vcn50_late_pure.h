#pragma once
#include <stdint.h>
// d15 (S3 wake, wake13.txt): the late answer of the ONE PowerUpVcn a VCN50 window sent. Pure (tests/vcn_late_answer_test.cpp).
//
// Evidence (wake13.txt, RX 9070 XT, DP AUX0 1080p165 + AUX2 4K160 DSC, navi48-vcnrt=2):
//   before the sleep: 64 SMU answers (PPSMC and DAL mailboxes), every one in 1..2.2 ms; PowerUpVcn answered in 2.1 ms.
//   after the wake:   a DAL SetHardMinByFreq (msg 0x9, 0x602d0) that changed no clock took 1 639 167 us, and PowerUpVcn got
//                     no answer in its 1 s bound. PMFW was BUSY for seconds after the wake, it had not lost the message.
// What the driver did then: the window took the PowerUpVcn for unanswered, the emergency close found the response register still
// zero (no new message may be written while it is) and could not send PowerDownVcn; the close was "NOT proven" and the display
// side stayed excluded for the boot. The desktop froze around it.
// d15: before giving up, the emergency close WAITS FOR THE ANSWER of that same message (reads only: the message register must
// still name it, the response register is polled; nothing is written, nothing is sent again). An OK answer means the firmware
// finished the power-up: the mailbox is idle, the ordinary PowerDownVcn follows and the close can be proven, so the display side
// is given back. Any other outcome keeps every exclusion exactly as before.
namespace n48v50late {
enum class Late : uint32_t { NotPending = 0, AnsweredOk = 1, AnsweredError = 2, Silent = 3, Foreign = 4 };
constexpr uint32_t kPowerUpVcn = 0x2au, kRespOk = 1u;
constexpr uint32_t kBudgetMs = 10000u, kStepMs = 10u, kWatchEveryMs = 1000u;
// At the start: is the window's PowerUpVcn still waiting for its answer? (message register names it, response register zero)
constexpr bool pending(uint32_t msgNow, uint32_t respNow) { return msgNow == kPowerUpVcn && respNow == 0u; }
// After the wait.
constexpr Late classify(bool wasPending, uint32_t msgNow, uint32_t respNow) {
    return !wasPending ? Late::NotPending
         : msgNow != kPowerUpVcn ? Late::Foreign          // somebody else wrote the mailbox: nothing can be concluded
         : respNow == 0u || respNow == 0xffffffffu ? Late::Silent
         : respNow == kRespOk ? Late::AnsweredOk : Late::AnsweredError;
}
// Only a proven OK answer frees the mailbox for the ordinary power-down. An error answer also ends the transaction, but the
// power state it leaves is not known here: the old rule (exclusion kept) stays for it.
constexpr bool mayPowerDown(Late l) { return l == Late::AnsweredOk; }
constexpr bool stopWaiting(uint32_t msgNow, uint32_t respNow) { return msgNow != kPowerUpVcn || respNow != 0u; }
constexpr const char *name(Late l) {
    return l == Late::NotPending ? "not pending" : l == Late::AnsweredOk ? "answered OK" : l == Late::AnsweredError ? "answered with an error"
         : l == Late::Silent ? "still unanswered" : "overwritten by another sender";
}
}  // namespace n48v50late
