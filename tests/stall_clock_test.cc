// The no-progress clock must not survive a new leg that starts again at hop 0.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/stall_clock_test.cc -o /tmp/stall_clock_test && /tmp/stall_clock_test

#include "bot_stall.h"

#include <iostream>
#include <string>

namespace
{

int failed = 0;
int cases  = 0;

void check(const bool ok, const std::string& what)
{
    ++cases;
    if (!ok)
    {
        ++failed;
        std::cerr << "FAIL " << what << "\n";
    }
}

} // namespace

int main()
{
    using namespace bots;

    // Delent: the dropped plan had already reached 60s on hop 0. The new plan's first hop is also 0.
    check(stallClockHolds(true, 0, 0, 0, 0), "same hop and leg keeps the clock");
    check(stallDue(true, false, 60, 60), "60s on that leg is due");
    check(stallDue(true, false, 62, 60), "62s on that leg is due");
    check(!stallClockHolds(true, 0, 0, 0, 1), "a new leg at hop 0 drops the old start");
    check(!stallDue(stallClockHolds(true, 0, 0, 0, 1), false, 62, 60), "62s after the leg change is not due");
    check(!stallClockHolds(false, 0, 1, 0, 1), "a cleared clock does not hold");
    check(!stallDue(false, false, 62, 60), "an unarmed clock is not due");

    // A fresh leg has to stand for the whole window. 32s is guardWalk's give-up, not this clock.
    check(stallClockHolds(true, 0, 1, 0, 1), "the new leg's own clock holds");
    check(!stallDue(true, false, 32, 60), "32s on the new leg is not the 60s clock");
    check(stallDue(true, false, 60, 60), "60s on the new leg is due");

    // Advancing the hop index already dropped the clock. The leg covers the case where the index does not change.
    check(!stallClockHolds(true, 0, 1, 1, 1), "the next hop does not keep hop 0's clock");
    check(!stallDue(stallClockHolds(true, 0, 1, 1, 1), false, 90, 60), "a long stall on the old hop is not due on the next");

    check(!stallClockHolds(true, 3, 4, 3, 5), "a fallback bumps the leg even from a later hop");
    check(stallClockHolds(true, 3, 5, 3, 5), "the same later hop of the new leg holds");

    // The leg bump drops the old clock. It does not by itself stop the search from installing
    // the hop that just failed at index 0. The hold does, and only for that kind.
    check(!stallClockHolds(true, 0, 0, 0, 1), "a give-up's leg bump is a new clock");
    check(offerMenuService(MenuService::Chocobo, false, false), "neither hold offers the chocobo");
    check(offerMenuService(MenuService::Outpost, false, false), "neither hold offers the outpost");
    check(!offerMenuService(MenuService::Chocobo, true, false), "a held chocobo is not hop 0 again");
    check(offerMenuService(MenuService::Outpost, true, false), "a chocobo hold still offers the outpost");
    check(!offerMenuService(MenuService::Outpost, false, true), "a held outpost is not hop 0 again");
    check(offerMenuService(MenuService::Chocobo, false, true), "an outpost hold still offers the chocobo");
    check(!offerMenuService(MenuService::Chocobo, true, true), "both holds hide the chocobo");
    check(!offerMenuService(MenuService::Outpost, true, true), "both holds hide the outpost");

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "stall clock ok (" << cases << " cases)\n";
    return 0;
}
