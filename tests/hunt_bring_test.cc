// A hunt-help invite that does not go out does not skip the helpers after it (bot_hunt_scan.h).
// The bring loop and this test both call huntBringStep and huntBringFull.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/hunt_bring_test.cc -o /tmp/hunt_bring_test && /tmp/hunt_bring_test

#include "bot_hunt_scan.h"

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
        return;
    }
    ++gFailed;
    std::cerr << "FAIL " << name << "\n";
}

// The bring loop: a miss continues, and both slots full stops the scan.
auto bring(const bool* sent, const int n) -> int
{
    std::uint32_t slot0 = 0;
    std::uint32_t slot1 = 0;
    int           took  = 0;
    if (sent == nullptr || n <= 0)
    {
        return 0;
    }
    for (int i = 0; i < n; ++i)
    {
        if (bots::huntBringFull(slot0, slot1))
        {
            break;
        }
        if (bots::huntBringStep(sent[i]) != bots::HuntBringStep::Take)
        {
            continue;
        }
        if (slot0 == 0)
        {
            slot0 = 1;
        }
        else if (slot1 == 0)
        {
            slot1 = 1;
        }
        ++took;
    }
    return took;
}

} // namespace

int main()
{
    using namespace bots;

    check(huntBringStep(false) == HuntBringStep::Skip, "a missed invite does not take this helper");
    check(huntBringStep(true) == HuntBringStep::Take, "a sent invite takes this helper");
    check(huntBringFull(1, 2) && !huntBringFull(0, 2) && !huntBringFull(1, 0) && !huntBringFull(0, 0),
          "both brought slots full stops the scan");

    const bool sent[] = { false, true, false, true };
    check(bring(sent, 4) == 2, "a miss does not skip the helpers after it");
    check(bring(nullptr, 3) == 0 && bring(sent, 0) == 0, "an empty scan invites nobody");

    const bool firstOnly[] = { true, false, false };
    check(bring(firstOnly, 3) == 1, "later misses are still looked at");

    const bool three[] = { true, true, true };
    check(bring(three, 3) == 2, "a third invite does not take a slot");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
