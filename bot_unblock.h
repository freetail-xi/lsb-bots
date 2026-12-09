//
// S415 R51d: the pure rules behind "bots actually gather, craft and fish" (JOB_S415_R51d.md).
//  - GATHER_INTENT: a bot whose gathering tool was queued (free) or is being bought goes gathering on its next
//    activity pick instead of rolling something else.
//  - Farm route hold (ACTIVITIES): a farm whose walk failed holds that zone for this bot, so the next roll does not
//    pick it again three minutes later ("stops farm: zone unloaded" x2853 in 1.5 h on 41.5.33).
//  - UNBLOCK_GRANTS (owner rule, Dec 8): a craft material with no source, and a rod or bait the bot cannot buy, are
//    granted, at most once per ledger gap per charId.
// No server types. tests/r51d_test.cc compiles this header on its own.
//

#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>

namespace bots::unblock
{

// ---- GATHER_INTENT ----------------------------------------------------------------------------------------------

// How long the "gather with this tool" intent lives. A free tool lands within one restock pass (2 s); a vendor trip
// for the tool can take a walk. Past this the roll runs as before.
inline constexpr std::chrono::minutes kGatherIntentFor{ 30 };
// While the free tool is still queued (restock waits while zoning or with a full bag), the pick looks again this soon
// instead of the 3-minute activity gap.
inline constexpr std::chrono::seconds kGatherIntentRecheck{ 15 };

enum class IntentStep : std::uint8_t
{
    None,    // no intent (or the switch is off): the weighted roll runs
    Expired, // the intent ran out: drop it, the weighted roll runs
    Wait,    // the free tool is still queued: wander, look again in kGatherIntentRecheck
    Gather,  // try the gather start first; on a miss the weighted roll runs
};

constexpr auto intentStep(const bool switchOn, const bool hasIntent, const bool expired, const bool freeToolQueued) -> IntentStep
{
    if (!switchOn || !hasIntent)
    {
        return IntentStep::None;
    }
    if (expired)
    {
        return IntentStep::Expired;
    }
    return freeToolQueued ? IntentStep::Wait : IntentStep::Gather;
}

// ---- Farm route hold --------------------------------------------------------------------------------------------

// A failed farm walk (routeFree Failed: over the hop cap, no path, a ship gap) holds that zone for this bot this long.
inline constexpr std::chrono::minutes kFarmRouteHold{ 30 };

// The farm stop reason when goToSpot gave up: the zone really is not loaded on this map, or the road failed.
constexpr auto farmWalkStopText(const bool zoneLoaded) -> const char*
{
    return zoneLoaded ? "no path" : "zone unloaded";
}

// Per charId: the zones whose farm walk failed, and until when. A handful per bot at most; pruned on read.
template <class TimePoint>
class FarmRouteHolds
{
public:
    void hold(const std::uint32_t charId, const std::uint16_t zone, const TimePoint until)
    {
        rows_[key(charId, zone)] = until;
    }

    auto held(const std::uint32_t charId, const std::uint16_t zone, const TimePoint now) -> bool
    {
        const auto it = rows_.find(key(charId, zone));
        if (it == rows_.end())
        {
            return false;
        }
        if (now >= it->second)
        {
            rows_.erase(it);
            return false;
        }
        return true;
    }

    auto size() const -> std::size_t
    {
        return rows_.size();
    }

    void prune(const TimePoint now)
    {
        for (auto it = rows_.begin(); it != rows_.end();)
        {
            it = now >= it->second ? rows_.erase(it) : std::next(it);
        }
    }

private:
    static constexpr auto key(const std::uint32_t charId, const std::uint16_t zone) -> std::uint64_t
    {
        return (static_cast<std::uint64_t>(charId) << 16) | zone;
    }

    std::map<std::uint64_t, TimePoint> rows_;
};

// ---- UNBLOCK_GRANTS ---------------------------------------------------------------------------------------------

enum class GrantKind : std::uint8_t
{
    CraftMaterial, // a recipe material with no source (planSupply "none")
    FishingKit,    // a rod the bot cannot afford, or bait it cannot buy
};

// One craft material per bot per 30 min (a recipe needs a few); one fishing kit per bot per 6 h (the free-tool gap).
constexpr auto grantGap(const GrantKind kind) -> std::chrono::minutes
{
    return kind == GrantKind::CraftMaterial ? std::chrono::minutes{ 30 } : std::chrono::minutes{ 6 * 60 };
}

template <class TimePoint>
class GrantLedger
{
public:
    auto due(const std::uint32_t charId, const GrantKind kind, const TimePoint now) const -> bool
    {
        const auto it = last_.find(key(charId, kind));
        return it == last_.end() || now - it->second >= grantGap(kind);
    }

    void stamp(const std::uint32_t charId, const GrantKind kind, const TimePoint now)
    {
        last_[key(charId, kind)] = now;
    }

private:
    static constexpr auto key(const std::uint32_t charId, const GrantKind kind) -> std::uint64_t
    {
        return (static_cast<std::uint64_t>(charId) << 8) | static_cast<std::uint8_t>(kind);
    }

    std::unordered_map<std::uint64_t, TimePoint> last_;
};

// How many of a missing material to grant: what the recipe uses, less what the bot holds, at least 1.
constexpr auto craftGrantQty(const std::uint32_t recipeNeeds, const std::uint32_t held) -> std::uint32_t
{
    const auto need = recipeNeeds == 0 ? 1u : recipeNeeds;
    return held >= need ? 1u : need - held;
}

// What a fishing kit grant gives: a rod when none is usable, bait when none is held. Nothing: no grant.
struct KitNeed
{
    bool rod{};
    bool bait{};
};

constexpr auto fishingKitNeed(const bool rodHeld, const std::uint32_t baitHeld) -> KitNeed
{
    return KitNeed{ !rodHeld, baitHeld == 0 };
}

// The bait stack a kit grant gives (one stack, what kBaitStock asks for before a trip).
inline constexpr std::uint32_t kKitBait = 12;

} // namespace bots::unblock
