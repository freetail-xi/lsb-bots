// HOMEPOINT_FIX: which via points and saved login spots count as cut off. The rows are the bots logged in 41.5.96's first hour,
// with the search ends worked out on the public navmeshes. This tests the rule, not Detour.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/homepoint_test.cc -o /tmp/homepoint_test && /tmp/homepoint_test

#include "bot_stall.h"

#include <iostream>
#include <string>

namespace
{

int failures = 0;

void check(const bool ok, const std::string& line)
{
    if (!ok)
    {
        std::cerr << "FAIL " << line << "\n";
        ++failures;
    }
}

struct Row
{
    const char* who;
    float       viaToEnd; // search from the spot toward the walk's target: how far it gets
    float       gap;      // nearest end of the paths from the crystals
};

constexpr Row kCut[] = {
    { "Peggy, Lower Jeuno", 1.3f, 1.6f },
    { "Normont, Lower Jeuno", 7.3f, 1.8f },
    { "Normont again, Lower Jeuno", 9.5f, 2.5f },
    { "Belhi, Lower Jeuno", 7.4f, 2.5f },
    { "Jijikaka, Lower Jeuno", 7.6f, 2.1f },
    { "Kogukogu and Tiyotiyo, Upper Jeuno", 4.1f, 2.1f },
    { "Dunus, Upper Jeuno", 2.6f, 1.8f },
    { "Lowell, Southern San d'Oria", 0.9f, 1.6f },
    { "Marille, Southern San d'Oria", 6.2f, 12.8f },
    { "Chokuwochukowu, Windurst Woods", 0.0f, 10.2f },
};

} // namespace

int main()
{
    using namespace bots;
    for (const auto& row : kCut)
    {
        check(viaCutOff(true, true, row.viaToEnd), std::string(row.who) + ": not a via");
        check(loginSpotMoves(false, row.gap), std::string(row.who) + ": moved at login");
        check(!loginSpotMoves(true, row.gap), std::string(row.who) + ": left alone when a crystal can be reached");
    }
    check(viaCutOff(false, false, 0.0f), "no path from the via: dropped");
    check(!viaCutOff(true, false, 3.0f), "a whole path from the via, however short: kept");
    check(!viaCutOff(true, true, 90.0f), "a far goal the search cannot finish: kept");
    check(!loginSpotMoves(false, -1.0f), "no crystal path at all: stays");
    check(!loginSpotMoves(false, 0.5f), "on the floor, a one-way drop below: stays");
    check(!loginSpotMoves(false, 45.0f), "another part of the city: stays");
    // V1: a dropped via keeps its place; a leader's steps do not plan it again, a new goal does.
    check(viaReplans(0.0f, 0.0f, 0.0f), "no via yet: planned");
    check(!viaReplans(3.0f, 10.5f, 11.7f), "a dropped via, the goal crept 3 yalms: not searched again");
    check(viaReplans(9.0f, 10.5f, 11.7f), "a new goal: planned");
    // L1: an end that does not lead back to its crystal is a pit.
    check(loginSpotPick({ { 1.8f, false }, { 12.0f, true } }) == 1, "the pit beside the spot is passed over for the next crystal's end");
    check(loginSpotPick({ { 1.8f, false }, { 45.0f, true } }) == -1, "only a pit and a far part of the city: stays");
    check(loginSpotPick({ { 12.0f, true }, { 1.8f, true } }) == 1, "two good ends: the nearer");
    check(loginSpotPick({}) == -1, "no end: stays");
    if (failures != 0)
    {
        return 1;
    }
    std::cout << "homepoint ok\n";
    return 0;
}
