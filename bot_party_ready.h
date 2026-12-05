#pragma once

// S415 R23. The party's ready check before every pull, the healer's MP pacing, and the linking-pack rule. No server
// types: tests/party_ready_test.cc compiles this header alone. All of it is read only with PARTY_LOCAL_FIRST on.
//
// - Ready check (bot_pull.cpp waitingOn, every pull, not only after a heavy one): every healer present (a member
//   whose job casts Cure: WHM, RDM, SCH, PLD, and the party's healer) at kHealerFloorMPP or more MP, the main tank at
//   kTankFloorHPP or more HP, and nobody fresh at camp: a member who was dead or out of the camp zone (a homepoint,
//   a zone-in, a new member) counts as arrived when it next stands at camp and settles kSettleMs; a new camp settles
//   kNewCampSettleMs after the party first gathers there. Current bars, not the projection the older waits use.
//   A failed MP/HP floor kneels the party (the R19 rest machinery); the whole hold is capped at kRestCapMs.
// - Healer dry (Outbound): a healer under kHealerOutMPP or short of its cheapest Cure ends the pull on its way out.
// - Cure pacing: a low-level main healer (under kLowHealerLevel) cures a member at 50% or more with its cheapest Cure,
//   and keeps its MP for cures (WHM: Dia only at kEnfeebleMPP or more, no Slow/Paralyze; RDM: debuffs and nukes only
//   at kEnfeebleMPP or more).
// - Linking packs (pickTarget): a mob with a roaming camp-mate that would link (linkBeside's test) is skipped by a
//   party with fewer than six present; a full party counts the pack as (1 + linkers) x level against its top pull level.

#include <cstdint>
#include <string>
#include <vector>

namespace bots::partyready
{

inline constexpr int          kHealerFloorMPP   = 60;
inline constexpr int          kTankFloorHPP     = 80;
inline constexpr std::int64_t kSettleMs         = 30 * 1000;
inline constexpr std::int64_t kNewCampSettleMs  = 45 * 1000;
inline constexpr std::int64_t kReadyCapMs       = 5 * 60 * 1000; // the R19 rest cap
inline constexpr int          kHealerOutMPP     = 15;
inline constexpr int          kLowHealerLevel   = 30;
inline constexpr int          kEnfeebleMPP      = 70;
inline constexpr int          kFullParty        = 6;

// ---- Arrival at camp ----

// away: dead or out of the camp zone since it last stood at camp (or never seen). since: when it arrived.
struct Arrival
{
    bool         away{ true };
    std::int64_t since{};
};

// gone: dead, or not in the camp zone. atCamp: standing within the gather range of the camp.
inline void noteArrival(Arrival& a, const bool gone, const bool atCamp, const std::int64_t now)
{
    if (gone)
    {
        a.away = true;
        return;
    }
    if (a.away && atCamp)
    {
        a.away  = false;
        a.since = now;
    }
}

// ms left before this member is settled at camp; 0 settled; -1 not back at camp yet.
inline auto settleLeft(const Arrival& a, const std::int64_t now) -> std::int64_t
{
    if (a.away)
    {
        return -1;
    }
    const auto left = a.since + kSettleMs - now;
    return left > 0 ? left : 0;
}

// The cap ran out on a member who is still on the way or settling: treat it as settled.
inline void settleNow(Arrival& a, const std::int64_t now)
{
    a.away  = false;
    a.since = now - kSettleMs;
}

// A new camp: the first moment at least half the party (rounded up, at least one) stands at it. 0: not yet.
inline auto campGathered(const std::int64_t campAt, const int present, const int size, const std::int64_t now) -> std::int64_t
{
    if (campAt != 0)
    {
        return campAt;
    }
    const int need = size <= 1 ? 1 : (size + 1) / 2;
    return present >= need ? now : 0;
}

// ms left of the new camp's settle; kNewCampSettleMs while not gathered yet.
inline auto campLeft(const std::int64_t campAt, const std::int64_t now) -> std::int64_t
{
    if (campAt == 0)
    {
        return kNewCampSettleMs;
    }
    const auto left = campAt + kNewCampSettleMs - now;
    return left > 0 ? left : 0;
}

// ---- Ready check ----

struct ReadyMember
{
    std::string  name;
    bool         healer{}; // its job casts Cure
    bool         tank{};   // the main tank
    int          hpp{ 100 };
    int          mpp{ 100 };
    bool         hasMP{ true };
    bool         dead{};
    bool         weak{};
    std::int64_t settle{}; // settleLeft
};

enum class Hold : std::uint8_t
{
    None,
    Dead,
    Weak,
    NewCamp,
    NotAtCamp,
    Settling,
    HealerMP,
    TankHP,
};

struct Verdict
{
    Hold         hold{ Hold::None };
    std::size_t  who{};   // index into the members (not for None/NewCamp)
    int          value{}; // the bar for HealerMP/TankHP
    std::int64_t left{};  // ms for NewCamp/Settling
};

// The holds that kneel the party (the R19 rest machinery).
inline auto kneels(const Hold h) -> bool
{
    return h == Hold::HealerMP || h == Hold::TankHP;
}

// The first reason the party is not ready for a pull, in this order: a death, weakness, a new camp still settling,
// a member not back at camp, a member still settling, a healer under the MP floor, the tank under the HP floor.
inline auto readyCheck(const std::vector<ReadyMember>& members, const std::int64_t campLeftMs) -> Verdict
{
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].dead)
        {
            return { Hold::Dead, i, 0, 0 };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].weak)
        {
            return { Hold::Weak, i, 0, 0 };
        }
    }
    if (campLeftMs > 0)
    {
        return { Hold::NewCamp, 0, 0, campLeftMs };
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].settle < 0)
        {
            return { Hold::NotAtCamp, i, 0, 0 };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].settle > 0)
        {
            return { Hold::Settling, i, 0, members[i].settle };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].healer && members[i].hasMP && members[i].mpp < kHealerFloorMPP)
        {
            return { Hold::HealerMP, i, members[i].mpp, 0 };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].tank && members[i].hpp < kTankFloorHPP)
        {
            return { Hold::TankHP, i, members[i].hpp, 0 };
        }
    }
    return {};
}

