// FARM_WALK_FIX. The hop budget, the re-plan, and which drop is nearer.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/farmhop_test.cc -o /tmp/farmhop_test && /tmp/farmhop_test

#include "bot_farm_walk.h"

#include <chrono>
#include <cmath>
#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail)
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

auto main() -> int
{
    using bots::farmwalk::FarmSource;

    // Yvon: far route joined the same second the hop was announced, then "over the hop cap"
    // 942s later. MOVE_HOP_MINUTES is 30. A hop clock floored at 30 min is still open.
    // The trip clock, already ~14 min old when this hop started, is not.
    {
        constexpr float kFloor = 30.0f * 60.0f;
        constexpr float kElapsed = 942.0f;
        const float budget = bots::farmwalk::hopBudgetSec(1616.0f, 1616.0f, 4.0f, kFloor);
        const float spentBefore = kFloor - kElapsed;
        const bool hopStill = bots::farmwalk::hopOpen(kElapsed, budget);
        const bool tripOver = spentBefore + kElapsed >= kFloor;
        const bool floored = std::fabs(budget - kFloor) < 0.01f;
        check(hopStill && tripOver && floored, "yvon",
              "942s of a 1616-yalm hop is inside the 30 min floor; the trip clock that already used the rest is over");
    }

    // A short path does not lower the floor. A long far route only raises it.
    {
        constexpr float kFloor = 1800.0f;
        const float held = bots::farmwalk::hopBudgetSec(10000.0f, 100.0f, 4.0f, kFloor);
        const float raised = bots::farmwalk::hopBudgetSec(1616.0f, 20000.0f, 4.0f, kFloor);
        const bool onlyUp = std::fabs(held - 3750.0f) < 0.01f && std::fabs(raised - 7500.0f) < 0.01f;
        check(onlyUp, "raise", "the straight line stands when the path is shorter; a longer path raises the budget");
    }

    // Same hop keeps the 942s already walked. A new hop starts at zero, so the next zone gets a full budget.
    {
        bots::meetwalk::TripClock clock;
        clock.open         = true;
        clock.budgetSec    = 1800.0f;
        clock.hopId        = 3;
        clock.hopBudgetSec = 1800.0f;
        clock.hopWalkedSec = 942.0f;
        const float kept = bots::farmwalk::walkedAfterReplan(clock, true, 3);
        const float next = bots::farmwalk::walkedAfterReplan(clock, true, 4);
        const float fresh = bots::farmwalk::walkedAfterReplan(clock, false, 3);
        const bool same = std::fabs(kept - 942.0f) < 0.01f && next == 0.0f && fresh == 0.0f;
        check(same && bots::farmwalk::hopOpen(kept, 1800.0f) && !bots::farmwalk::hopOpen(1800.0f, 1800.0f), "replan",
              "the same hop keeps 942s and is still open; a new hop, or 30 min on the nose, does not");
    }

    {
        const bool farm = bots::farmwalk::skipsTripClock(true, "farm");
        const bool off = !bots::farmwalk::skipsTripClock(false, "farm");
        const bool party = !bots::farmwalk::skipsTripClock(true, "party");
        const bool gather = !bots::farmwalk::skipsTripClock(true, "gather");
        check(farm && off && party && gather, "switch", "only a farm walk with the fix on leaves the trip clock");
    }

    // Lowest zone id is rank 2 and 4 hops. A later zone 1 hop away is the walk.
    {
        const FarmSource rows[] = {
            { 2, 4 },
            { 2, 1 },
        };
        const auto pick = bots::farmwalk::pickFarmSource(rows);
        check(pick.nearer && pick.index == 1 && pick.replaced == 0, "nearer",
              "a whole region away at 4 hops loses to the drop 1 hop away");
    }

    // The region-away drop is already the nearer one. It stays.
    {
        const FarmSource rows[] = {
            { 2, 1 },
            { 2, 4 },
        };
        const auto pick = bots::farmwalk::pickFarmSource(rows);
        check(!pick.nearer && pick.index == 0 && pick.replaced < 0, "already near",
              "fewer hops at the lowest zone id is not replaced");
    }

    // A neighbor is not a whole region away, even when some other drop is fewer hops.
    {
        const FarmSource rows[] = {
            { 1, 3 },
            { 2, 1 },
        };
        const auto pick = bots::farmwalk::pickFarmSource(rows);
        check(!pick.nearer && pick.index == 0, "neighbor", "rank 1 stays; the hop count is only for rank 2");
    }

    // No cached hop count: the old zone-id tie stands.
    {
        const FarmSource rows[] = {
            { 2, -1 },
            { 2, -1 },
        };
        const auto pick = bots::farmwalk::pickFarmSource(rows);
        check(!pick.nearer && pick.index == 0, "uncached", "unknown hops do not move the pick");
    }

    // Same zone wins before any rank-2 distance.
    {
        const FarmSource rows[] = {
            { 2, 1 },
            { 0, 0 },
        };
        const auto pick = bots::farmwalk::pickFarmSource(rows);
        check(!pick.nearer && pick.index == 1, "here", "rank 0 wins, and it is not a region-away replacement");
    }

    {
        const auto pick = bots::farmwalk::pickFarmSource({});
        check(pick.index < 0 && !pick.nearer, "none", "no drop is no walk");
    }

    // 25 min into a hop floored at 30, then a 7 min kneel. The stand tick is 32 min of wall
    // time. The fold moves the hop's start forward by the kneel, so the walked time is 25.
    {
        using Clock = std::chrono::steady_clock;
        const auto start   = Clock::time_point{};
        const auto kneelAt = start + std::chrono::minutes(25);
        const auto standAt = start + std::chrono::minutes(32);
        const auto folded  = bots::farmwalk::foldHopStart(start, kneelAt, standAt);
        const auto walked  = std::chrono::duration_cast<std::chrono::minutes>(standAt - folded).count();
        const auto wall    = std::chrono::duration_cast<std::chrono::minutes>(standAt - start).count();
        const auto same    = bots::farmwalk::foldHopStart(start, standAt, standAt) == start;
        check(walked == 25 && wall >= 30 && same, "kneel",
              "25 min walked plus a 7 min kneel stays inside the 30 min floor; the wall clock is over, and a zero hold does not move the start");
    }

    // A farm walk 35 min old drops the per-hop clock on a relabel. The old start fails the trip
    // cap on that tick. The relabel starts the trip clock now. The switch off leaves the old start.
    {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::time_point{};
        const auto now   = start + std::chrono::minutes(35);
        const bool oldFails = now - start >= std::chrono::minutes(30);
        const bool freshOk  = now - now < std::chrono::minutes(30);
        const bool resets   = bots::farmwalk::relabelResetsClock(true, true, false, true, false);
        const bool off      = !bots::farmwalk::relabelResetsClock(false, true, false, true, false);
        const bool toParty  = bots::farmwalk::relabelResetsClock(true, true, true, true, false);
        const bool stays    = !bots::farmwalk::relabelResetsClock(true, true, true, true, true);
        check(oldFails && freshOk && resets && off && toParty && stays, "relabel",
              "leaving the per-hop clock, or leaving farm with the fix on, starts the trip clock now; the switch off and a farm label that stays do not");
    }

    // The walk to an exit stand spends the farm hop clock. The stand and the menu do not.
    // A party exit hop still holds the whole way, the walk included.
    {
        const float walk = 200.0f;
        const float stand = bots::farmwalk::kExitServiceYalms;
        const float past = stand + 0.1f;
        const bool clocked = !bots::farmwalk::exitHopHeld(true, walk, false) && !bots::farmwalk::exitHopHeld(true, past, false);
        const bool atStand = bots::farmwalk::exitHopHeld(true, stand, false) && bots::farmwalk::exitHopHeld(true, 1.0f, false);
        const bool menu = bots::farmwalk::exitHopHeld(true, walk, true);
        const bool party = bots::farmwalk::exitHopHeld(false, walk, false);
        check(clocked && atStand && menu && party, "exit",
              "a farm walk to the stand is clocked; the stand and the menu are held; a party exit hop still holds the walk");
    }

    if (gFailed != 0)
    {
        std::cout << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << gPassed << " passed\n";
    return 0;
}
