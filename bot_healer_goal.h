#pragma once

// HEALER_SPELL_GOALS (default false). A white mage at 11+ and a red mage at 14+ save for Cure II before gear. The Dec 22 study:
// 10 of 242 knew it, because it was an ordinary scroll: 30% of the purse, so 2,170 gil in hand for a 650 gil scroll. Here it
// may take all the gil above SHOP_GIL_FLOOR, like Cure. The rows are PARTY_SLEEP_FIX's kind (bot_sleep_fix.h).
// No server types: tests/sellloot_test.cc compiles this header. bot_shop.cpp and bot_ai.cpp are the callers.

#include "bot_sleep_fix.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace bots::healergoal
{

inline constexpr std::uint16_t kCureIi = 2;
inline constexpr std::uint16_t kScroll = 4610;
inline constexpr std::uint32_t kPrice  = 650;

// Place 2: while that nation is first or second in conquest. Place 3: always.
inline constexpr std::array kRows{
    sleepfix::Ranked{ 235, "Sororo", kScroll, kPrice, 2 },
    sleepfix::Ranked{ 240, "Kususu", kScroll, kPrice, 2 },
    sleepfix::Ranked{ 232, "Regine", kScroll, kPrice, 2 },
    sleepfix::Ranked{ 248, "Quelpia", kScroll, kPrice, 3 },
};

inline constexpr auto rowAt(const std::uint16_t zone, const std::string_view vendor) -> const sleepfix::Ranked*
{
    for (const auto& row : kRows)
    {
        if (row.zone == zone && row.vendor == vendor)
        {
            return &row;
        }
    }
    return nullptr;
}

// The jobs that heal a party with it. A paladin keeps its own list.
inline constexpr auto wants(const bool on, const std::uint8_t job) -> bool
{
    return on && (job == 3 || job == 5);
}

inline constexpr auto isGoal(const bool on, const std::uint16_t item) -> bool
{
    return on && item == kScroll;
}

// Every scroll a mage saves up for. A new saving goal goes in here, and its bots stay with their party.
struct Goals
{
    bool sleep{};  // PARTY_SLEEP_FIX
    bool cureIi{}; // HEALER_SPELL_GOALS
};

inline constexpr auto savingGoal(const Goals& on, const std::uint16_t item) -> bool
{
    return (on.sleep && item == sleepfix::kSleepScroll) || isGoal(on.cureIi, item);
}

// A wage walk goes to any zone, between pulls. Nobody in a party starts or goes on with one for a saving goal, whatever was
// earmarked, cached or begun before it joined.
inline constexpr auto wageMayWalk(const Goals& on, const bool inParty, const std::uint16_t item) -> bool
{
    return !(inParty && savingGoal(on, item));
}

// The whole purse above the floor may go on it.
inline constexpr auto canPay(const std::uint32_t aboveFloor, const std::uint32_t price) -> bool
{
    return price != 0 && aboveFloor >= price;
}

// What a mage buys from the ordinary list while it saves: Cure II itself, and otherwise only what costs a tenth of the goal.
// A red mage at 25 may want both; Cure II is the cheaper and comes first, out of Sleep's savings.
inline constexpr auto maySpend(const bool owesCureIi, const bool savesForSleep, const std::uint32_t sleepPrice, const std::uint16_t spell,
                               const std::uint32_t price) -> bool
{
    if (owesCureIi)
    {
        return spell == kCureIi || sleepfix::buyWhileSaving(price, kPrice);
    }
    return !savesForSleep || sleepfix::buyWhileSaving(price, sleepPrice);
}

// Gear, ammunition and medicine wait for the scroll only while it can be had: it is in the bag to be read, or a counter this
// bot would walk to sells it now (in a party: one in this town), and the last walk there did not fail.
struct HoldFacts
{
    bool wants{}; // the job, the level and the switch
    bool known{};
    bool inBag{};
    bool counter{};
    bool resting{}; // a walk to it failed less than kRestMs ago
};

inline constexpr std::int64_t kRestMs = 30LL * 60 * 1000;

inline constexpr auto holds(const HoldFacts& f) -> bool
{
    return f.wants && !f.known && (f.inBag || (f.counter && !f.resting));
}

// Why a shop trip ended: the counter was not reached. Joining a party or a meet is not that.
inline constexpr auto walkFailed(const std::string_view why) -> bool
{
    return why == "no path" || why == "stuck" || why == "too long" || why == "menu";
}

} // namespace bots::healergoal
