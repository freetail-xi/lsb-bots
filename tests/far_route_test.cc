// FAR_ROUTE_FIX: which of two lines to the same zone is the other floor.
// bestDy comes from closestFloorDy (the siblings the caller would still take), not a hand-built min.
// Coordinates are the zone.yaml origins and the home-point / landing positions, not rounded stand-ins.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/far_route_test.cc -o /tmp/far_route_test && /tmp/far_route_test

#include "bot_party_local.h"

#include <cmath>
#include <iostream>
#include <span>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    if (ok)
    {
        ++gPassed;
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots::partylocal;

// northern_san_doria/zone.yaml
constexpr float kZ6f2Y = 1.663f;  // street gate, to west_ronfaure
constexpr float kZ6f8Y = -9.433f; // lower gate, to west_ronfaure

// bot_route.cpp home points in zone 231
constexpr float kHp1Y = 4.0f;  // index 3, Home Point #1
constexpr float kHp4Y = 12.0f; // index 98, Home Point #4

// west_ronfaure/zone.yaml landings into northern_san_doria
constexpr float kUpperLandY = 4.640f;  // z2s2
constexpr float kLowerLandY = -5.741f; // z2sa

// The real helper: closestFloorDy skips lines the caller would already refuse, then fartherFloorLine.
auto dropped(const bool fixOn, const float lineY, const float standY, const std::span<const FloorSibling> lines) -> bool
{
    return fartherFloorLine(fixOn, lineY, standY, closestFloorDy(lines, standY), kSameFloorGap);
}

void gates(const float standY, const bool dropLower, const bool dropStreet, const std::string& name)
{
    const FloorSibling lines[] = {
        { kZ6f2Y, true },
        { kZ6f8Y, true },
    };
    check(dropped(true, kZ6f8Y, standY, lines) == dropLower, name + " lower gate");
    check(dropped(true, kZ6f2Y, standY, lines) == dropStreet, name + " street gate");
}

} // namespace

int main()
{
    check(kSameFloorGap == 8.0f, "floor gap is 8, the stand's mesh gap");
    check(kNorthernSanDoria == 231, "Northern San d'Oria is zone 231");

    gates(kHp1Y, true, false, "Home Point #1 y 4");
    gates(kHp4Y, true, false, "Home Point #4 y 12");
    gates(kUpperLandY, true, false, "street landing y 4.6");
    // 3.7 yalms between the two heights of offset: both gates stay.
    gates(kLowerLandY, false, false, "lower landing y -5.7");

    const FloorSibling both[] = {
        { kZ6f2Y, true },
        { kZ6f8Y, true },
    };
    check(!dropped(false, kZ6f8Y, kHp1Y, both), "switch off keeps the lower gate");
    check(!dropped(false, kZ6f2Y, kHp1Y, both), "switch off keeps the street gate");

    const FloorSibling sole[] = {
        { kZ6f8Y, true },
    };
    check(!dropped(true, kZ6f8Y, kHp1Y, sole), "a sole line is never dropped");
    check(closestFloorDy(std::span<const FloorSibling>{}, kHp1Y) < 0.0f, "no sibling has no dy");
    check(!dropped(true, kZ6f8Y, kHp1Y, std::span<const FloorSibling>{}), "no sibling keeps the line");

    // Home Point #1: the street gate is the closer floor. Once it is blocked it must not count,
    // or the lower gate is dropped and Northern San d'Oria has no line to West Ronfaure.
    const FloorSibling blockedCloser[] = {
        { kZ6f2Y, false },
        { kZ6f8Y, true },
    };
    check(closestFloorDy(blockedCloser, kHp1Y) == std::fabs(kZ6f8Y - kHp1Y), "blocked closer line is not a sibling");
    check(!dropped(true, kZ6f8Y, kHp1Y, blockedCloser), "blocked closer line keeps the other gate");

    // Equal to the gap is still the same floor. Only strictly past it drops.
    const FloorSibling exact[] = {
        { kHp1Y, true },
        { kHp1Y + kSameFloorGap, true },
    };
    const FloorSibling past[] = {
        { kHp1Y, true },
        { kHp1Y + kSameFloorGap + 0.1f, true },
    };
    check(!dropped(true, kHp1Y + kSameFloorGap, kHp1Y, exact), "exactly the gap stays");
    check(dropped(true, kHp1Y + kSameFloorGap + 0.1f, kHp1Y, past), "past the gap drops");

    // South Gustaberg z2z4 (y -6.763, lowland into North Gustaberg) and z2z6 (y 33.268, the terrace line).
    // A walker at y 0 is closer to z2z4, so the predicate would drop the terrace road. Callers do not apply it
    // outside Northern San d'Oria; this locks the reason.
    constexpr float kZ2z4Y = -6.763f;
    constexpr float kZ2z6Y = 33.268f;
    const FloorSibling gustaberg[] = {
        { kZ2z4Y, true },
        { kZ2z6Y, true },
    };
    check(dropped(true, kZ2z6Y, 0.0f, gustaberg), "predicate would drop South Gustaberg's terrace line");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    if (gFailed != 0)
    {
        return 1;
    }
    return 0;
}
