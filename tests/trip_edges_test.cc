// Edges trip_time_test.cc does not hit: an unknown tool, a clock that runs backwards, and the odd tool-miss pair.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/trip_edges_test.cc -o /tmp/trip_edges_test && /tmp/trip_edges_test

#include "bot_trip_time.h"

#include <chrono>
#include <iostream>
#include <string>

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
    using namespace bots::triptime;
    using Clock = std::chrono::steady_clock;
    const Clock::time_point t0{ std::chrono::hours(1) };

    check(std::string(gatherToolName(0)) == "gathering tool" && std::string(gatherToolName(9999)) == "gathering tool", "an unknown item is a gathering tool in the log only");
    check(!isGatherTool(0) && isGatherTool(605) && isGatherTool(1020) && isGatherTool(1021), "only the pickaxe, the sickle and the hatchet");

    // Within the cap every slot stays, including a later slot. Over the cap only a first slot that itself fits stays.
    check(keepGatherTool(true, 605, 2, 2, false), "two tools in the later slot, held 2: kept");
    check(!keepGatherTool(true, 605, 2, 4, false), "over the cap, not the first slot: may go");
    check(keepGatherTool(true, 605, 2, 4, true), "over the cap, the first slot of 2: kept");
    check(keepGatherTool(true, 605, 0, 0, true), "held 0 is within the cap of 2, so the rule keeps the slot");
    check(!keepGatherTool(true, 0, 1, 1, true), "item 0 is not a gathering tool");

    check(toolSpend(1, 0) == 0 && toolSpend(1, 1) == 1, "1 gil with nothing above the floor does not buy; exactly 1 does");

    // A clock behind the last free tool is not due. The epoch is due, which freeToolDue treats as "never".
    const Clock::time_point never{};
    check(freeToolDue(never, never), "epoch to epoch is the first tool");
    check(!freeToolDue(t0, t0 - std::chrono::minutes(1)), "a clock behind the last free tool is not due");
    check(!freeToolDue(t0 + std::chrono::hours(6), t0), "a last-free stamp in the future is not due");

    // openShelf wins over anyShelf. The closed-versus-none split only matters when nothing is open.
    check(toolMissOf(true, false, false) == ToolMiss::GilShort, "an open shelf the gil does not cover, even if anyShelf was passed false");
    check(toolMissOf(true, false, true) == ToolMiss::ShopRefused, "an open shelf the gil covers is a shop refusal");
    check(toolMissOf(false, false, true) == ToolMiss::NoVendor, "gil that would cover, and no shelf at all: no vendor");

    {
        const auto held = firstRodSpend(true, 0, 0, 0, 0);
        check(held.fits && held.atLeast == 0, "holds a rod, floor 0: still a trip, spend floor 0");
        const auto priced = firstRodSpend(true, 99999, 99999, 0, 40);
        check(priced.fits && priced.atLeast == 40, "holds a rod: the rod price is not consulted");
        const auto none = firstRodSpend(false, 0, 48, 1000, 10);
        check(!none.fits && none.atLeast == 10, "no rod price: nothing bought, and the caller's floor is returned");
    }

    {
        FreeToolLedger<Clock::time_point> ledger;
        check(ledger.due(0, t0), "char 0 has had no tool yet");
        ledger.stamp(0, t0);
        check(!ledger.due(0, t0 + std::chrono::hours(6) - std::chrono::milliseconds(1)), "char 0, a millisecond short of 6 h");
        check(ledger.due(0, t0 + std::chrono::hours(6)), "char 0, 6 h");
    }

    // The clocks add their allowance to whatever tick they are given, including the epoch.
    const Clock::time_point epoch{};
    check(gatherWalkUntil(epoch) - epoch == std::chrono::minutes(30), "a gather walk from the epoch is 30 min");
    check(tradeWalkUntil(epoch) - epoch == std::chrono::minutes(30), "a trade walk from the epoch is 30 min");
    check(tradeWorkUntil(epoch) - epoch == std::chrono::minutes(15), "work from the epoch is 15 min");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
