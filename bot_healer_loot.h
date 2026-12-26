#pragma once

// HEALER_LOOT_FIRST (default false; needs HEALER_SPELL_GOALS and SELL_LOOT). Owner card, Dec 22: in a party of bots only, the
// healer lots what the bots would sell and the others pass, until it can pay for Cure II. The healer lots first and the others
// pass only on its lot. A drop is still lost when the healer and the last one who has not passed both leave the pool.
// No server types: tests/healerloot_test.cc compiles this header. bot_ai.cpp (healerLoot) is the caller.

#include "bot_healer_goal.h"

#include <chrono>
#include <cstdint>
#include <span>
#include <string>

namespace bots::healerloot
{

// Free slots the healer keeps: the bag purge's own margin (sellloot::kMargin).
inline constexpr int kFreeSlots = 5;

// How long a healer may be missing (zoning, or in the other half of a split party) before the party stops counting on it.
inline constexpr auto kAway = std::chrono::minutes(1);

// What a counter charges a buyer without fame: every one that sells Cure II has a fame price, 105% of the list at fame 0
// (scripts/globals/shop.lua, price rank 6), then main.SHOP_PRICE.
inline constexpr auto noFamePrice(const std::uint32_t list, const double shopPrice) -> std::uint32_t
{
    const auto price = list * 105 / 100;
    return shopPrice > 0.0 ? static_cast<std::uint32_t>(price * shopPrice + 1e-6) : price;
}

// The gil a healer needs in hand.
inline constexpr auto targetGil(const std::uint32_t floor, const double shopPrice) -> std::uint32_t
{
    return floor + noFamePrice(healergoal::kPrice, shopPrice);
}

// ---- Bots only ----
// The party's and the alliance's rows in accounts_parties, every map process included.
struct Roster
{
    bool answered{}; // the query worked
    int  rows{};
    int  others{};   // not a pool bot. A service login counts as a player: nobody here can tell them apart
};

struct Company
{
    bool pool{};   // a real player in the treasure pool
    bool party{};  // or in the party or alliance on this map process
    bool zoning{}; // a bot of the party was with one a moment ago (withPlayer)
};

inline constexpr auto playerHere(const Company& c) -> bool
{
    return c.pool || c.party || c.zoning;
}

// No answer, or no rows for a party that exists: a player may be there.
inline constexpr auto playerListed(const Roster& r) -> bool
{
    return !r.answered || r.rows == 0 || r.others > 0;
}

struct Healer
{
    std::uint32_t id{};
    std::uint8_t  job{};
    int           level{};
    bool          known{};  // Cure II
    bool          scroll{}; // holds one to read
    bool          here{};   // in this treasure pool, so in the zone
    bool          dead{};
    int           free{};
    std::uint32_t gil{};
    std::uint32_t held{};   // what a vendor pays for the loot it carries
};

// Why the party shares its drops as before.
enum class Stop : std::uint8_t
{
    None = 0,
    Player,  // a real player is in the party or the pool
    Gone,    // it left the party, or changed job
    Learned, // knows Cure II, or holds the scroll
    Price,   // can pay for it
    Bag,
    Down,
    Away,
    Quiet,   // no drop for a while, or the party broke up
};

inline constexpr auto stopText(const Stop why) -> const char*
{
    switch (why)
    {
        case Stop::Player:
            return "a real player is here";
        case Stop::Gone:
            return "the healer left or changed job";
        case Stop::Learned:
            return "the healer has Cure II";
        case Stop::Price:
            return "the healer can pay for Cure II";
        case Stop::Bag:
            return "the healer's bag is nearly full";
        case Stop::Down:
            return "the healer is down";
        case Stop::Away:
            return "the healer is away";
        case Stop::Quiet:
            return "no drops lately";
        case Stop::None:
            break;
    }
    return "";
}

inline constexpr auto healerJob(const std::uint8_t job, const int level) -> bool
{
    return (job == 3 && level >= 11) || (job == 5 && level >= 14);
}

inline constexpr auto needs(const Healer& h) -> bool
{
    return healerJob(h.job, h.level) && !h.known && !h.scroll;
}

inline constexpr auto funded(const Healer& h, const std::uint32_t target, const std::uint32_t pending) -> bool
{
    return std::uint64_t{ h.gil } + h.held + pending >= target;
}

inline constexpr auto stopOf(const Healer& h, const std::uint32_t target) -> Stop
{
    if (!healerJob(h.job, h.level))
    {
        return Stop::Gone;
    }
    if (h.known || h.scroll)
    {
        return Stop::Learned;
    }
    if (!h.here)
    {
        return Stop::Away;
    }
    if (funded(h, target, 0))
    {
        return Stop::Price;
    }
    if (h.dead)
    {
        return Stop::Down;
    }
    return h.free < kFreeSlots ? Stop::Bag : Stop::None;
}

// The current healer is not in the member list: it is off it while it zones. Away for kAway, and then gone.
inline constexpr auto missing(Healer last, const std::chrono::steady_clock::duration unseen) -> Healer
{
    last.here = false;
    if (unseen >= kAway)
    {
        last.job = 0;
    }
    return last;
}

// The healer the party passes to, or 0. The one it already has stays until it is done, also while it is down or away: the drops
// are shared until it is back. A new one: a white mage first, then the lower purse.
inline constexpr auto pick(const std::span<const Healer> party, const std::uint32_t current, const std::uint32_t target) -> std::uint32_t
{
    const Healer* best = nullptr;
    for (const auto& h : party)
    {
        const auto why = stopOf(h, target);
        if (h.id == current && (why == Stop::None || why == Stop::Down || why == Stop::Away))
        {
            return h.id;
        }
        if (why != Stop::None)
        {
            continue;
        }
        const bool whm = h.job == 3;
        if (best == nullptr || (whm != (best->job == 3) ? whm : h.gil != best->gil ? h.gil < best->gil : h.id < best->id))
        {
            best = &h;
        }
    }
    return best != nullptr ? best->id : 0;
}

enum class Answer : std::uint8_t
{
    Leave = 0, // as before this switch
    Lot,
    Pass,
};

// One drop, asked by one member while pick() names a healer that stopOf() does not stop.
struct Drop
{
    bool          healer{};    // the one asking is the healer
    bool          answered{};  // it has lotted or passed
    bool          healerLot{}; // the healer's lot stands. A pass is not one
    bool          otherLot{};  // another member's lot stands
    bool          spare{};     // every member here would sell it
    int           pendingSlots{}; // the healer's lots on other drops, still open
    std::uint32_t pendingGil{};
};

inline constexpr auto answer(const Drop& d, const Healer& h, const std::uint32_t target) -> Answer
{
    if (d.answered || d.otherLot || !d.spare || stopOf(h, target) != Stop::None)
    {
        return Answer::Leave;
    }
    if (d.healer)
    {
        return h.free - d.pendingSlots >= kFreeSlots && !funded(h, target, d.pendingGil) ? Answer::Lot : Answer::Leave;
    }
    return d.healerLot ? Answer::Pass : Answer::Leave;
}

// A drop is one item id in one slot from one moment.
struct Mark
{
    std::uint16_t                         item{};
    std::chrono::steady_clock::time_point at{};

    constexpr auto operator==(const Mark&) const -> bool = default;
};

// ---- The hourly line ----
struct Hour
{
    std::uint32_t items{};
    std::uint64_t gil{};
    std::uint32_t reached{};
};

inline auto hourLine(const Hour& h) -> std::string
{
    return "bots: healer loot hour: " + std::to_string(h.items) + " items passed, about " + std::to_string(h.gil) + " gil, " + std::to_string(h.reached) +
           " healers reached the price of Cure II";
}

} // namespace bots::healerloot
