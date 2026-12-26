// SAND1_FARM_FIX: an unplaced region dropper is promoted once it has a point; the no-source wait is capped.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/farm_unplaced_test.cc -o /tmp/farm_unplaced_test && /tmp/farm_unplaced_test

#include "bot_farm_unplaced.h"

#include <chrono>
#include <iostream>
#include <set>
#include <string>
#include <vector>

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

namespace fu = bots::farmunplaced;

auto main() -> int
{
    using namespace std::chrono_literals;
    const fu::TimePoint t0 = fu::TimePoint{} + 5h;

    // King Ranperre's Tomb Ding Bats (1112 scales) and one unrelated region mob (640).
    fu::Unplaced book;
    fu::keep(book, 1112, 17555457);
    fu::keep(book, 1112, 17555458);
    fu::keep(book, 640, 999);
    std::set<std::uint32_t>    placed;
    std::vector<std::uint32_t> added;
    int                        looks = 0;
    auto place = [&](const std::uint32_t id) { ++looks; return placed.contains(id); };
    auto add   = [&](const std::uint32_t id) { added.push_back(id); };

    check(fu::knows(book, 1112) && !fu::knows(book, 4), "a kept item is known, another is not");
    check(fu::promote(book, 1112, t0, place, add) == 0, "no bat spawned yet: nothing to farm");
    check(looks == 2, "only the requested item's mobs are looked at");

    placed.insert(17555458);
    placed.insert(999);
    check(fu::promote(book, 1112, t0 + 10s, place, add) == 0 && looks == 2, "looked again inside 30 s: skipped");
    check(fu::promote(book, 1112, t0 + 30s, place, add) == 1, "after 30 s the spawned bat becomes a 1112 source");
    check(added.size() == 1 && added[0] == 17555458, "the spawned bat was added");
    check(book.byItem[1112].size() == 1, "it leaves the unplaced list");
    check(book.byItem[640].size() == 1, "another item's mob is not touched by a 1112 look");

    check(!fu::waitCapped(fu::TimePoint{}, t0), "not waiting: never capped");
    check(!fu::waitCapped(t0, t0 + 39min), "39 min: still waiting (a bat-free day is 28.8 min)");
    check(fu::waitCapped(t0, t0 + 40min), "40 min: capped");
    check(std::string(fu::stopWhy(true)) == "no source up", "droppers known, none up");
    check(std::string(fu::stopWhy(false)) == "no source known", "no dropper known");

    // Second capped stop for the same item and bot parks it 6 h; another item starts over; logout forgets.
    fu::ParkBook park;
    check(fu::noteStop(park, 7, 1112, t0) == fu::TimePoint{}, "first stop: no park");
    check(!fu::parked(park, 7, 1112, t0), "not parked after one stop");
    check(fu::noteStop(park, 7, 1112, t0 + 1h) == t0 + 7h, "second stop: parked 6 h");
    check(fu::parked(park, 7, 1112, t0 + 6h), "parked inside the 6 h");
    check(!fu::parked(park, 7, 1112, t0 + 7h), "free after 6 h");
    check(!fu::parked(park, 7, 640, t0 + 2h), "another item is not parked");
    check(fu::noteStop(park, 8, 1112, t0) == fu::TimePoint{} && fu::noteStop(park, 8, 640, t0) == fu::TimePoint{}, "a different item resets the count");
    fu::forget(park, 7);
    check(!fu::parked(park, 7, 1112, t0 + 2h), "logout forgets the park");
    for (std::uint32_t id = 100; id < 100 + fu::kBotCap + 20; ++id)
    {
        fu::noteStop(park, id, 1112, t0);
    }
    check(park.bots.size() <= fu::kBotCap, "park book stays bounded");

    // SAND1B item 1: one line per promote call, grouped by name and zone.
    fu::PlacedTally tal;
    check(fu::placedLine(1112, tal).empty(), "nothing placed: no line");
    fu::tally(tal, "Ding_Bats", 190);
    fu::tally(tal, "Ding_Bats", 190);
    fu::tally(tal, "Moon_Bat", 120);
    fu::tally(tal, "Ding_Bats", 190);
    check(fu::placedLine(1112, tal) == "farm source 1112 placed: 4 mobs (Ding_Bats zone 190 x3, Moon_Bat zone 120 x1)", "grouped line");
    fu::PlacedTally one;
    fu::tally(one, "Haunt", 83);
    check(fu::placedLine(529, one) == "farm source 529 placed: 1 mob (Haunt zone 83 x1)", "single mob line");

    // SAND1B item 2: replay of Cecily (41.5.88 h2). A model of routeToZone's walk: kept while the goal zone is the
    // same (bot_route.cpp "walk.goal != goal" reset), trip clock checked before planning (the "over the hop cap" line).
    struct ModelWalk
    {
        bool          used{};
        std::uint16_t goal{};
        fu::TimePoint started{};
    };
    constexpr auto hopCap = 30min; // MOVE_HOP_MINUTES default
    const auto     route  = [&](ModelWalk& w, const std::uint16_t goal, const fu::TimePoint now) -> bool // true: over the cap
    {
        if (!w.used || w.goal != goal)
        {
            w = ModelWalk{ true, goal, {} };
        }
        if (w.started != fu::TimePoint{} && now - w.started >= hopCap)
        {
            return true;
        }
        if (w.started == fu::TimePoint{})
        {
            w.started = now; // the plan's first hop starts the clock
        }
        return false;
    };
    const fu::TimePoint walkAt   = t0;                // 16:53:32 walks to zone line z2w4 toward King Ranperres Tomb
    const fu::TimePoint waitAt   = t0 + 4min + 34s;   // 16:58:06 mission waiting on farm 1112 (window closed)
    const fu::TimePoint resumeAt = t0 + 33min + 14s;  // 17:26:46 next window: spot found, goTo(190) again
    for (const bool fixOn : { false, true })
    {
        ModelWalk w;
        route(w, 190, walkAt);
        if (fu::waitEndsWalk(fixOn, true, w.used))
        {
            w = ModelWalk{};
        }
        (void)waitAt;
        const bool over = route(w, 190, resumeAt);
        check(over == !fixOn, fixOn ? "fix on: the next window plans a fresh walk inside the hop cap"
                                    : "fix off: the kept walk is over the hop cap on the first tick (the 17:26 failures)");
    }
    check(!fu::waitEndsWalk(true, false, true), "a wait already running does not end the walk again");
    check(!fu::waitEndsWalk(true, true, false), "another owner's walk (farm, party) is left alone");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
