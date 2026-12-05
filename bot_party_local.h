#pragma once

// S415 R15. PARTY_LOCAL_FIRST (default off): parties fill from bots already near the leader, head out with the
// members who are here, drop a member who cannot arrive, and use the wait. Plus the party fight counter (logging
// only, no switch). No server types: tests/party_local_test.cc compiles this header alone.
//
// What each part is for (bot_module.cpp formParties, bot_ai.cpp startHeadOut / think, bot_pull.cpp):
// - localRecruit / farSeatOpen: a candidate in the leader's zone, the camp (recruit) zone or one of the band's meet
//   zones is local and is taken first; at most kMaxFar members of a party come from anywhere else.
// - WalkTrouble: every "stuck going to", "route failed" and "stalled at" line of a bot, merged within 5 s (one
//   incident logs two or three of them in the same tick). A far candidate with trouble in the last 10 minutes is
//   not invited; an apart member with two incidents since it went apart is dropped.
// - localHeadOut: three or more members in the leader's zone head out (full at once, short after
//   kShortWaitSec of recruiting); apart members follow to the camp.
// - apartDrop: the hopeless-member rule, kApartKick stays the upper bound for everyone.
// - meetSoloOk: what a waiting member may fight near the meet.
// - PartyFights: pulls, kills and parties fighting per minute and per hour.

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bots::partylocal
{

// ---- 1. Recruit local first ----

inline constexpr int kMaxFar = 2;

// A zone of 0 is "none" and never matches.
inline auto localRecruit(const std::uint16_t candZone, const std::uint16_t leaderZone, const std::uint16_t campZone, const std::uint16_t meetTown,
                         const std::uint16_t meetDoor, const std::uint16_t meetDoor2) -> bool
{
    if (candZone == 0)
    {
        return false;
    }
    return candZone == leaderZone || candZone == campZone || candZone == meetTown || candZone == meetDoor || candZone == meetDoor2;
}

// farMembers: members (not the leader) standing outside the local zones now. One more far invite is allowed while
// that count is under maxFar.
inline auto farSeatOpen(const int farMembers, const int maxFar = kMaxFar) -> bool
{
    return farMembers < maxFar;
}

// ---- Walk trouble (stuck / route failed / stalled at) ----

inline constexpr std::int64_t kTroubleMergeMs  = 5'000;          // lines this close are one incident
inline constexpr std::int64_t kTroubleRecentMs = 10LL * 60'000;  // a far candidate with an incident this recent is skipped
inline constexpr std::size_t  kTroubleKeep     = 8;

struct WalkTrouble
{
    std::vector<std::int64_t> at; // incident start times, oldest first, at most kTroubleKeep
};

inline void troubleNote(WalkTrouble& row, const std::int64_t nowMs)
{
    if (!row.at.empty() && nowMs - row.at.back() < kTroubleMergeMs && nowMs >= row.at.back())
    {
        return;
    }
    row.at.push_back(nowMs);
    if (row.at.size() > kTroubleKeep)
    {
        row.at.erase(row.at.begin(), row.at.begin() + static_cast<std::ptrdiff_t>(row.at.size() - kTroubleKeep));
    }
}

// Incidents at or after sinceMs.
inline auto troubleCount(const WalkTrouble& row, const std::int64_t sinceMs) -> int
{
    return static_cast<int>(std::ranges::count_if(row.at, [&](const std::int64_t t) { return t >= sinceMs; }));
}

inline auto troubleRecent(const WalkTrouble& row, const std::int64_t nowMs, const std::int64_t windowMs = kTroubleRecentMs) -> bool
{
    return !row.at.empty() && nowMs - row.at.back() <= windowMs;
}

// One table for the process (the route, move and AI files all write it). Rows older than an hour are pruned on
// a write now and then.
inline auto walkTroubles() -> std::unordered_map<std::uint32_t, WalkTrouble>&
{
    static std::unordered_map<std::uint32_t, WalkTrouble> rows;
    return rows;
}

inline void noteWalkTrouble(const std::uint32_t charId, const std::int64_t nowMs)
{
    auto& rows = walkTroubles();
    troubleNote(rows[charId], nowMs);
    static std::int64_t prunedAt = 0;
    if (nowMs - prunedAt > 10LL * 60'000)
    {
        prunedAt = nowMs;
        std::erase_if(rows, [&](const auto& row) { return row.second.at.empty() || nowMs - row.second.at.back() > 60LL * 60'000; });
    }
}

inline auto walkTroubleCount(const std::uint32_t charId, const std::int64_t sinceMs) -> int
{
    const auto& rows = walkTroubles();
    const auto  it   = rows.find(charId);
    return it == rows.end() ? 0 : troubleCount(it->second, sinceMs);
}

inline auto walkTroubledRecently(const std::uint32_t charId, const std::int64_t nowMs) -> bool
{
    const auto& rows = walkTroubles();
    const auto  it   = rows.find(charId);
    return it != rows.end() && troubleRecent(it->second, nowMs);
}

// North Gustaberg: the line to Konschtat (z2y6) is on the western terrace (y 38..52). From the lowland (y about
// -3..3) or the upper plateau (y 97..100) the planner's walk to it stalls (JOB_S415_R12_NOTES.md).
inline auto ngOffTerrace(const float y) -> bool
{
    return y < 25.0f || y > 70.0f;
}

// ---- 2. Head out with who's here ----

inline constexpr int          kHereToGo     = 3;
inline constexpr std::int64_t kShortWaitSec = 120; // a short party recruits this long before it leaves with who's here

struct HeadOutFacts
{
    bool         full{};
    int          here{};          // members (leader included) in the leader's zone, real players included
    std::int64_t recruitingSec{}; // since the recruit row began
};

// True: leave now with who's here; apart members follow to the camp. False: the old rule (a full party with
// everyone in the zone; apart members block).
inline auto localHeadOut(const HeadOutFacts& facts) -> bool
{
    if (facts.here < kHereToGo)
    {
        return false;
    }
    return facts.full || facts.recruitingSec >= kShortWaitSec;
}

// ---- 3. Drop the hopeless sooner ----

inline constexpr std::int64_t kApartKickMs     = 15LL * 60'000; // bot_ai.cpp kApartKick, the upper bound
inline constexpr std::int64_t kNoProgressMs    = 5LL * 60'000;
inline constexpr int          kStuckIncidents  = 2;

enum class ApartDrop : std::uint8_t
{
    Keep = 0,
    Stuck,      // two walk incidents since it went apart
    NoProgress, // no zone change in five minutes
    Timeout,    // kApartKick, with the switch on or off
};

struct ApartFacts
{
    std::int64_t apartMs{};     // how long this member has been apart
    std::int64_t sinceZoneMs{}; // since its zone last changed (or since it went apart)
    int          incidents{};   // walk incidents since it went apart
};

inline auto apartDrop(const ApartFacts& facts, const bool localFirst) -> ApartDrop
{
    if (facts.apartMs >= kApartKickMs)
    {
        return ApartDrop::Timeout;
    }
    if (!localFirst)
    {
        return ApartDrop::Keep;
    }
    if (facts.incidents >= kStuckIncidents)
    {
        return ApartDrop::Stuck;
    }
    if (facts.sinceZoneMs >= kNoProgressMs)
    {
        return ApartDrop::NoProgress;
    }
    return ApartDrop::Keep;
}

// ---- 4. Solo near the meet while the party waits ----

inline constexpr float kMeetSoloRange = 60.0f;
inline constexpr int   kMeetSoloLevel = 10;

// easyOrDecent: the mob checks Easy Prey or Decent Challenge to this bot.
inline auto meetSoloOk(const int level, const bool easyOrDecent, const float fromMeet) -> bool
{
    return level >= kMeetSoloLevel && easyOrDecent && fromMeet <= kMeetSoloRange;
}

// ---- 5. Party fight counter ----

inline constexpr std::int64_t kKillDedupMs = 60'000; // a mob id counted as a kill is not counted again this soon

struct FightWindow
{
    std::int64_t           pulls{};
    std::int64_t           kills{};
    std::int64_t           meetSolos{};
    std::set<std::uint32_t> parties; // party ids that pulled, killed or were engaged
};

struct PartyFights
{
    FightWindow                            minute;
    FightWindow                            hour;
    double                                 partiedBotMinutes{}; // this hour
    int                                    minutes{};           // minute lines folded into this hour
    std::map<std::uint32_t, std::int64_t>  killedAt;            // mob id -> when its kill was counted
};

inline auto partyFights() -> PartyFights&
{
    static PartyFights tally;
    return tally;
}

inline void addParty(PartyFights& t, const std::uint32_t partyId)
{
    if (partyId != 0)
    {
        t.minute.parties.insert(partyId);
        t.hour.parties.insert(partyId);
    }
}

inline void notePull(PartyFights& t, const std::uint32_t partyId)
{
    ++t.minute.pulls;
    ++t.hour.pulls;
    addParty(t, partyId);
}

inline void noteEngaged(PartyFights& t, const std::uint32_t partyId)
{
    addParty(t, partyId);
}

inline void noteMeetSolo(PartyFights& t, const std::uint32_t partyId)
{
    ++t.minute.meetSolos;
    ++t.hour.meetSolos;
    addParty(t, partyId);
}

// True when this is a new kill (counted). Several members see the same death; only the first counts.
inline auto noteKill(PartyFights& t, const std::uint32_t partyId, const std::uint32_t mobId, const std::int64_t nowMs) -> bool
{
    if (mobId == 0)
    {
        return false;
    }
    if (const auto it = t.killedAt.find(mobId); it != t.killedAt.end() && nowMs - it->second < kKillDedupMs && nowMs >= it->second)
    {
        return false;
    }
    std::erase_if(t.killedAt, [&](const auto& row) { return nowMs - row.second >= kKillDedupMs; });
    t.killedAt[mobId] = nowMs;
    ++t.minute.kills;
    ++t.hour.kills;
    addParty(t, partyId);
    return true;
}

struct MinuteReport
{
    FightWindow minute;
    bool        hourDue{};
    FightWindow hour;
    double      partiedBotHours{};
};

// Called once a minute with the partied bots online now. Returns the minute's window (and the hour's every
// 60th call) and starts the next one.
inline auto takeMinute(PartyFights& t, const int partiedBots) -> MinuteReport
{
    MinuteReport out;
    out.minute = std::move(t.minute);
    t.minute   = {};
    t.partiedBotMinutes += static_cast<double>(std::max(0, partiedBots));
    ++t.minutes;
    if (t.minutes >= 60)
    {
        out.hourDue         = true;
        out.hour            = std::move(t.hour);
        out.partiedBotHours = t.partiedBotMinutes / 60.0;
        t.hour              = {};
        t.partiedBotMinutes = 0.0;
        t.minutes           = 0;
    }
    return out;
}

// PARTY_LOCAL_FIRST's own counts for the minute line. Only written with the switch on.
struct LocalStats
{
    std::int64_t localInvites{};
    std::int64_t farInvites{};
    std::int64_t farCapped{};  // a party pass that would have looked past its local zones, at kMaxFar far members
    std::set<std::uint32_t> farStalled; // far candidates skipped (char ids): walk trouble in the last 10 minutes
    std::set<std::uint32_t> farRoad;    // far candidates skipped (char ids): no clean line toward the party
    std::int64_t headOuts{};   // "heads out with N of M here"
    std::int64_t drops{};      // "can't reach"

    [[nodiscard]] auto any() const -> bool
    {
        return localInvites + farInvites + farCapped + headOuts + drops > 0 || !farStalled.empty() || !farRoad.empty();
    }
};

inline auto localStats() -> LocalStats&
{
    static LocalStats stats;
    return stats;
}

inline auto takeLocalStats() -> LocalStats
{
    auto out     = std::move(localStats());
    localStats() = {};
    return out;
}

inline auto perBotHour(const std::int64_t count, const double botHours) -> double
{
    return botHours > 0.0 ? static_cast<double>(count) / botHours : 0.0;
}

} // namespace bots::partylocal
