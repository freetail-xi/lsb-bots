// FAST_WALK: the 2x route-walk factor and its 255 cap. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/fastwalk_test.cc -o /tmp/fastwalk_test && /tmp/fastwalk_test

#include "bot_move_rules.h"

#include <cstdint>
#include <iostream>
#include <string>

namespace
{

int failures = 0;

auto check(const bool ok, const std::string& line) -> void
{
    if (!ok)
    {
        std::cerr << "FAIL " << line << "\n";
        ++failures;
    }
}

} // namespace

int main()
{
    using bots::moverules::fastWalkFactor;
    using bots::moverules::kFastWalkScale;
    using bots::moverules::withFactor;

    // on, routeWalk, realInZone, mounted, fighting
    check(fastWalkFactor(true, true, false, false, false) == kFastWalkScale, "all hold: fast");
    check(kFastWalkScale == 2.0f, "factor is 2x");
    check(fastWalkFactor(false, true, false, false, false) == 1.0f, "switch off: 1x");
    check(fastWalkFactor(true, false, false, false, false) == 1.0f, "not a route walk: 1x");
    check(fastWalkFactor(true, true, true, false, false) == 1.0f, "real player in zone: 1x");
    check(fastWalkFactor(true, true, false, true, false) == 1.0f, "mounted: 1x");
    check(fastWalkFactor(true, true, false, false, true) == 1.0f, "fighting: 1x");
    check(fastWalkFactor(false, false, true, true, true) == 1.0f, "nothing holds: 1x");

    // The factor applies on top of the already-scaled speed, capped at 255.
    check(withFactor(100, 1.0f) == 100, "1x keeps the speed exactly");
    check(withFactor(100, kFastWalkScale) == 200, "2x of 100");
    check(withFactor(200, kFastWalkScale) == 255, "capped at 255");
    check(withFactor(255, 1.0f) == 255, "255 at 1x");
    check(withFactor(0, kFastWalkScale) == 0, "0 stays 0");

    if (failures != 0)
    {
        return 1;
    }
    std::cout << "fastwalk_test OK\n";
    return 0;
}
