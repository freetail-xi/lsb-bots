// How far an aggressive neighbour reaches. r49_test.cc calls aggroBesideRefuses, which uses this.
// The server's range tests are strict (<), so the reach itself is what this file locks.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/aggro_reach_test.cc -o /tmp/aggro_reach_test && /tmp/aggro_reach_test

#include "bot_party_ready.h"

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
    using namespace bots::partyready;

    AggroFacts quiet;
    check(aggroReach(quiet) == 0.0f, "nothing to detect with: 0");

    AggroFacts sight;
    sight.sight  = 15.0f;
    sight.facing = true;
    check(aggroReach(sight) == 15.0f, "sight counts when the mob faces the target");
    sight.facing = false;
    check(aggroReach(sight) == 0.0f, "sight does not count when it faces away");

    AggroFacts hear;
    hear.sound  = 8.0f;
    hear.facing = false;
    check(aggroReach(hear) == 8.0f, "hearing does not need facing");

    AggroFacts ambush;
    ambush.ambush = true;
    check(aggroReach(ambush) == kAmbushRange && kAmbushRange == 3.0f, "ambush is 3 yalms");

    AggroFacts all;
    all.sight  = 15.0f;
    all.facing = true;
    all.sound  = 8.0f;
    all.ambush = true;
    check(aggroReach(all) == 15.0f, "the furthest sense wins");
    all.facing = false;
    check(aggroReach(all) == 8.0f, "facing away: hearing beats ambush");
    all.sound = 1.0f;
    check(aggroReach(all) == 3.0f, "a short hearing range: ambush wins");

    // A reach of 0 does not cover a mob standing on the target: the server test is strict (<).
    AggroFacts onIt = sight;
    onIt.facing     = false;
    onIt.away       = 0.0f;
    check(!(onIt.away < aggroReach(onIt)), "no sense reaches a mob at 0");
    onIt.sound = 8.0f;
    check(onIt.away < aggroReach(onIt), "hearing covers a mob at 0");
    onIt.away = 8.0f;
    check(!(onIt.away < aggroReach(onIt)), "exactly the sound range is not inside it");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
