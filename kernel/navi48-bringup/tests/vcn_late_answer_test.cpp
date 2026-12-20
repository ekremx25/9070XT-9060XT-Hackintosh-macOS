// d15 (S3 wake, wake13.txt): the late answer of the window's PowerUpVcn (src/amd/vcn50_late_pure.h) and its glue (argv[1] = src).
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include "../src/amd/vcn50_late_pure.h"
using namespace n48v50late;
static int checks = 0, bad = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static std::string slurp(const std::string &p) { std::ifstream f(p); std::stringstream b; b << f.rdbuf(); return b.str(); }
static size_t at(const std::string &s, const char *n, size_t from = 0) { return s.find(n, from); }
int main(int argc, char **argv) {
    // 1. pending: only our own PowerUpVcn with no answer yet
    CHECK(pending(0x2au, 0u));
    CHECK(!pending(0x2au, 1u));          // already answered
    CHECK(!pending(0x2bu, 0u));          // PowerDownVcn: not the power-up this waits for
    CHECK(!pending(0x19u, 0u));          // a hint message
    // 2. outcomes (wake13: the answer had not come at 1 s)
    CHECK(classify(false, 0x2au, 1u) == Late::NotPending);
    CHECK(classify(true, 0x2au, 1u) == Late::AnsweredOk);
    CHECK(classify(true, 0x2au, 0xfeu) == Late::AnsweredError);    // a firmware refusal: power state unknown
    CHECK(classify(true, 0x2au, 0u) == Late::Silent);
    CHECK(classify(true, 0x2au, 0xffffffffu) == Late::Silent);     // MMIO not readable is not an answer
    CHECK(classify(true, 0x24u, 1u) == Late::Foreign);             // the message register changed: nothing concluded
    // 3. only a proven OK answer frees the mailbox for the ordinary power-down; the rest keep the old exclusions
    CHECK(mayPowerDown(Late::AnsweredOk));
    CHECK(!mayPowerDown(Late::AnsweredError) && !mayPowerDown(Late::Silent) && !mayPowerDown(Late::Foreign) && !mayPowerDown(Late::NotPending));
    // 4. the wait stops at the first answer or at another sender; never sends
    CHECK(!stopWaiting(0x2au, 0u) && stopWaiting(0x2au, 1u) && stopWaiting(0x2bu, 0u));
    CHECK(kBudgetMs >= 6000u && kBudgetMs <= 15000u && kStepMs >= 1u && kBudgetMs % kWatchEveryMs == 0u);
    for (uint32_t r = 0; r < 4; ++r) CHECK(name(Late(r))[0] != '\0');
    if (argc > 1) {
        const std::string src = argv[1];
        const std::string smu = slurp(src + "/amd/vcn50_smu.inc"), rt = slurp(src + "/amd/vcn50_runtime.inc"), dal = slurp(src + "/amd/smu_dal.cpp"),
                          dcn = slurp(src + "/amd/vcn50_dcn.inc"), h = slurp(src + "/amd/vcn50.h");
        // the wait reads only: no register write and no send inside it
        const size_t f = at(smu, "n48v50late::Late vcn50AwaitPendingAnswer("), fe = at(smu, "\n}\n", f);
        CHECK(f != std::string::npos && fe != std::string::npos);
        const std::string body = smu.substr(f, fe - f);
        CHECK(body.find("WREG32") == std::string::npos && body.find("send(") == std::string::npos && body.find("smu_note_traffic") == std::string::npos);
        CHECK(body.find("n48v50late::pending(msgSeen,answer)") != std::string::npos);
        CHECK(body.find("C2PMSG_66") != std::string::npos && body.find("C2PMSG_90") != std::string::npos);
        // the emergency close waits for the answer BEFORE it tries the power-down, and only logs: the decision stays vcn50Power's
        const size_t w = at(rt, "amdgpu::vcn50AwaitPendingAnswer("), pd = at(rt, "amdgpu::vcn50Power(*context->dev,false,down)");
        CHECK(w != std::string::npos && pd != std::string::npos && w < pd);
        CHECK(rt.find("Even a restored emergency keeps the QUARANTINE") != std::string::npos);   // health stays sticky
        // diagnostics: the watch before the power message after a wake, on no answer, and on a slow DAL answer
        CHECK(smu.find("vcn50PstateWatch(\"vcn-up-wake\"") < smu.find("if(ok)ok=send(msg,0u,lateWake?end:deadlineFor(1000000u))"));
        CHECK(smu.find("vcn50PstateWatch(\"vcn-up-unanswered\"") != std::string::npos);
        CHECK(dal.find("if (o->us > 100000u) n48dcn::vcn50PstateWatch(\"dal-slow\"") != std::string::npos);
        CHECK(dcn.find("void vcn50PstateWatch(const char*tag,uint64_t arg){pstateWatch(tag,arg);}") != std::string::npos);
        CHECK(h.find("#include \"vcn50_late_pure.h\"") != std::string::npos);
    }
    std::printf("vcn_late_answer_test: %d checks, %d failed\n", checks, bad);
    return bad ? 1 : 0;
}
