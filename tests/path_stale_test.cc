// How long a queued far search may sit. path_share_test.cc drives the slice; this locks the stale formula.
// noteHead and dropStale are private on FarSlice. They run when a bot asks.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/path_stale_test.cc -o /tmp/path_stale_test && /tmp/path_stale_test

#include "bot_path_share.h"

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

} // namespace

int main()
{
    using namespace bots::pathshare;

    // Always more than the starve wait and more than two think intervals, whatever the floor says.
    FarCaps caps;
    check(farStaleMs(caps) == 6000, "the defaults: starve 5 s plus 1 s beats the 3 s floor");

    caps.staleMs = 20000;
    caps.starveMs = 1000;
    caps.thinkMs  = 100;
    check(farStaleMs(caps) == 20000, "a high floor wins");

    caps.staleMs  = 0;
    caps.starveMs = 0;
    caps.thinkMs  = 10000;
    check(farStaleMs(caps) == 21000, "two think intervals plus 1 s");

    caps.thinkMs  = 100;
    caps.starveMs = 8000;
    caps.staleMs  = 1000;
    check(farStaleMs(caps) == 9000, "the starve wait plus 1 s");

    caps.staleMs  = 0;
    caps.starveMs = 0;
    caps.thinkMs  = 0;
    check(farStaleMs(caps) == kStaleOverMs && kStaleOverMs == 1000, "all zero: the 1 s margin remains");

    caps.staleMs = -1;
    check(farStaleMs(caps) == 1000, "a negative floor does not shrink the margin");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
