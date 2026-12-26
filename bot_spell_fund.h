#pragma once

// Which travel hops a bot may pay for.
//   1. SPELL_FUND_KEEP (default false; acts with PARTY_SLEEP_FIX or HEALER_SPELL_GOALS): none out of what a mage saves for Sleep
//      or Cure II. The trip that buys the scroll never touches its price, whatever else holds.
//   2. HOP_PURSE_CAP (default false): one hop costs at most half the purse at that point of the plan. Every bot.
// The planner plans as always. Only a plan with a refused hop is searched once more without such hops, and that road is taken
// when its real time is inside roadLimit. Otherwise the first plan stands.
// No server types: tests/spellfund_test.cc compiles this header. bot_route.cpp and bot_shop.cpp are the callers.

#include "bot_cohesion.h"
#include "bot_healer_loot.h"
#include "bot_party_local.h"
#include "bot_pull_cap.h"
#include "bot_sleep_fix.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string_view>

namespace bots::spellfund
{

// ---- Real time ----
// The planner prices a zone line at 2-4 minutes. Live it takes a median of 8, 10 at the 75th percentile and 11 at the 90th
// (bot_camp_reach.h kHopWalkFixMs, 63 finished crossings): bots fight, rest and wait on the way. The module keeps no times
// for single lines, so every line on foot counts 10. Rides, warps and mounted lines keep the planner's time.
inline constexpr float kLineSec = 10.0f * 60.0f;

inline constexpr auto realSeconds(const bool walkedLine, const float planned) -> float
{
    return walkedLine ? std::max(planned, kLineSec) : planned;
}

inline constexpr float kSoloExtraSec = 30.0f * 60.0f; // a saver earns about 100 gil an hour: a 500 gil warp is worth the walk
inline constexpr float kMeetExtraSec = 15.0f * 60.0f;

// The longest road without the hop, in real time.
struct RoadFacts
{
    float                paidSec{}; // the plan in hand
    bool                 meet{};
    std::optional<float> partySec{}; // in a party: what is left of its clock. How much longer than the paid road does not matter
    std::optional<float> walkSec{};  // what is left of the walk's own clock: MOVE_HOP_MINUTES, a shop trip's end
};

inline constexpr auto roadLimit(const RoadFacts& f) -> float
{
    const auto limit = f.partySec ? *f.partySec : f.paidSec + (f.meet ? kMeetExtraSec : kSoloExtraSec);
    return f.walkSec ? std::min(limit, *f.walkSec) : limit;
}

struct Limits
{
    bool          saves{};
    std::uint32_t spare{};     // the purse above what the spells cost: not savings
    bool          ferryOk{};   // the plan in hand has a dearer refused hop, so a ferry is no worse
    bool          halfPurse{}; // HOP_PURSE_CAP
    std::uint32_t purse{};     // at the start of the plan
};

// before: what the plan paid ahead of this hop.
inline constexpr auto refuses(const Limits& l, const bool ferry, const std::uint32_t price, const std::uint32_t before) -> bool
{
    if (price == 0)
    {
        return false;
    }
    if (l.saves && before + price > l.spare && !(ferry && l.ferryOk))
    {
        return true;
    }
    const auto left = l.purse > before ? l.purse - before : 0u;
    return l.halfPurse && !ferry && static_cast<std::uint64_t>(price) * 2 > left;
}

struct PaidHop
{
    bool          ferry{};
    std::uint32_t gil{};
};

struct Verdict
{
    std::uint32_t refused{}; // gil of the hops this bot should not pay
    bool          dearer{};  // one of them is not a ferry
};

inline constexpr auto judge(const Limits& l, const std::span<const PaidHop> hops) -> Verdict
{
    Verdict       out;
    std::uint32_t before = 0;
    for (const auto& hop : hops)
    {
        if (refuses(l, hop.ferry, hop.gil, before))
        {
            out.refused += hop.gil;
            out.dearer = out.dearer || !hop.ferry;
        }
        before += hop.gil;
    }
    return out;
}

// ---- Who saves ----
struct Goals
{
    bool          sleep{};
    bool          cureIi{};
    std::uint32_t floor{};
    double        shopPrice{ 1.0 };
};

inline constexpr auto need(const Goals& g) -> std::uint32_t
{
    std::uint32_t gil = 0;
    if (g.cureIi)
    {
        gil += healerloot::targetGil(g.floor, g.shopPrice);
    }
    if (g.sleep)
    {
        gil += sleepfix::sleepNeed(healerloot::noFamePrice(sleepfix::kSleepPrice, g.shopPrice));
    }
    return gil;
}

inline constexpr auto goalName(const Goals& g) -> std::string_view
{
    return g.cureIi ? (g.sleep ? "Cure II and Sleep" : "Cure II") : "Sleep";
}

// ---- When it may pay after all ----
enum class Why : std::uint8_t
{
    Saves = 0, // it may not
    Player,  // a real player takes part
    NoClock, // somebody waits, and how long is not known here
    NoTime,  // the party's clock has run out
    Needed,  // the leader's way back: nobody pulls without it
    Stuck,
    RoadFailed,
    NoRoad, // found by the search, never by exempt()
};

inline constexpr auto whyName(const Why why) -> std::string_view
{
    switch (why)
    {
        case Why::Player:
            return "with a real player";
        case Why::NoClock:
            return "no known party clock";
        case Why::NoTime:
            return "the party waits no longer";
        case Why::Needed:
            return "the camp waits for its leader";
        case Why::Stuck:
            return "stuck";
        case Why::RoadFailed:
            return "the free road failed";
        case Why::NoRoad:
            return "no free road in time";
        case Why::Saves:
            break;
    }
    return "saves";
}

// How long a party goes on without this bot. Every clock is the module's own.
struct ClockFacts
{
    bool         leader{};
    std::int64_t apartMs{};   // a member: since its leader first saw it away. The leader: the longest of its members
    bool         odd{};       // the leader is away from members who stand together
    std::int64_t oddMs{};
    bool         walk{};      // a head-out (25 min) or the way back after a death (10) is running
    std::int64_t walkLeftMs{};
    bool         tooFew{};    // under the minimum at camp
    std::int64_t tooFewMs{};
};

inline auto clockLeftMs(const ClockFacts& f) -> std::int64_t
{
    auto left = f.leader && f.odd ? partylocal::kLeaderWalksCapMs - f.oddMs : partylocal::kApartKickMs - f.apartMs;
    if (f.walk)
    {
        left = std::min(left, f.walkLeftMs);
    }
    if (f.tooFew)
    {
        // This bot is on the way, so the longer of the two break-up clocks counts.
        left = std::min(left, pullcap::kTooFewWayCapMs - f.tooFewMs);
    }
    return std::max<std::int64_t>(left, 0);
}

// Nobody pulls until the leader is back: too few at camp for the lead to pass on, or PARTY_COHESION off. atCamp: members
// there, the leader not among them (cohesion::kMinAtCamp).
inline constexpr auto leaderNeeded(const bool leader, const bool campWaits, const int atCamp, const bool cohesion) -> bool
{
    return leader && campWaits && (!cohesion || atCamp < cohesion::kMinAtCamp);
}

struct TripFacts
{
    std::string_view label;
    bool             player{};     // a real player leads it or is in its party
    bool             inParty{};
    bool             clockKnown{}; // inParty: clockLeftMs has an answer
    std::int64_t     leftMs{};
    bool             needed{};     // leaderNeeded
    bool             stuck{};      // this walk already failed a hop or walked out of a dead end
    bool             roadFailed{}; // a free road to this goal failed less than kFailedMs ago
};

// Somebody outside the party waits at the other end, or the ride has a plan of its own.
inline constexpr auto helpLabel(const std::string_view what) -> bool
{
    return what == "hunt help" || what == "subhelp" || what == "kazham";
}

// A walk for a party. "party" is the way to a meet: before the bot has a party, nobody waits for it.
inline constexpr auto partyLabel(const std::string_view what) -> bool
{
    return what == "party" || what == "pfollow" || what == "follow" || what == "camp" || what == "recruit" || helpLabel(what);
}

inline constexpr auto exempt(const TripFacts& f) -> Why
{
    if (f.player)
    {
        return Why::Player;
    }
    if (helpLabel(f.label) || (f.inParty ? !f.clockKnown : partyLabel(f.label) && f.label != "party"))
    {
        return Why::NoClock;
    }
    if (f.inParty && f.leftMs <= 0)
    {
        return Why::NoTime;
    }
    if (f.inParty && f.needed)
    {
        return Why::Needed;
    }
    if (f.stuck)
    {
        return Why::Stuck;
    }
    return f.roadFailed ? Why::RoadFailed : Why::Saves;
}

// Free roads that failed this bot: a death, a rescue, or a walk that gave up. The next trip there may pay.
inline constexpr std::int64_t kFailedMs = 60LL * 60 * 1000;

struct FailedRoads
{
    std::map<std::uint16_t, std::int64_t> at; // goal zone -> when

    void note(const std::uint16_t goal, const std::int64_t now)
    {
        std::erase_if(at, [now](const auto& row) { return now - row.second >= kFailedMs; });
        at[goal] = now;
    }
    [[nodiscard]] auto lately(const std::uint16_t goal, const std::int64_t now) const -> bool
    {
        const auto it = at.find(goal);
        return it != at.end() && now - it->second < kFailedMs;
    }
};

} // namespace bots::spellfund
