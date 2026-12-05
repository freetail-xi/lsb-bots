// S415 R28 Part B: camp walk failures per party leader and the head-out line once per head-out (bot_camp_reach.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camp_reach_test.cc -o /tmp/camp_reach_test && /tmp/camp_reach_test

#include "bot_camp_reach.h"

#include <cstdint>
#include <iostream>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots::campreach;

constexpr std::int64_t  kMin     = 60'000;
constexpr std::uint16_t kGiddeus = 145;
constexpr std::uint16_t kValkurm = 103;

} // namespace

int main()
{
    const std::int64_t t0 = 1'000'000;
    {
        Memo m;
        check(avoidLeft(m, kGiddeus, t0) == 0, "nothing noted: not avoided");
        check(noteFail(m, kGiddeus, true, t0), "Selbina -> Giddeus over the hop cap: avoided at once");
        check(avoidLeft(m, kGiddeus, t0 + kMin) == kAvoidMs - kMin, "avoided for 30 min");
        check(avoidLeft(m, kGiddeus, t0 + kAvoidMs) == 0, "the avoid runs out after 30 min");
        check(avoidLeft(m, kValkurm, t0) == 0, "another zone is not avoided");
    }
    {
        Memo m;
        check(!noteFail(m, kGiddeus, false, t0) && failsOf(m, kGiddeus) == 1, "first 'stopped heading out': counted, same camp may be tried again");
        check(avoidLeft(m, kGiddeus, t0 + kMin) == 0, "one failure: not avoided");
        check(noteFail(m, kGiddeus, false, t0 + 10 * kMin), "second failure for the same camp: avoided (another camp next)");
        check(failsOf(m, kGiddeus) == 0 && avoidLeft(m, kGiddeus, t0 + 11 * kMin) > 0, "the count resets once avoided");
        check(!noteFail(m, kGiddeus, true, t0 + 12 * kMin), "a failure while avoided is not a new avoid");
    }
    {
        Memo m;
        noteFail(m, kGiddeus, false, t0);
        check(!noteFail(m, kGiddeus, false, t0 + 31 * kMin) && failsOf(m, kGiddeus) == 1, "a failure 31 min after the last starts over");
        noteArrived(m, kGiddeus, t0 + 32 * kMin);
        check(failsOf(m, kGiddeus) == 0 && m.zones.empty(), "arriving forgets the failures");
        noteFail(m, kValkurm, true, t0);
        noteArrived(m, kValkurm, t0 + kMin);
        check(avoidLeft(m, kValkurm, t0 + kMin) > 0, "arriving does not lift an avoid already running");
        prune(m, t0 + kAvoidMs + kAvoidMs + 1);
        check(m.zones.empty(), "prune drops rows with nothing left");
    }
    {
        HeadSaid said;
        check(headLineDue(said, kGiddeus, t0), "first head-out to Giddeus: said");
        check(!headLineDue(said, kGiddeus, t0 + kMin), "a minute later, same camp (failed route retried): quiet");
        check(!headLineDue(said, kGiddeus, t0 + 20 * kMin), "20 min later, same camp: quiet");
        check(headLineDue(said, kValkurm, t0 + 21 * kMin), "another camp: said");
        check(headLineDue(said, kGiddeus, t0 + 22 * kMin), "back to Giddeus after another camp: said");
        check(headLineDue(said, kGiddeus, t0 + 22 * kMin + kAvoidMs), "30 min on: said again");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
