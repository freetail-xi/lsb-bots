//
// S415 R51: gather, craft and fish trip clocks, the tool-before-walk check, and the first-rod spend.
// S415 R51c: the walk and work clocks are separate, the tool keep has a cap, and the free-tool ledger is per charId.
// No server types. tests/trip_time_test.cc compiles this header on its own.
// bot_ai.cpp (gather), bot_trade.cpp (craft, fish) and bot_shop.cpp (rod) are the callers.
//

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <unordered_map>

namespace bots::triptime
{

// The walk to a gather point. One zone crossing takes a median 12-20 min live (JOB_FINDINGS), so the old
// 7 min (kGatherTrip + 2) ended 288 of 505 gathers on the road. bot_ai.cpp asserts this equals kActivityFor.
// The at-point trip keeps its own 5 minutes, started on arrival.
inline constexpr std::chrono::minutes kGatherWalk{ 30 };

// Craft and fish trips: up to 30 minutes to walk to the guild or the water, then 15 minutes there.
// S415 R51c: the 15 starts on arrival (tradeWorkUntil). R51 gave a flat 45 from the start, even with no walk.
inline constexpr std::chrono::minutes kTradeTrip{ 15 };
inline constexpr std::chrono::minutes kTradeWalk{ 30 };
// The stop reasons the trip clock logs: "stops crafting: 15 minutes" at the spot, "...: 30-minute walk" on the way.
inline constexpr const char* kTradeTripText = "15 minutes";
inline constexpr const char* kTradeWalkText = "30-minute walk";

constexpr auto tradeStopText(const bool arrived) -> const char*
{
    return arrived ? kTradeTripText : kTradeWalkText;
}

template <class TimePoint>
constexpr auto gatherWalkUntil(const TimePoint tick) -> TimePoint
{
    return tick + kGatherWalk;
}

// Set when a craft or fish trip starts: the walk allowance.
template <class TimePoint>
constexpr auto tradeWalkUntil(const TimePoint tick) -> TimePoint
{
    return tick + kTradeWalk;
}

// Set once, on the first arrival at the guild stand point or the water (also at once when the trip starts there).
template <class TimePoint>
constexpr auto tradeWorkUntil(const TimePoint arrived) -> TimePoint
{
    return arrived + kTradeTrip;
}

// PLAYER_ITEMS: the module does not hand out a tool, so a bot without one buys it before it walks.
// Off, the trip's giveTool grants one on arrival.
constexpr auto gatherNeedsTool(const bool playerItems, const std::int32_t toolsHeld) -> bool
{
    return playerItems && toolsHeld <= 0;
}

constexpr auto isGatherTool(const std::uint16_t itemId) -> bool
{
    return itemId == 605 || itemId == 1020 || itemId == 1021;
}

// The log name of a gathering tool ("buys a pickaxe before gathering").
constexpr auto gatherToolName(const std::uint16_t itemId) -> const char*
{
    switch (itemId)
    {
        case 605: return "pickaxe";
        case 1020: return "sickle";
        case 1021: return "hatchet";
        default: return "gathering tool";
    }
}

// PLAYER_ITEMS: a bought pickaxe (605), sickle (1020) or hatchet (1021) stays in the bag. The loot purge and the
// vendor sell would take it as junk (non-equipment, sellable), and the next gather would buy it again.
// S415 R51c: up to kGatherToolKeep of each. Both callers decide per bag slot, and a vendor sells or the purge
// deletes a whole slot. heldQty is the main-inventory total of that tool, slotQty this slot, firstSlot whether this
// is the lowest slot holding it. Within the cap every slot stays. Over it only a first slot within the cap stays;
// the rest may go (a single stack over the cap goes whole, and the next gather buys one again).
inline constexpr std::uint32_t kGatherToolKeep = 2;

constexpr auto keepGatherTool(const bool playerItems, const std::uint16_t itemId, const std::uint32_t slotQty, const std::uint32_t heldQty,
                              const bool firstSlot) -> bool
{
    if (!playerItems || !isGatherTool(itemId))
    {
        return false;
    }
    return heldQty <= kGatherToolKeep || (firstSlot && slotQty <= kGatherToolKeep);
}

// What one tool buy may spend: the counter price, when the gil above SHOP_GIL_FLOOR covers it. 0: cannot buy.
// SHOP_GIL_SHARE (30%) alone needs 667-1667 gil for a 200-500 gil tool; a fresh bot rarely holds that.
constexpr auto toolSpend(const std::uint32_t price, const std::uint32_t gilAboveFloor) -> std::uint32_t
{
    return price != 0 && price <= gilAboveFloor ? price : 0;
}

// S415 R51b (owner rule: free items are fine when that beats going without): a bot that cannot buy the tool its
// gather pick needs (no vendor at all in reach, or gil short) gets it free, at most once per 6 hours.
inline constexpr std::chrono::hours kFreeToolEvery{ 6 };

template <class TimePoint>
constexpr auto freeToolDue(const TimePoint lastFree, const TimePoint now) -> bool
{
    return lastFree == TimePoint{} || now - lastFree >= kFreeToolEvery;
}

// S415 R51c: the last free tool per charId. R51b kept it on the Bot, and login() rebuilds the Bot, so every login
// reset the 6 hours. Stamped only once the tool is in the bag (restock), not when it is queued.
template <class TimePoint>
class FreeToolLedger
{
public:
    auto due(const std::uint32_t charId, const TimePoint now) const -> bool
    {
        const auto it = last_.find(charId);
        return it == last_.end() || freeToolDue(it->second, now);
    }

    void stamp(const std::uint32_t charId, const TimePoint now)
    {
        last_[charId] = now;
    }

private:
    std::unordered_map<std::uint32_t, TimePoint> last_;
};

// S415 R51c: why a tool buy missed, and what follows. A vendor that sells the tool but is closed this hour is
// a wait, not "no vendor": only no vendor at all in reach, or gil short, takes the free path.
enum class ToolMiss : std::uint8_t
{
    NoVendor,     // no vendor in reach sells it, open or not
    VendorClosed, // one does, closed now
    GilShort,     // open vendor, the gil above SHOP_GIL_FLOOR does not cover the counter price
    ShopRefused,  // open vendor, gil enough, shopForSupplies said no (shut out, busy, ...)
};

constexpr auto toolMissFree(const ToolMiss miss) -> bool
{
    return miss == ToolMiss::NoVendor || miss == ToolMiss::GilShort;
}

constexpr auto toolMissOf(const bool openShelf, const bool anyShelf, const bool gilCovers) -> ToolMiss
{
    if (!openShelf)
    {
        return anyShelf ? ToolMiss::VendorClosed : ToolMiss::NoVendor;
    }
    return gilCovers ? ToolMiss::ShopRefused : ToolMiss::GilShort;
}

// A bot without a rod: the rod must fit the gil above the floor, or the trip buys nothing (it used to buy
// bait alone, and the bot still had no rod). When it fits, the trip may spend the rod plus the bait, up to
// that gil. atLeast is the spend floor shopForFishing already had (the small-purse bait money); a rodless bot
// does not use it (S415 R51c): that floor could push a small purse's rod trip below SHOP_GIL_FLOOR.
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
    return RodSpend{ true, cap };
}

} // namespace bots::triptime
