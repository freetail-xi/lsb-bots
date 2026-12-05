#pragma once

// S415 R15. PARTY_LOCAL_FIRST (default off): parties fill from bots already near the leader, head out with the
// members who are here, drop a member who cannot arrive, and use the wait. Plus the party fight counter (logging
// only, no switch). No server types: tests/party_local_test.cc compiles this header alone.
//
// What each part is for (bot_module.cpp formParties, bot_ai.cpp startHeadOut / think, bot_pull.cpp):
// - localRecruit / farSeatOpen: a candidate in the leader's zone, the camp (recruit) zone or one of the band's meet
//   zones is local and is taken first; at most kMaxFar members of a party come from anywhere else.
// - WalkTrouble: every "stuck going to", "route failed" and "stalled at" line of a bot, merged within 30 s either
//   way (one incident logs two or three of them, from clocks a few ms apart and timers seconds apart; R16). A far candidate with trouble in the last 10 minutes is
//   not invited; an apart member with two incidents since it went apart is dropped.
// - localHeadOut: three or more members in the leader's zone head out (full at once, short after
//   kShortWaitSec of recruiting); apart members follow to the camp.
// - apartDrop: the hopeless-member rule, kApartKick stays the upper bound for everyone.
// - meetSoloOk: what a waiting member may fight near the meet.
// - PartyFights: pulls, kills and parties fighting per minute and per hour (meet fights and their kills apart).
// R16: dropHeld (a dropped member is not invited back by that leader for 10 min), InviteOrigin (far is decided at
// invite time), headOutPending (no meet fight while any head-out trigger is up), apartCheckRuns (the apart check
// keeps running after a head-out with apart members), pruneLocalTables (age bound, once a minute).

#include <algorithm>
#include <cstdint>
#include <cstdlib>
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

using PairKey = std::pair<std::uint32_t, std::uint32_t>; // (leader, member)

// R16 (6): where each member was invited from. "Far" is decided at invite time, so a member crossing a zone line
// (no zone now) or one that has since arrived still holds its far seat. A member with no row (a real player, an
// invite from before the switch) is far when zoning or standing outside the local zones now.
inline constexpr std::int64_t kOriginKeepMs = 2LL * 60 * 60'000;

struct InviteOrigin
{
    bool         far{};
    std::int64_t atMs{};
};

inline auto inviteOrigins() -> std::map<PairKey, InviteOrigin>&
{
    static std::map<PairKey, InviteOrigin> rows;
    return rows;
}

inline void noteInviteOrigin(const std::uint32_t leaderId, const std::uint32_t memberId, const bool far, const std::int64_t nowMs)
{
    inviteOrigins()[{ leaderId, memberId }] = InviteOrigin{ far, nowMs };
}

inline auto memberFar(const InviteOrigin* row, const bool zoning, const bool localNow) -> bool
{
    if (row != nullptr)
    {
        return row->far;
    }
    return zoning || !localNow;
}

inline auto memberFar(const std::uint32_t leaderId, const std::uint32_t memberId, const bool zoning, const bool localNow) -> bool
{
    const auto& rows = inviteOrigins();
    const auto  it   = rows.find({ leaderId, memberId });
    return memberFar(it == rows.end() ? nullptr : &it->second, zoning, localNow);
}

// R16 (1): a member a leader dropped (can't reach, never reached) is not invited back by that leader for this long,
// local or far. Without it the same stuck bot was the first candidate again on the next pass.
inline constexpr std::int64_t kDropHoldMs = 10LL * 60'000;

inline auto dropHolds() -> std::map<PairKey, std::int64_t>&
{
    static std::map<PairKey, std::int64_t> rows;
    return rows;
}

inline void holdDropped(const std::uint32_t leaderId, const std::uint32_t memberId, const std::int64_t nowMs)
{
    dropHolds()[{ leaderId, memberId }] = nowMs;
    inviteOrigins().erase({ leaderId, memberId });
}

inline auto dropHeld(const std::uint32_t leaderId, const std::uint32_t memberId, const std::int64_t nowMs) -> bool
{
    const auto& rows = dropHolds();
    const auto  it   = rows.find({ leaderId, memberId });
    return it != rows.end() && nowMs - it->second < kDropHoldMs;
}

// R16 (8): drop holds past their 10 minutes and invite origins older than two hours (once a minute).
inline void pruneLocalTables(const std::int64_t nowMs)
{
    std::erase_if(dropHolds(), [&](const auto& row) { return nowMs - row.second >= kDropHoldMs; });
    std::erase_if(inviteOrigins(), [&](const auto& row) { return nowMs - row.second.atMs >= kOriginKeepMs; });
}

