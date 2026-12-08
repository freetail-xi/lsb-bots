// S415 R51: gather, craft and fish trip clocks, tool before walk, first-rod spend. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/trip_time_test.cc -o /tmp/trip_time_test && /tmp/trip_time_test

#include "bot_trip_time.h"

#include <chrono>
#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = {})
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace tt = bots::triptime;

int main()
{
    const Clock::time_point t0{ 1h };

    // 1. The gather walk has the activity budget, not 7 minutes. Two median crossings (12-20 min) fit.
    check(tt::gatherWalkUntil(t0) - t0 == 30min, "gather walk is 30 min");
    check(tt::gatherWalkUntil(t0) > t0 + 20min, "one 20-min crossing arrives in time");
    check(tt::gatherWalkUntil(t0) > t0 + 7min, "longer than the old 7 min (kGatherTrip + 2)");

    // 2. Tool before walk: PLAYER_ITEMS and no tool stops the walk; a tool or PLAYER_ITEMS off walks.
    check(tt::gatherNeedsTool(true, 0), "player items, no tool: buy first");
    check(tt::gatherNeedsTool(true, -1), "player items, bag missing (-1): buy first");
    check(!tt::gatherNeedsTool(true, 1), "player items, one tool: walk");
    check(!tt::gatherNeedsTool(false, 0), "player items off: giveTool grants on arrival");
    check(tt::keepGatherTool(true, 605) && tt::keepGatherTool(true, 1020) && tt::keepGatherTool(true, 1021), "bought tools are kept");
    check(!tt::keepGatherTool(false, 605), "player items off: purge unchanged");
    check(!tt::keepGatherTool(true, 17391), "other items not kept by this rule");
    check(tt::toolSpend(200, 500) == 200, "pickaxe 200, 500 above floor: spend 200");
    check(tt::toolSpend(200, 200) == 200, "exactly covered");
    check(tt::toolSpend(500, 499) == 0, "hatchet 500, 499 above floor: no buy");
    check(tt::toolSpend(0, 1000) == 0, "no price: no buy");

    // 2b (R51b). A free tool at most once per 6 hours.
    {
        const Clock::time_point never{};
        check(tt::freeToolDue(never, t0), "first free tool is due");
        check(!tt::freeToolDue(t0, t0), "same tick: not again");
        check(!tt::freeToolDue(t0, t0 + 5h + 59min), "5 h 59 min later: not yet");
        check(tt::freeToolDue(t0, t0 + 6h), "6 h later: due");
        check(tt::freeToolDue(t0, t0 + 30h), "a day later: due");
    }

    // 3. Craft and fish trips: 15 min of work after a walk of up to 30.
    check(tt::tradeTripUntil(t0) - t0 == 45min, "trade trip is 15 + 30 min");
    check(tt::tradeTripUntil(t0) - (t0 + 30min) >= 15min, "a 30-min walk still leaves 15 min at the spot");
    check(std::string(tt::kTradeTripText) == "45 minutes", "stop reason names the clock");

    // 4. First rod: the rod must fit the gil above the floor; bait alone is never the buy.
    {
        const auto r = tt::firstRodSpend(true, 0, 0, 0, 10);
        check(r.fits && r.atLeast == 10, "holds a rod: unchanged floor");
    }
    {
        const auto r = tt::firstRodSpend(false, 0, 48, 500, 0);
        check(!r.fits, "no rod in reach: nothing bought");
    }
    {
        const auto r = tt::firstRodSpend(false, 71, 48, 70, 10);
        check(!r.fits, "willow 71, 70 above floor: nothing bought (no bait-only trip)");
    }
    {
        const auto r = tt::firstRodSpend(false, 71, 48, 100, 0);
        check(r.fits && r.atLeast == 100, "willow 71 + bait 48, 100 above floor: spend all 100");
    }
    {
        const auto r = tt::firstRodSpend(false, 71, 48, 1000, 0);
        check(r.fits && r.atLeast == 119, "willow 71 + bait 48, rich: spend 119");
    }
    {
        const auto r = tt::firstRodSpend(false, 71, 0, 71, 0);
        check(r.fits && r.atLeast == 71, "rod exactly covered, no bait wanted");
    }
    {
        const auto r = tt::firstRodSpend(false, 71, 48, 1000, 500);
        check(r.fits && r.atLeast == 500, "a higher existing floor stays");
    }
    {
        const auto r = tt::firstRodSpend(false, 4000000000u, 4000000000u, 4100000000u, 0);
        check(r.fits && r.atLeast == 4100000000u, "no overflow on huge sums");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
