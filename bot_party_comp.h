#pragma once

// S415 R25 (PARTY_LOCAL_FIRST). Party composition: who counts as a healer, the pull cap for a party without one (or
// with only a low-level one and a melee tank), the recruit seat kept for a healer, and the head-out hold. No server
// types: tests/party_comp_test.cc compiles this header alone.
//
// - Healer: a member (bot, player or trust) whose MAIN job casts Cure at its level: WHM 1, RDM 3, PLD 5, SCH 5.
//   Jobs are the xi::Job numbers (WAR 1 ... RUN 22), read from the member's actual main job.
// - Cap (bot_pull.cpp pullLevels): no healer: pulls up to the present average (avg + 0); the only healers at level
//   kLowHealerTop or under and a melee tank (the tank mainTank would pick cannot cure): avg + 1. Otherwise none.
// - Recruit (bot_module.cpp formParties): a party with no healer looks for one first (local, then the far bands under
//   the far cap); the last open seat (kFullParty - 1 members) is kept for a healer.
// - Head-out (bot_ai.cpp startHeadOut): a party with no healer does not head out while it has recruited for less than
//   kHealerWaitSec; after that it goes, capped (the cap above), and keeps recruiting one.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace bots::partycomp
{

inline constexpr std::uint8_t kWAR = 1;
inline constexpr std::uint8_t kWHM = 3;
inline constexpr std::uint8_t kRDM = 5;
inline constexpr std::uint8_t kPLD = 7;
inline constexpr std::uint8_t kNIN = 13;
inline constexpr std::uint8_t kSCH = 20;
inline constexpr std::uint8_t kRUN = 22;

inline constexpr int          kFullParty     = 6;
inline constexpr int          kLowHealerTop  = 12;      // a healer at this level or under is "low"
inline constexpr std::int64_t kHealerWaitSec = 10 * 60; // a forming party waits this long for a healer before leaving

// The level a main job learns Cure (0: never).
inline auto cureLevel(const std::uint8_t job) -> int
{
    switch (job)
    {
        case kWHM: return 1;
        case kRDM: return 3;
        case kPLD:
        case kSCH: return 5;
        default: return 0;
    }
}

inline auto castsCureAt(const std::uint8_t job, const int level) -> bool
{
    const int at = cureLevel(job);
    return at > 0 && level >= at;
}

// mainTank's order: PLD, then NIN/RUN, then WAR; 0 is not a tank.
inline auto tankRank(const std::uint8_t job) -> int
{
    switch (job)
    {
        case kPLD: return 3;
        case kNIN:
        case kRUN: return 2;
        case kWAR: return 1;
        default: return 0;
    }
}

struct Member
{
    std::uint8_t job{};
    int          level{};
    // S415 R26: counts as a healer only when true. The composition cap and its log pass "alive and standing at camp"
    // (bot_pull.cpp standsAtCamp), so a dead healer or one still on its way does not lift the cap. Recruit and head-out
    // keep counting every member (true).
    bool         healerHere{ true };
};

struct Comp
{
    bool healer{};      // someone casts Cure at its level
    int  healerTop{};   // the highest such member's level (0: none)
    bool meleeTank{};   // the tank mainTank would pick cannot cure
    int  members{};
};

inline auto compOf(const std::vector<Member>& members) -> Comp
{
    Comp         out;
    const Member* tank = nullptr;
    for (const auto& m : members)
    {
        ++out.members;
        if (m.healerHere && castsCureAt(m.job, m.level))
        {
            out.healer    = true;
            out.healerTop = std::max(out.healerTop, m.level);
        }
        const int rank = tankRank(m.job);
        if (rank > 0 && (tank == nullptr || rank > tankRank(tank->job) || (rank == tankRank(tank->job) && m.level > tank->level)))
        {
            tank = &m;
        }
    }
    out.meleeTank = tank != nullptr && !castsCureAt(tank->job, tank->level);
    return out;
}

enum class CapWhy : std::uint8_t
{
    None,
    NoHealer,
    LowHealer,
};

// Levels above the present average the party may pull (nullopt: no composition cap).
inline auto healerCapOver(const Comp& c) -> std::optional<int>
{
    if (!c.healer)
    {
        return 0;
    }
    if (c.healerTop <= kLowHealerTop && c.meleeTank)
    {
        return 1;
    }
    return std::nullopt;
}

inline auto capWhy(const Comp& c) -> CapWhy
{
    if (!c.healer)
    {
        return CapWhy::NoHealer;
    }
    return healerCapOver(c).has_value() ? CapWhy::LowHealer : CapWhy::None;
}

// The highest mob level allowed by the composition cap: the present average (the whole party's when nobody is at
// camp yet) plus the over. nullopt: no cap.
inline auto healerCapTop(const std::optional<int> over, const int presentAvg, const int avgAll) -> std::optional<int>
{
    if (!over)
    {
        return std::nullopt;
    }
    return (presentAvg > 0 ? presentAvg : avgAll) + *over;
}

// The recruit pass looks for a healer before any other role.
inline auto healerFirst(const Comp& c) -> bool
{
    return !c.healer;
}

// The last open seat is a healer's: a non-healer is not invited into it.
inline auto seatHeldForHealer(const Comp& c, const int count) -> bool
{
    return !c.healer && count >= kFullParty - 1 && count < kFullParty;
}

// A forming party with no healer waits (up to kHealerWaitSec of recruiting) before it heads out.
inline auto headOutWaitsForHealer(const Comp& c, const std::int64_t recruitingSec) -> bool
{
    return !c.healer && recruitingSec < kHealerWaitSec;
}

} // namespace bots::partycomp
