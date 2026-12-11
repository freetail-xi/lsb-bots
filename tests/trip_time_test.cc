// S415 R51: gather, craft and fish trip clocks, tool before walk, first-rod spend. Not part of the xi_map build.
// S415 R51c: walk and work clocks, the tool keep cap, the free-tool ledger by charId, the tool-miss kinds.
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
    check(tt::keepGatherTool(true, 605, 1, 1, true) && tt::keepGatherTool(true, 1020, 1, 1, true) && tt::keepGatherTool(true, 1021, 1, 1, true),
          "bought tools are kept");
    check(!tt::keepGatherTool(false, 605, 1, 1, true), "player items off: purge unchanged");
    check(!tt::keepGatherTool(true, 17391, 1, 1, true), "other items not kept by this rule");
    // R51c: the keep is capped at kGatherToolKeep (2) of each.
    check(tt::kGatherToolKeep == 2, "keep cap is 2");
    check(tt::keepGatherTool(true, 605, 2, 2, true), "a stack of 2: kept");
    check(tt::keepGatherTool(true, 605, 1, 2, false), "1 + 1 in two slots: both kept");
    check(!tt::keepGatherTool(true, 605, 3, 3, true), "a stack of 3: may go (one slot, over the cap)");
    check(tt::keepGatherTool(true, 605, 1, 3, true), "1 + 2 in two slots: the first (1) stays");
    check(!tt::keepGatherTool(true, 605, 2, 3, false), "1 + 2 in two slots: the second may go");
    check(!tt::keepGatherTool(true, 605, 12, 12, true), "a stack of 12: may go");
    check(std::string(tt::gatherToolName(605)) == "pickaxe" && std::string(tt::gatherToolName(1020)) == "sickle" &&
              std::string(tt::gatherToolName(1021)) == "hatchet",
          "tool names");
    check(tt::isGatherTool(605) && !tt::isGatherTool(17391), "isGatherTool");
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

    // 2c (R51c). The ledger is keyed by charId and outlives a Bot (a login rebuilds the Bot, not this).
    {
        tt::FreeToolLedger<Clock::time_point> ledger;
        check(ledger.due(101, t0), "ledger: first tool due");
        ledger.stamp(101, t0);
        check(!ledger.due(101, t0 + 1min), "ledger: same char, a minute later (a relog): not due");
        check(!ledger.due(101, t0 + 5h + 59min), "ledger: same char, 5 h 59 min: not due");
        check(ledger.due(101, t0 + 6h), "ledger: same char, 6 h: due");
        check(ledger.due(202, t0 + 1min), "ledger: another char is not limited");
        ledger.stamp(101, t0 + 7h);
        check(!ledger.due(101, t0 + 8h), "ledger: a new stamp restarts the 6 h");
    }

    // 2d (R51c). Tool miss kinds: closed waits, no vendor and gil short go free, refused does not.
    {
        using M = tt::ToolMiss;
        check(tt::toolMissOf(false, false, false) == M::NoVendor, "no shelf at all: no vendor");
        check(tt::toolMissOf(false, true, false) == M::VendorClosed, "a shelf, closed now: vendor closed");
        check(tt::toolMissOf(true, true, false) == M::GilShort, "open, gil short");
        check(tt::toolMissOf(true, true, true) == M::ShopRefused, "open, gil covers, refused");
        check(tt::toolMissFree(M::NoVendor) && tt::toolMissFree(M::GilShort), "no vendor / gil short: free path");
        check(!tt::toolMissFree(M::VendorClosed), "vendor closed: wait, no free tool");
        check(!tt::toolMissFree(M::ShopRefused), "shop refused: no free tool");
    }

    // 3. Craft and fish trips: 15 min of work after a walk of up to 30.
    // R51c: the walk gets 30 min; the 15 starts on arrival, so no walk means 15, not 45.
    check(tt::tradeWalkUntil(t0) - t0 == 30min, "trade walk allowance is 30 min");
    check(tt::tradeWorkUntil(t0) - t0 == 15min, "start at the spot: 15 min, not 45");
    check(tt::tradeWorkUntil(t0 + 25min) - t0 == 40min, "a 25-min walk: 15 min from arrival");
    check(std::string(tt::tradeStopText(true)) == "15 minutes", "stop reason at the spot");
    check(std::string(tt::tradeStopText(false)) == "30-minute walk", "stop reason on the way");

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
        check(r.fits && r.atLeast == 119, "R51c: a rodless trip spends the rod + bait cap, not a higher small-purse floor");
    }
    {
        const auto r = tt::firstRodSpend(false, 71, 48, 90, 300);
        check(r.fits && r.atLeast == 90, "R51c: small purse, floor 300 > 90 above SHOP_GIL_FLOOR: spend 90 only");
    }
    {
        const auto r = tt::firstRodSpend(false, 4000000000u, 4000000000u, 4100000000u, 0);
        check(r.fits && r.atLeast == 4100000000u, "no overflow on huge sums");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
