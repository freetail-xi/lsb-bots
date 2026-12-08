//
// S415 R51: gather, craft and fish trip clocks, the tool-before-walk check, and the first-rod spend.
// No server types. tests/trip_time_test.cc compiles this header on its own.
// bot_ai.cpp (gather), bot_trade.cpp (craft, fish) and bot_shop.cpp (rod) are the callers.
//

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace bots::triptime
{

// The walk to a gather point. One zone crossing takes a median 12-20 min live (JOB_FINDINGS), so the old
// 7 min (kGatherTrip + 2) ended 288 of 505 gathers on the road. bot_ai.cpp asserts this equals kActivityFor.
// The at-point trip keeps its own 5 minutes, started on arrival.
inline constexpr std::chrono::minutes kGatherWalk{ 30 };

// Craft and fish trips: 15 minutes for the work, plus a walk allowance to the guild or the water.
inline constexpr std::chrono::minutes kTradeTrip{ 15 };
inline constexpr std::chrono::minutes kTradeWalk{ 30 };
// The stop reason the trip clock logs ("stops crafting: 45 minutes"). Kept equal to the sum below.
inline constexpr const char* kTradeTripText = "45 minutes";
static_assert(kTradeTrip + kTradeWalk == std::chrono::minutes(45), "kTradeTripText names this sum");

template <class TimePoint>
constexpr auto gatherWalkUntil(const TimePoint tick) -> TimePoint
{
    return tick + kGatherWalk;
}

template <class TimePoint>
constexpr auto tradeTripUntil(const TimePoint tick) -> TimePoint
{
    return tick + kTradeTrip + kTradeWalk;
}

// PLAYER_ITEMS: the module does not hand out a tool, so a bot without one buys it before it walks.
// Off, the trip's giveTool grants one on arrival.
constexpr auto gatherNeedsTool(const bool playerItems, const std::int32_t toolsHeld) -> bool
{
    return playerItems && toolsHeld <= 0;
}

// PLAYER_ITEMS: a bought pickaxe (605), sickle (1020) or hatchet (1021) stays in the bag. The loot purge and the
// vendor sell would take it as junk (non-equipment, sellable), and the next gather would buy it again.
constexpr auto keepGatherTool(const bool playerItems, const std::uint16_t itemId) -> bool
{
    return playerItems && (itemId == 605 || itemId == 1020 || itemId == 1021);
}

// What one tool buy may spend: the counter price, when the gil above SHOP_GIL_FLOOR covers it. 0: cannot buy.
// SHOP_GIL_SHARE (30%) alone needs 667-1667 gil for a 200-500 gil tool; a fresh bot rarely holds that.
constexpr auto toolSpend(const std::uint32_t price, const std::uint32_t gilAboveFloor) -> std::uint32_t
{
    return price != 0 && price <= gilAboveFloor ? price : 0;
}

// S415 R51b (owner rule: free items are fine when that beats going without): a bot that cannot buy the tool its
// gather pick needs (gil short, or no open vendor in reach) gets it free, at most once per 6 hours.
inline constexpr std::chrono::hours kFreeToolEvery{ 6 };

template <class TimePoint>
constexpr auto freeToolDue(const TimePoint lastFree, const TimePoint now) -> bool
{
    return lastFree == TimePoint{} || now - lastFree >= kFreeToolEvery;
}

// A bot without a rod: the rod must fit the gil above the floor, or the trip buys nothing (it used to buy
// bait alone, and the bot still had no rod). When it fits, the trip may spend the rod plus the bait, up to
// that gil. atLeast is the spend floor shopForFishing already had (the small-purse bait money).
struct RodSpend
{
    bool          fits{};
    std::uint32_t atLeast{};
};

constexpr auto firstRodSpend(const bool holdsRod, const std::uint32_t rodPrice, const std::uint32_t baitCost, const std::uint32_t gilAboveFloor,
                             const std::uint32_t atLeast) -> RodSpend
{
    if (holdsRod)
    {
        return RodSpend{ true, atLeast };
    }
    if (rodPrice == 0 || rodPrice > gilAboveFloor)
    {
        return RodSpend{ false, atLeast };
    }
    const auto want = static_cast<std::uint64_t>(rodPrice) + baitCost;
    const auto cap  = static_cast<std::uint32_t>(std::min<std::uint64_t>(want, gilAboveFloor));
    return RodSpend{ true, std::max(atLeast, cap) };
}

} // namespace bots::triptime