// The ready hold's cap clock (the R19 rest cap): since 0 = not started. Over when the cap has run out.
inline auto readyClock(const std::int64_t since, const std::int64_t now) -> std::int64_t
{
    return since == 0 ? now : since;
}

inline auto readyCapped(const std::int64_t since, const std::int64_t now) -> bool
{
    return since != 0 && now - since >= kReadyCapMs;
}

// ---- Healer pacing ----

// A healer this low ends a pull on its way out: under kHealerOutMPP, or short of its cheapest Cure (cureCost 0: none known).
inline auto healerDry(const int mpp, const int mp, const int cureCost) -> bool
{
    return mpp < kHealerOutMPP || (cureCost > 0 && mp < cureCost);
}

// HP a cure is chosen to cover. Before R23 (and above kLowHealerLevel, or under 50% HP): half the missing HP at 50% or
// more, 70% of it below. A low-level main healer covers 1 at 50% or more, so the cheapest Cure is chosen.
inline auto cureNeed(const int hpp, const int missing, const bool lowPace) -> int
{
    if (lowPace && hpp >= 50)
    {
        return missing > 0 ? 1 : 0;
    }
    return hpp >= 50 ? (missing + 1) / 2 : missing * 7 / 10;
}

// The low-level pacing applies: switch on, the party's main healer, under kLowHealerLevel.
inline auto lowPace(const bool on, const bool mainHealer, const int level) -> bool
{
    return on && mainHealer && level < kLowHealerLevel;
}

// A paced healer's enfeebles (WHM Dia, RDM debuffs and nukes) wait for kEnfeebleMPP.
inline auto enfeebleOk(const bool paced, const int mpp) -> bool
{
    return !paced || mpp >= kEnfeebleMPP;
}

// ---- Linking packs ----

enum class LinkRule : std::uint8_t
{
    Ok,
    Short, // fewer than six present: no linking pack
    Band,  // a full party: the pack's (count x level) is over its top pull level
};

// linkers: roaming camp-mates that would link (linkBeside's test, counted). maxPull: the party's top pull level.
inline auto linkRule(const int present, const int linkers, const int mobLevel, const int maxPull) -> LinkRule
{
    if (linkers <= 0)
    {
        return LinkRule::Ok;
    }
    if (present < kFullParty)
    {
        return LinkRule::Short;
    }
    return (1 + linkers) * mobLevel > maxPull ? LinkRule::Band : LinkRule::Ok;
}

} // namespace bots::partyready
