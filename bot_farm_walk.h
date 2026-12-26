//
// FARM_WALK_FIX. The farm hop clock is the party-meet one (bot_meet_walk.h): no second clock.
// A drop that is not this zone and not a neighbor is a whole region away. A nearer drop of the
// same item, by on-foot zone lines, is the one to walk. tests/farmhop_test.cc compiles this alone.
//

#pragma once

#include "bot_meet_walk.h"

#include <chrono>
#include <cstddef>
#include <span>
#include <string_view>

namespace bots::farmwalk
{

// The whole-trip wall clock stands down for a farm walk. Every other label keeps it.
inline auto skipsTripClock(const bool fixOn, const std::string_view what) -> bool
{
    return fixOn && what == "farm";
}

// Straight line first. The far-route path can only raise that. Never under the floor. Not a ride.
inline auto hopBudgetSec(const float straightYalms, const float pathYalms, const float yalmsPerSec, const float floorSec) -> float
{
    const float straight = meetwalk::scaledHopSeconds(straightYalms, yalmsPerSec, floorSec, false);
    const float along    = meetwalk::scaledHopSeconds(pathYalms, yalmsPerSec, floorSec, false);
    if (along > straight)
    {
        return along;
    }
    return straight;
}

// True while this hop's own walked time is inside its budget.
inline auto hopOpen(const float walkedSec, const float budgetSec) -> bool
{
    meetwalk::TripClock clock;
    clock.open         = true;
    clock.hopBudgetSec = budgetSec;
    clock.hopWalkedSec = walkedSec;
    return !meetwalk::hopClockOver(clock);
}

// A re-plan keeps the walked time only while it is still this hop. A new hop starts at zero.
inline auto walkedAfterReplan(const meetwalk::TripClock& clock, const bool sameHop, const int hopId) -> float
{
    const auto next = meetwalk::replanClock(clock, sameHop, hopId, clock.budgetSec, clock.hopBudgetSec);
    return next.hopWalkedSec;
}

// One drop zone the farm could stand in. hops -1: the on-foot table is not cached yet.
// rank 0 is this zone, 1 a neighbor, 2 everywhere else.
struct FarmSource
{
    int rank{};
    int hops{ -1 };
};

struct FarmPick
{
    int  index{ -1 };
    int  replaced{ -1 };
    bool nearer{};
};

// Rank 2 is every zone the neighbor list does not name. From a field that list is empty,
// so every other zone is a whole region away and the old tie was the lowest zone id.
inline auto wholeRegionAway(const int rank) -> bool
{
    return rank >= 2;
}

// The old winner is the lowest rank, and the first of those (zone-id order, as the map walks).
// That winner is replaced only when it is a whole region away, its hop count is known, and
// another drop has strictly fewer zone lines. Unknown hops never win a tie.
inline auto pickFarmSource(const std::span<const FarmSource> sources) -> FarmPick
{
    FarmPick pick;
    for (int i = 0; i < static_cast<int>(sources.size()); ++i)
    {
        if (pick.index < 0 || sources[static_cast<std::size_t>(i)].rank < sources[static_cast<std::size_t>(pick.index)].rank)
        {
            pick.index = i;
        }
    }
    if (pick.index < 0 || !wholeRegionAway(sources[static_cast<std::size_t>(pick.index)].rank))
    {
        return pick;
    }
    const int winner = pick.index;
    if (sources[static_cast<std::size_t>(winner)].hops < 0)
    {
        return pick;
    }
    int best = winner;
    for (int i = 0; i < static_cast<int>(sources.size()); ++i)
    {
        const int hops = sources[static_cast<std::size_t>(i)].hops;
        if (hops >= 0 && hops < sources[static_cast<std::size_t>(best)].hops)
        {
            best = i;
        }
    }
    pick.index    = best;
    pick.replaced = best == winner ? -1 : winner;
    pick.nearer   = pick.replaced >= 0;
    return pick;
}

// The kneel is added to the hop's start, so that stretch is not walked time.
// The same fold is the party-meet hop clock's. A hold that has not ended is not passed here.
template <typename Clock, typename Dur>
inline auto foldHopStart(const std::chrono::time_point<Clock, Dur> start, const std::chrono::time_point<Clock, Dur> pauseAt,
                         const std::chrono::time_point<Clock, Dur> tick) -> std::chrono::time_point<Clock, Dur>
{
    if (tick <= pauseAt)
    {
        return start;
    }
    return start + (tick - pauseAt);
}

// A relabel that leaves the per-hop clock, or that leaves a farm walk, starts the trip clock now.
// The switch off keeps the old start. A farm label that stays farm keeps its hop.
inline auto relabelResetsClock(const bool fixOn, const bool wasPerHop, const bool nowPerHop, const bool wasFarm, const bool nowFarm) -> bool
{
    if (!fixOn)
    {
        return false;
    }
    if (wasPerHop && !nowPerHop)
    {
        return true;
    }
    return wasFarm && !nowFarm;
}

// Flat yalms. The route's talk range (kCrowd) is 6: an exit NPC, and outside the cuboid.
inline constexpr float kExitServiceYalms = 6.0f;

// A farm exit hop is clocked on the way to the stand. The stand and its menu are not.
// Any other label holds the whole exit hop, the walk included.
inline auto exitHopHeld(const bool farmWalk, const float flatYalms, const bool inMenu) -> bool
{
    if (!farmWalk)
    {
        return true;
    }
    if (inMenu)
    {
        return true;
    }
    return flatYalms <= kExitServiceYalms;
}

} // namespace bots::farmwalk