// ---- Walk trouble (stuck / route failed / stalled at) ----

inline constexpr std::int64_t kTroubleMergeMs  = 30'000;         // lines this close (either way) are one incident
inline constexpr std::int64_t kTroubleRecentMs = 10LL * 60'000;  // a far candidate with an incident this recent is skipped
inline constexpr std::size_t  kTroubleKeep     = 8;

struct WalkTrouble
{
    std::vector<std::int64_t> at; // incident start times, sorted oldest first, at most kTroubleKeep
};

// R16 (5): the writers use different clocks (the think tick, timer::now()), so a line can carry a time a little
// before the last one, and "stalled at" / "stuck going to" for one stand fire seconds apart. A line within
// kTroubleMergeMs of any kept incident, before or after it, is that incident (its start becomes the earlier time).
inline void troubleNote(WalkTrouble& row, const std::int64_t nowMs)
{
    for (auto& t : row.at)
    {
        if (std::llabs(nowMs - t) < kTroubleMergeMs)
        {
            t = std::min(t, nowMs);
            std::ranges::sort(row.at);
            return;
        }
    }
    row.at.insert(std::ranges::upper_bound(row.at, nowMs), nowMs);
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

// R16 (4): every reason startHeadOut has to leave. While any is up a member does not start a meet fight (it would
// hold the head-out); a meet fight already running does not count as the party being busy.
struct HeadOutTriggers
{
    bool full{};
    bool depart{};     // rec->depart
    bool departSoon{}; // a player said to go before the recruit row
    bool playerGo{};   // a real player in a party that has not camped
    bool localGo{};    // localHeadOut
};

inline auto headOutPending(const HeadOutTriggers& t) -> bool
{
    return t.full || t.depart || t.departSoon || t.playerGo || t.localGo;
}

// R16 (3): startHeadOut reaches its apart check (Timeout and the hopeless rules) when it would head out, when a
// party still forming has a member apart, or when the party headed out with who's here and a member is still
// apart (until it arrives or is dropped). Without the last, a short party at camp never re-checked them.
struct ApartGate
{
    bool full{};
    bool depart{};
    bool localGo{};
    bool localForming{};  // PARTY_LOCAL_FIRST on and the party still forming
    bool leftWithApart{}; // PARTY_LOCAL_FIRST on and the party headed out with who's here, members apart
    bool apart{};
};

inline auto apartCheckRuns(const ApartGate& g) -> bool
{
    return g.full || g.depart || g.localGo || ((g.localForming || g.leftWithApart) && g.apart);
}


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
inline constexpr float        kProgressMoveYalms = 25.0f; // a member on a route that moved this far since the last look progressed

enum class ApartDrop : std::uint8_t
{
    Keep = 0,
    Stuck,      // two walk incidents since it went apart
    NoProgress, // no zone change in five minutes (a member in a non-local zone, not on a deck or an advancing route)
    Timeout,    // kApartKick, with the switch on or off
};

struct ApartFacts
{
    std::int64_t apartMs{};     // how long this member has been apart
    std::int64_t sinceZoneMs{}; // since its zone last changed (or since it went apart)
    int          incidents{};   // walk incidents since it went apart
    bool         waiting{};     // R16 (2): in rec->zone or a meet zone (waiting, not stuck), or riding a ferry/airship
};

// R16 (2): the progress clock restarts on a zone change, or when a member on a route (hops in hand) moved
// kProgressMoveYalms since the last sample.
inline auto apartProgress(const bool zoneChanged, const bool stepping, const float movedYalms) -> bool
{
    return zoneChanged || (stepping && movedYalms >= kProgressMoveYalms);
}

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
    if (!facts.waiting && facts.sinceZoneMs >= kNoProgressMs)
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
    std::int64_t           meetSoloKills{}; // R16 (7): kills of meet fights, not in kills or parties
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

// R16 (7): a meet fight is not a party fighting; it has its own counts.
inline void noteMeetSolo(PartyFights& t)
{
    ++t.minute.meetSolos;
    ++t.hour.meetSolos;
}

// True when this is a new kill (counted). Several members see the same death; only the first counts. A meet fight's
// kill (meetSolo) goes to meetSoloKills only.
inline auto noteKill(PartyFights& t, const std::uint32_t partyId, const std::uint32_t mobId, const std::int64_t nowMs, const bool meetSolo = false) -> bool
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
    if (meetSolo)
    {
        ++t.minute.meetSoloKills;
        ++t.hour.meetSoloKills;
        return true;
    }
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
