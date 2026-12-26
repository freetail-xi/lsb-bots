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
//   R42: earlyGoTry / formingHeadOut: at avg 10-14 a short party (3+ here) goes before kShortWaitSec only when a real
//   player is in its camp's zone.
// - apartDrop: the hopeless-member rule, kApartKick stays the upper bound for everyone.
// - PartyFights: pulls, kills and parties fighting per minute and per hour.
// R16: dropHeld (a dropped member is not invited back for 10 min), InviteOrigin (far is decided at invite time),
// apartCheckRuns (the apart check keeps running after a head-out), pruneLocalTables (age bound, once a minute).
// R17: the meet fight (R15 item 4) is removed. Unlisted far members (mid zone-in) hold their far seat
// (unlistedFarRows); invite origins end on decline, leave, disband and kick (forgetOrigins*); the drop hold is per
// member, any leader; a member waiting in a local zone is not timed out while its leader is the one still walking.
// R18: the follow-up marks are gone. With the switch on a short party runs the apart check every tick (apartOnly);
// an unlisted member is judged by its party row (unlistedHolds), and the apart clocks follow a leader change
// (carryApartRow). The leaderWalks exemption is bounded (kLeaderWalksCapMs).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <utility>
#include <string>
#include <string_view>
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

// R17 (8): "far refused: at cap" counts a recruit pass that made no local pick while the far seats are full (both
// recruit paths). A local pick at the cap is not a refusal.
inline auto farCapCounts(const bool localPick, const bool farSeat) -> bool
{
    return !localPick && !farSeat;
}

// R17 (4): a local candidate outside the leader's own zone still walks to the party, so a recent walk incident skips
// it as it skips a far one. One already standing with the leader is not checked.
inline auto localStallSkip(const std::uint16_t candZone, const std::uint16_t leaderZone, const bool troubledRecently) -> bool
{
    return candZone != leaderZone && troubledRecently;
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

// R17 (1): this leader's far rows whose member is not in the party's member list. A member crossing a zone line has
// no slot there (PopMember) but still holds the party; the caller counts each one that still does as a far member
// (R18: its party row carries this party's id, unlistedHolds).
inline auto unlistedFarRows(const std::uint32_t leaderId, const std::set<std::uint32_t>& listed) -> std::vector<std::uint32_t>
{
    std::vector<std::uint32_t> out;
    for (const auto& [key, row] : inviteOrigins())
    {
        if (key.first == leaderId && row.far && !listed.contains(key.second))
        {
            out.push_back(key.second);
        }
    }
    return out;
}

// R17 (9): an invite origin lives only as long as the invite or the membership it describes.
// A member declined an invite or left: every row of that member except the one for the leader it still follows
// (keepLeaderId, 0 for none).
inline void forgetOriginsOfMember(const std::uint32_t memberId, const std::uint32_t keepLeaderId = 0)
{
    std::erase_if(inviteOrigins(), [&](const auto& row) { return row.first.second == memberId && row.first.first != keepLeaderId; });
}

// A leader broke the party up (or left it): all of its rows.
inline void forgetOriginsOfLeader(const std::uint32_t leaderId)
{
    std::erase_if(inviteOrigins(), [&](const auto& row) { return row.first.first == leaderId; });
}

// A leader kicked one member.
inline void forgetOrigin(const std::uint32_t leaderId, const std::uint32_t memberId)
{
    inviteOrigins().erase({ leaderId, memberId });
}

// R16 (1): a dropped member (can't reach, never reached) is not invited back for this long, local or far. Without it
// the same stuck bot was the first candidate again on the next pass. R17 (4): per member, for every leader: a bot
// stuck in a meet door otherwise cycled through every party of its band.
inline constexpr std::int64_t kDropHoldMs = 10LL * 60'000;

inline auto dropHolds() -> std::map<std::uint32_t, std::int64_t>&
{
    static std::map<std::uint32_t, std::int64_t> rows;
    return rows;
}

inline void holdDropped(const std::uint32_t leaderId, const std::uint32_t memberId, const std::int64_t nowMs)
{
    dropHolds()[memberId] = nowMs;
    forgetOrigin(leaderId, memberId);
}

inline auto dropHeld(const std::uint32_t memberId, const std::int64_t nowMs) -> bool
{
    const auto& rows = dropHolds();
    const auto  it   = rows.find(memberId);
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

// S415 R28 (Part B 4, routing fix, no switch): North Gustaberg's two terrace lines, z2y6 (to Konschtat) and z2y4 (to
// South Gustaberg's west side), are on the terrace. A walker that stands (or entered the zone) off the terrace can't
// reach them: live, members bound for a Konschtat camp stood at -537.5,3.3,577.5 (lowland, under the line) for an
// hour. The hop planner and the next-line pick don't offer them from an off-terrace position. kNorthGustaberg is
// xi::ZoneId::NorthGustaberg (106).
inline constexpr std::uint16_t kNorthGustaberg = 106;

inline auto ngTerraceLine(const std::uint16_t from, const std::string_view tag) -> bool
{
    return from == kNorthGustaberg && (tag == "z2y6" || tag == "z2y4");
}

// S415 R29 (routing fix, no switch): R28's blanket skip of the terrace lines (ngLineUnusable) is gone. The hop planner
// and footReach now price North Gustaberg as TWO nodes: the lowland / plateau node (the zone's own index; lines z2y0,
// z2y2, z2y8, z2ya, z2yc, z2ye) and a terrace node (lines z2y4, z2y6). A line INTO the zone lands on the node its
// landing y picks (South Gustaberg's z2z6 and Konschtat's z300 land at y 35.5: terrace; every other landing is off it),
// and a bot standing in the zone starts on the node its own y picks. A line leaves only from its own level, both ways
// (R29 item 8: the terrace no longer offers the lowland lines either). So a lowland walker to Konschtat is planned
// lowland -> z2y2 -> South Gustaberg -> z2z6 -> terrace -> z2y6 -> Konschtat.
inline auto ngLineOffLevel(const std::uint16_t from, const std::string_view tag, const bool terrace) -> bool
{
    return from == kNorthGustaberg && ngTerraceLine(from, tag) != terrace;
}

// FAR_ROUTE_FIX. Same number as bot_route.cpp kMeshGap (the stand's floor test).
inline constexpr float kSameFloorGap = 8.0f;

// xi::ZoneId::NorthernSanDoria. The only zone the floor rule is applied in: other zones have sibling lines more
// than this apart that are both real roads (South Gustaberg z2z6 is the terrace line into North Gustaberg).
inline constexpr std::uint16_t kNorthernSanDoria = 231;

// One line to a destination. take is false when the caller would already refuse it (blocked, a past zone, a dead
// line): that line is not a closer sibling, so it cannot hide the last gate the walk would still take.
struct FloorSibling
{
    float y{};
    bool  take{};
};

// Smallest |y - standY| among siblings the caller would still take. Negative when no sibling is taken.
inline auto closestFloorDy(const std::span<const FloorSibling> lines, const float standY) -> float
{
    float best  = 0.0f;
    bool  found = false;
    for (const auto& line : lines)
    {
        if (!line.take)
        {
            continue;
        }
        const float dy = std::fabs(line.y - standY);
        if (!found || dy < best)
        {
            best  = dy;
            found = true;
        }
    }
    if (!found)
    {
        return -1.0f;
    }
    return best;
}

// Two lines leave for one destination. `bestDy` is the smallest |origin.y - standY| among the ones the caller would
// still take (negative: none). This line is the other floor when it is more than `gap` worse than that best. A sole
// usable line is its own best, so it stays. Northern San d'Oria Home Point #1 is y 4: z6f2 (West Ronfaure, y 1.7) is
// 2.3 off, z6f8 (y -9.4) is 13.4 off, so z6f8 is dropped. A walker already on the lower landing (y -5.7) keeps both:
// the street gate is only 3.7 yalms further off than the lower one.
inline auto fartherFloorLine(const bool fixOn, const float lineY, const float standY, const float bestDy, const float gap) -> bool
{
    if (!fixOn || bestDy < 0.0f)
    {
        return false;
    }
    return std::fabs(lineY - standY) > bestDy + gap;
}

// S415 R31 (routing fix, no switch): Oldton Movalpolos is a road only to itself. It is a dungeon whose zone lines sit
// close together, so the planner's straight-line price makes it a shortcut (bot_route.cpp dungeonZone: "the walk does
// not finish them"): Port Bastok -> North Gustaberg z2yc / z2ye -> Oldton -> Gusgen Mines -> Konschtat prices ~500 s to
// Selbina against ~770 s round by South Gustaberg's west line, and back the same way (Gusgen z5g2 -> Oldton -> NG). NG's
// two Oldton lines (z2yc 581.0,-17.8,695.9; z2ye 461.3,-8.1,736.1) sit in the north-east over the lowland's -20 canyon
// floor (regions e_58 y -20 under the e_329 / e_334 shelf y -11..1); live (41.5.14/15) the walk reaches neither from the
// lowland (far route partial 158 yalms out; stuck at 457,-22.3,734.5 under z2ye). Citizen and shop trips already skip
// every dungeon; every other walk now skips a line INTO Oldton unless the walk's goal is Oldton or behind it (Newton
// Movalpolos, whose only lines are Oldton's and Mine Shaft #2716's, with the Newton camp; and Mine Shaft #2716, entered
// from Newton). Other dungeons, and lines out of Oldton (a bot standing in it), are unchanged.
inline constexpr std::uint16_t kOldtonMovalpolos = 11;
inline constexpr std::uint16_t kNewtonMovalpolos = 12;
inline constexpr std::uint16_t kMineShaft2716    = 13;

// R31 audit: `from` is the zone the line leaves. Newton and Mine Shaft #2716 are behind Oldton: their way out IS Oldton.
inline auto oldtonThrough(const std::uint16_t to, const std::uint16_t goal, const std::uint16_t from = 0) -> bool
{
    if (from == kNewtonMovalpolos || from == kMineShaft2716)
    {
        return false;
    }
    return to == kOldtonMovalpolos && goal != kOldtonMovalpolos && goal != kNewtonMovalpolos && goal != kMineShaft2716;
}

// S415 R34c (routing fix, no switch; replaces R34b's +10 min toll, which cut off the deserts, Rabao, Cape Teriggan and
// the Valley of Sorrows): a dungeon COUNT. On every walk but citizen / shop (those keep noDungeon: no dungeon at all) a
// road may cross at most kMaxRoadDungeons dungeon zones that are not the walk's goal (nor a zone the goal lies behind:
// Oldton for a Newton / Mine Shaft #2716 goal, Newton for a Mine Shaft goal). The planner first plans with no such
// dungeon and keeps that road when it fits the cap; otherwise it plans again with the limit (a state-expanded search:
// node x dungeons used 0..2, NgNodes::tiers). The reach searches (reachFrom, footReach toward a camp) take the same limit
// and price the best road under it, no toll. Why: with Konschtat z304 closed (R34) the planner offered Port Bastok ->
// Selbina as Zeruhn, Korroloka, (Altepa,) Kuftal, Gustav: four dungeons, ~21 min straight, to lv10-15 parties. Two
// dungeons still let Bastok reach Western Altepa (Zeruhn + Korroloka) and Jeuno reach Rabao (Gustav + Kuftal).
inline constexpr std::uint8_t kMaxRoadDungeons = 2;

// Why a zone line is left out of a road search. Shared rejects (Oldton seal, a dead line, a zone with no index) are
// not a dungeon skip: pass 2 would refuse them too. A counted dungeon on pass 1 is the only skip that asks for pass 2.
enum class RoadLine : std::uint8_t
{
    Open,    // offer the line
    Shared,  // refused for a reason both passes share
    Dungeon, // pass 1 left a counted dungeon out
};

inline auto roadLineReject(const bool sharedReject, const bool counted, const bool dungeonPass) -> RoadLine
{
    if (sharedReject)
    {
        return RoadLine::Shared;
    }
    if (counted && !dungeonPass)
    {
        return RoadLine::Dungeon;
    }
    return RoadLine::Open;
}

// Entering dungeon `into` on a walk to `goal` does not count: it is the goal, or the goal lies behind it.
inline auto dungeonFree(const std::uint16_t into, const std::uint16_t goal) -> bool
{
    if (into == goal)
    {
        return true;
    }
    if (into == kOldtonMovalpolos)
    {
        return goal == kNewtonMovalpolos || goal == kMineShaft2716;
    }
    return into == kNewtonMovalpolos && goal == kMineShaft2716;
}

// A search with no single goal (reachFrom's BFS): a dungeon `at` passed THROUGH on the way on to `next` is free only when
// `next` lies behind it (the walk's goal is then `next` or further behind: Oldton -> Newton / Mine Shaft, Newton -> Mine
// Shaft; R31's seal keeps such a walk from going on anywhere else).
inline auto dungeonFreeStep(const std::uint16_t at, const std::uint16_t next) -> bool
{
    if (at == kOldtonMovalpolos)
    {
        return next == kNewtonMovalpolos || next == kMineShaft2716;
    }
    return at == kNewtonMovalpolos && next == kMineShaft2716;
}

// S415 R34d (2): the trips the dungeon count (and the Over cache) is for: the party-type walks, whose callers have the
// instant travel() fallback. Mission, hourglass, bag, home, starter and free trips plan with dungeons open.
inline auto partyTypeTrip(const std::string_view what) -> bool
{
    return what == "party" || what == "pfollow" || what == "follow" || what == "camp" || what == "recruit";
}

// S415 R46: the planner's return-door rule (WK4: "entering through a door and leaving through the door you are standing on
// does not move you"). `reverse`: the line pairs the one this plan entered the node by. `onLanding`: the walker stands on
// the landing of the line it last crossed (m_PrevZonelineID) and this line is its pair. WK4 meant the second against a bot
// bouncing straight back through the door it just came through (Pso'Xja <-> The Shrouded Maw). Applied to any start on a
// landing, it also refused the road home to a trip begun long after: 41.5.27, leaders standing on Valkurm's La Theine
// landing (z2u4 lands 3.4 yalms from z2v2) planned Fort Ghelsba as z2v0 Konschtat -> Pashhow -> ... (26.8 min straight,
// under the cap) instead of z2v2 La Theine (9.3), walked 12-16 min to z2v0 and ran out in Konschtat (hops 4 -> -1).
// With PARTY_LOCAL_FIRST (`localFirst`) the landing door is refused only within kReturnDoorMs of the bot's last zone-in
// (`landingRefused`). S415 R48: one stamp per bot, taken on EVERY zone-in (a line crossing, warp, home point, travel(),
// login, split-mode arrival): no crossing record, no line match. After 5 min in the zone the door is a normal road.
// Off: always refused.
inline constexpr std::int64_t kReturnDoorMs = 5 * 60 * 1000;

// R48: known: the bot has a zone-in stamp; enteredAgoMs: since that zone-in. Unknown or within kReturnDoorMs: refused.
inline auto landingDoorRefused(const bool known, const std::int64_t enteredAgoMs) -> bool
{
    return !known || enteredAgoMs <= kReturnDoorMs;
}

// S415 R49 item 1 (PARTY_LOCAL_FIRST): a camp head-out whose leader stands on the landing of the line it just came through
// (the planner's onLanding test) within kReturnDoorMs of its zone-in waits out the rest of that hold: the door is refused
// until then, and the planner's other road cost 30+ min (41.5.31: 12 Konschtat walks for Ghelsba Outpost, leaders 41 s /
// 2.4 min after a Valkurm zone-in). Returns the ms left to wait (0: head out now). No stamp: no wait (the door rule alone).
inline auto headOutHoldMs(const bool onLanding, const bool known, const std::int64_t enteredAgoMs) -> std::int64_t
{
    if (!onLanding || !known || enteredAgoMs < 0 || !landingDoorRefused(true, enteredAgoMs))
    {
        return 0;
    }
    return kReturnDoorMs - enteredAgoMs + 1; // refused while <= kReturnDoorMs: the first allowed ms
}

inline constexpr std::uint16_t kCarpentersLanding  = 2;
inline constexpr std::uint16_t kValkurmDunes       = 103;
inline constexpr std::uint16_t kJugnerForest       = 104;
inline constexpr std::uint16_t kBatalliaDowns      = 105;
inline constexpr std::uint16_t kKonschtatHighlands = 108;

// A party-type plan whose first hop is Valkurm -> Konschtat, or Konschtat -> Valkurm, and that hop is not the door
// the landing rule just refused. The open-door path is not searched again: those two hops are the detour under test.
// An ordinary onward walk through either zone (Selbina -> Valkurm -> La Theine, or into Valkurm from La Theine) is
// not logged. The head-out wait covers only startHeadOut; a member's own route (pfollow, follow, camp) still plans
// during the 5 min and takes the other exit (41.5.31 Lynara: z2v0 to Konschtat, 1 s after a Valkurm zone-in, leader
// in Selbina). True: that detour, so the walk can say why. The door rule itself is unchanged. fromZone / hopTo: the
// first hop's ends.
inline auto landingDetour(const bool localFirst, const bool partyTrip, const bool doorRefused, const std::uint16_t refusedTo,
                          const std::uint16_t hopTo, const std::uint16_t fromZone) -> bool
{
    const bool pair = (fromZone == kValkurmDunes && hopTo == kKonschtatHighlands) || (fromZone == kKonschtatHighlands && hopTo == kValkurmDunes);
    return localFirst && partyTrip && doorRefused && pair && refusedTo != 0 && hopTo != refusedTo;
}

// Konschtat z304 -> Valkurm, the pair deadLine drops. A search that starts in Konschtat never takes that hop, so the
// landing-door clause cannot name Valkurm. The walk line carries this clause instead. from / to are the skipped line's ends.
inline auto valkurmDeadSkip(const std::uint16_t from, const std::uint16_t to) -> bool
{
    return from == kKonschtatHighlands && to == kValkurmDunes;
}

// Appended to the first hop's "walks to zone line" line. fromZone is where the walk starts; goalZone is walk.goal.
inline auto valkurmDeadClause(const std::string_view fromZone, const std::string_view goalZone) -> std::string
{
    return std::string(", Valkurm line dead (from ") + std::string(fromZone) + " to " + std::string(goalZone) + ")";
}

// The detour line's role. trip camp is not enough: a member's own plan says the line too. A member names the leader.
inline auto detourRole(const bool leader, const std::string_view leaderName) -> std::string
{
    if (leader)
    {
        return "leader";
    }
    if (leaderName.empty())
    {
        return "member";
    }
    return std::string("member ") + std::string(leaderName);
}

// R48: each bot's last zone-in time (ms on any steady clock). enterZone stamps it for every cause alike.
struct ZoneEntryClock
{
    std::unordered_map<std::uint32_t, std::int64_t> at;

    void note(const std::uint32_t charId, const std::int64_t nowMs)
    {
        at[charId] = nowMs;
    }

    // The door rule for a search begun now.
    auto refused(const std::uint32_t charId, const std::int64_t nowMs) const -> bool
    {
        const auto it = at.find(charId);
        return it == at.end() ? landingDoorRefused(false, 0) : landingDoorRefused(true, nowMs - it->second);
    }
};

inline auto returnDoorSkipped(const bool reverse, const bool onLanding, const bool landingRefused, const bool toGoal, const int openExits,
                              const bool localFirst) -> bool
{
    const bool landing = onLanding && (landingRefused || !localFirst);
    return (reverse || landing) && !toGoal && openExits > 1;
}

// S415 R34c/R34d (1): the Over cache, per bot. A party-type plan over the hop cap is remembered for (bot, from, goal) for
// holdMs, and only from a fresh plan (fresh: no line blocked, no dungeon exit or ride missed on that walk). Another bot on
// the same pair is not affected. note returns true when the row is new (not already held).
struct OverPairs
{
    std::map<std::uint64_t, std::int64_t> until;

    static auto key(const std::uint32_t charId, const std::uint16_t from, const std::uint16_t goal) -> std::uint64_t
    {
        return (static_cast<std::uint64_t>(charId) << 32) | (static_cast<std::uint64_t>(from) << 16) | goal;
    }
    auto held(const std::uint32_t charId, const std::uint16_t from, const std::uint16_t goal, const std::int64_t nowMs) -> bool
    {
        const auto it = until.find(key(charId, from, goal));
        if (it == until.end())
        {
            return false;
        }
        if (nowMs >= it->second)
        {
            until.erase(it);
            return false;
        }
        return true;
    }
    auto note(const std::uint32_t charId, const std::uint16_t from, const std::uint16_t goal, const std::string_view what, const bool fresh, const std::int64_t nowMs,
              const std::int64_t holdMs) -> bool
    {
        if (charId == 0 || from == goal || !fresh || !partyTypeTrip(what))
        {
            return false;
        }
        const bool was                  = held(charId, from, goal, nowMs);
        until[key(charId, from, goal)] = nowMs + holdMs;
        return !was;
    }
    void clear(const std::uint32_t charId)
    {
        const auto lo = static_cast<std::uint64_t>(charId) << 32;
        const auto last = charId == UINT32_MAX ? until.end() : until.lower_bound(lo + (static_cast<std::uint64_t>(1) << 32));
        until.erase(until.lower_bound(lo), last);
    }
};

// S415 R34: oldtonThrough for a search with no single goal: reachFrom's hop BFS (zoneReach, partyRoutes) and footReach
// (onFootWithinCap, recruitFootHops / camp reach). `anchor` is the zone the search starts from: the walker's own zone
// (forward) or the goal it walks to (a search run from the camp outward). Outside Oldton / Newton / Mine Shaft #2716 the
// walk only ever enters Oldton when its goal is Oldton or behind it, so from Oldton the search goes on only to Newton /
// Mine Shaft: a zone reached THROUGH Oldton is not on foot. An anchor inside them is unchanged (the walk leaves).
inline auto oldtonSealed(const std::uint16_t anchor, const std::uint16_t at, const std::uint16_t next) -> bool
{
    if (anchor == kOldtonMovalpolos || anchor == kNewtonMovalpolos || anchor == kMineShaft2716)
    {
        return false;
    }
    return at == kOldtonMovalpolos && next != kNewtonMovalpolos && next != kMineShaft2716;
}

// S415 R34 (routing fix, no switch): zone lines known to be unwalkable in ONE direction on the server's navmesh. Such a
// line is not a walk edge from `from` (the way back, from `to`, is a separate line and stays). Each row names the line by
// its zone.yaml tag in `from` and the server's line id; `onlyLine` says it is the only line from `from` to `to`, so a
// search run from the goal outward (recruit / camp reach: footReach toward a camp) drops that zone pair backwards.
// - Konschtat Highlands z304 -> Valkurm Dunes (875574138; origin -160.5,64.9,887.7 in Konschtat's north-west corner,
//   Konschtat's only Valkurm line). sync41.5.16, one hour: 380 party stalls from 145 bots, every far route ending
//   "partial final ... (ends flat 1098.7, bar 1104.6) at -6.0,-25.7,-206.0" (90 yalms under and 1100 flat from the
//   line) from whatever start (the z2y6 landing ~100,-75.5,-607.5 or elsewhere); 7 crossings on foot in the hour,
//   while the reverse (Valkurm z2v0 -> Konschtat) worked 63 times. Bots burned 3 failed walks (6-11 min) and then took
//   the instant fallback to Selbina; far routes to z304 by purpose: party 835, camp 308, shop 15, pfollow 13, farm 12,
//   mission 11, recruit 7.
struct DeadLine
{
    std::uint16_t    from{};
    std::uint16_t    to{};
    std::string_view tag;
    std::uint32_t    lineId{};
    bool             onlyLine{};
    std::string_view why;
    float            endX{}; // where every far route to the line ends (the pocket). endSet false: none known
    float            endZ{};
    bool             endSet{};
};

inline constexpr DeadLine kDeadLines[] = {
    { kKonschtatHighlands, kValkurmDunes, "z304", 875574138u, true, "Konschtat zone line unwalkable", -6.0f, -206.0f, true },
};

// fix64: a bot within this flat distance of a dead line's pocket has walked as far as the mesh goes. 41.5.63 pocket
// positions: -6.0,-25.7,-206.0 and -7.0,-26.4,-204.2 (all 33 z304 warps); the z2y6 landing is ~415 away.
inline constexpr float kDeadPocketYalms = 40.0f;

// True when (x, z) is inside the recorded pocket of the dead line leaving `from` by `tag` / `lineId`.
inline auto atDeadPocket(const std::uint16_t from, const std::string_view tag, const std::uint32_t lineId, const float x, const float z) -> bool
{
    for (const auto& dead : kDeadLines)
    {
        if (!dead.endSet || dead.from != from || (dead.tag != tag && (lineId == 0 || dead.lineId != lineId)))
        {
            continue;
        }
        const float dx = x - dead.endX;
        const float dz = z - dead.endZ;
        return dx * dx + dz * dz <= kDeadPocketYalms * kDeadPocketYalms;
    }
    return false;
}

// The line leaving `from` (by tag, or by the server's line id when known) is not a walk edge.
inline auto deadLine(const std::uint16_t from, const std::string_view tag, const std::uint32_t lineId = 0) -> bool
{
    for (const auto& dead : kDeadLines)
    {
        if (dead.from == from && (dead.tag == tag || (lineId != 0 && dead.lineId == lineId)))
        {
            return true;
        }
    }
    return false;
}

// LINE_CROSS_FIX: zone lines that work, but whose LANDING is cut off from the rest of the next zone on the server's navmesh.
// A walker that crosses one cannot walk on, whatever its goal. Unlike a DeadLine there is nothing to warp past (the warp
// would set the bot down on that same landing), so walks do not plan over it (bot_route.cpp lineBlocked) and UNBLOCK_GRANTS does
// not open it. A walk behind a real player keeps it (followsRealPlayer): the bot crosses with them. A row needs another line to the same zone, or that zone would lose its road.
// - Carpenters' Landing z022 -> Jugner Forest (842150010; lands -536.2,1.2,336.6). mesh-profile Dec 21: the landing stands
//   on an island of 10 polygons with no drops, and there is no path from it to the z2w2 stand. z020 goes to Jugner too.
struct IslandLanding
{
    std::uint16_t    from{};
    std::uint16_t    to{};
    std::string_view tag;
    std::uint32_t    lineId{};
};

inline constexpr IslandLanding kIslandLandings[] = {
    { kCarpentersLanding, kJugnerForest, "z022", 842150010u },
};

inline auto islandLanding(const bool on, const std::uint16_t from, const std::uint16_t to, const std::uint32_t lineId) -> bool
{
    if (!on)
    {
        return false;
    }
    for (const auto& row : kIslandLandings)
    {
        if (row.from == from && row.to == to && row.lineId == lineId)
        {
            return true;
        }
    }
    return false;
}

// Who still takes such a line: a bot behind a real player. Real players first: z020 is about 495 yalms from z022, and a
// party member set down on the island is warped to its leader once 50 yalms behind (bot_ai.cpp follow).
// - pfollow / follow with a real player in the party or its alliance: the player leads, a follow order on a member, a
//   filler healer, a subjob party the player leads, a bot-led party with a player in it.
// - playerFollow (Bot::playerFollowParty) and withPlayer cover a player whom this map process cannot see.
// - a hunt help row that walks with its player (quest, mission, escort). The NM row walks to a camp, not to the player.
// Every other label is the bot's own trip, also inside a player's party.
struct RealFollowFacts
{
    bool playerFollow{};
    bool withPlayer{};
    bool realInGroup{};
    bool huntFollow{};
};

inline auto followLabel(const std::string_view what) -> bool
{
    return what == "pfollow" || what == "follow";
}

inline auto followsRealPlayer(const std::string_view what, const RealFollowFacts& facts) -> bool
{
    if (what == "hunt help")
    {
        return facts.huntFollow;
    }
    return followLabel(what) && (facts.playerFollow || facts.withPlayer || facts.realInGroup);
}

// WALKS2 C (UNBLOCK_GRANTS, owner rule Dec 8): with grants on, the walk planner keeps the dead line as an edge
// (deadLineClosed false), the bot walks toward it as far as the mesh goes, and when that hop's no-progress clock fires
// it is moved to the line's landing (deadLineWarps; bot_route.cpp deadLineCross). 41.5.38: 27 party walks from Konschtat
// to Selbina planned z302 -> Pashhow instead (the Jeuno ring, 7 lines) and never arrived. Only the planner's own two
// edge loops ask deadLineClosed: the next-line pick, the reach tables and the recruit road keep deadLine (who is invited
// from where does not change). Grants off: both are deadLine / false, as before.
inline auto deadLineClosed(const bool grants, const std::uint16_t from, const std::string_view tag, const std::uint32_t lineId = 0) -> bool
{
    return !grants && deadLine(from, tag, lineId);
}

inline auto deadLineWarps(const bool grants, const std::uint16_t from, const std::string_view tag, const std::uint32_t lineId = 0) -> bool
{
    return grants && deadLine(from, tag, lineId);
}

// Fix round (item 5): the reach tables keep the line closed, so a leader in Konschtat whose camp walk is on the dead hop
// reads "no foot road" (-1) and loses the last-leg extension and the progress credit. For that leader only (grants on,
// its current hop is the dead line, the walk's goal is the camp) the hops are 1 + the hops from the line's landing.
// restHops: from the landing to the camp (0: the landing's zone is the camp; -1: none). Nothing else reads this.
inline constexpr auto deadLineHops(const bool grants, const bool onDeadHop, const int restHops) -> int
{
    return grants && onDeadHop && restHops >= 0 ? restHops + 1 : -1;
}

// The warp's reason in "bots: <name> warped to <zone> (unblock: <why>)" when the row has none.
// Konschtat's row uses this same text. A later row carries its own (deadLineWhy).
inline constexpr std::string_view kDeadLineWhy = "Konschtat zone line unwalkable";

inline auto deadLineWhy(const std::uint16_t from, const std::string_view tag, const std::uint32_t lineId = 0) -> std::string_view
{
    for (const auto& dead : kDeadLines)
    {
        if (dead.from == from && (dead.tag == tag || (lineId != 0 && dead.lineId == lineId)))
        {
            return dead.why;
        }
    }
    return kDeadLineWhy;
}

// A search run from the goal outward (footReach toward a camp) that crosses a line from `from` to `to` stands for a
// walker going `to` -> `from`: closed when every line that way is dead.
inline auto deadBack(const std::uint16_t from, const std::uint16_t to) -> bool
{
    for (const auto& dead : kDeadLines)
    {
        if (dead.onlyLine && dead.from == to && dead.to == from)
        {
            return true;
        }
    }
    return false;
}

// The next-line pick (nearestExit) for a bot standing in the zone at `standY`: the same split as the planner.
inline auto ngLineOffStand(const std::uint16_t from, const std::string_view tag, const float standY) -> bool
{
    return ngLineOffLevel(from, tag, !ngOffTerrace(standY));
}

// S415 R30 (1): where a bot STANDING in North Gustaberg is (as opposed to a landing, whose y is exact: 35.5 on the
// terrace, -4.4 / -2.5 / 93.1 / -36.6 / -16.7 off it). The y band alone misreads the slope between the lowland and the
// Dangruf plateau (lumped as one node) as terrace. So a bot keeps the level it ENTERED the zone on (the landing,
// recorded at zone-in: ngEntryTerrace); only without that record (a login in the zone) is the level read from the
// position: the y band AND the terrace's x/z envelope from the zone data (regions.yaml terrace polygons sw_372, sw_379,
// w_391, w_406, w_418, w_433 span x -689..-231, z -163..561; the terrace lines z2y4 / z2y6 and their landings reach
// z -276 / 592; the outpost, guide and crystal stand at x ~-582, z ~55). A slope point outside it is not terrace; one
// inside it is still read by the band (the data has no slope polygons to tell them apart).
inline constexpr float kNgTerraceXMin = -720.0f;
inline constexpr float kNgTerraceXMax = -220.0f;
inline constexpr float kNgTerraceZMin = -300.0f;
inline constexpr float kNgTerraceZMax = 610.0f;
// A representative y for each level, for callers that take a y (nodeOf, recruitFootHops atY, ngLineOffStand).
inline constexpr float kNgTerraceY = 40.0f;
inline constexpr float kNgLowlandY = 0.0f;

inline auto ngTerraceAt(const float x, const float y, const float z) -> bool
{
    return !ngOffTerrace(y) && x >= kNgTerraceXMin && x <= kNgTerraceXMax && z >= kNgTerraceZMin && z <= kNgTerraceZMax;
}

// The level recorded at a zone-in (a landing): its y picks it, as the planner's nodeOf. Empty outside North Gustaberg
// and on a login (no landing: the position is judged on each ask instead).
inline auto ngEntryTerrace(const std::uint16_t zone, const float landY, const bool login) -> std::optional<bool>
{
    if (zone != kNorthGustaberg || login)
    {
        return std::nullopt;
    }
    return !ngOffTerrace(landY);
}

// R30 audit: a landing at (x, y, z). A quick travel can land anywhere (a leader's spot on the slope), so the y band alone
// may misread it: the terrace needs the x/z box too (ngTerraceAt), as a login is judged.
inline auto ngEntryTerraceAt(const std::uint16_t zone, const float x, const float y, const float z, const bool login) -> std::optional<bool>
{
    if (zone != kNorthGustaberg || login)
    {
        return std::nullopt;
    }
    return ngTerraceAt(x, y, z);
}

// A bot standing in `zone` at (x, y, z) with the level it entered on (`entered`): the y callers pass for it. Outside
// North Gustaberg its own y; in it kNgTerraceY or kNgLowlandY.
inline auto ngStandY(const std::uint16_t zone, const std::optional<bool> entered, const float x, const float y, const float z) -> float
{
    if (zone != kNorthGustaberg)
    {
        return y;
    }
    const bool terrace = entered ? *entered : ngTerraceAt(x, y, z);
    return terrace ? kNgTerraceY : kNgLowlandY;
}

// S415 R30 (2): a next-best line into North Gustaberg must land on the same level as the line it replaces (a lowland
// landing under the terrace hop the plan goes on with is R28's stall again). Other destinations: any line.
inline auto ngSameLanding(const std::uint16_t toZone, const float failedLandY, const float altLandY) -> bool
{
    return toZone != kNorthGustaberg || ngOffTerrace(failedLandY) == ngOffTerrace(altLandY);
}

// S415 R30 (6): a Survival Guide or Home Point crystal standing in `zone` at `stand` is on the other North Gustaberg
// level from `terrace` (the node the walk to it starts from): cliffs away, not offered.
inline auto ngStandOffLevel(const std::uint16_t zone, const float x, const float y, const float z, const bool terrace) -> bool
{
    return zone == kNorthGustaberg && ngTerraceAt(x, y, z) != terrace;
}

// The planner's node layout. Nodes [0, zones) are layer 0 zones; with `layers` (MOVE_WARPS: a warp lands on layer 1)
// [zones, 2*zones) are layer 1. The terrace nodes come after those: base() is layer 0's, base()+1 layer 1's.
struct NgNodes
{
    std::uint16_t zones{};
    bool          layers{};
    // S415 R34c: copies of the whole layout, one per count of non-goal dungeons crossed so far (0 .. tiers-1). 1 is the
    // plain layout; the planner's dungeon pass and footReach toward a camp use kMaxRoadDungeons + 1.
    std::uint8_t  tiers{ 1 };

    [[nodiscard]] auto base() const -> std::uint16_t
    {
        return static_cast<std::uint16_t>(layers ? 2 * zones : zones);
    }
    // One tier's nodes: the zones (per layer) and the terrace node(s).
    [[nodiscard]] auto inner() const -> std::uint16_t
    {
        return static_cast<std::uint16_t>(base() + (layers ? 2 : 1));
    }
    [[nodiscard]] auto width() const -> std::uint16_t
    {
        return static_cast<std::uint16_t>(inner() * (tiers == 0 ? 1 : tiers));
    }
    [[nodiscard]] auto tier(const std::uint16_t node) const -> std::uint8_t
    {
        return static_cast<std::uint8_t>(node / inner());
    }
    // The tier-0 node for `node`.
    [[nodiscard]] auto strip(const std::uint16_t node) const -> std::uint16_t
    {
        return static_cast<std::uint16_t>(node % inner());
    }
    [[nodiscard]] auto terrace(const bool layer1, const std::uint8_t onTier = 0) const -> std::uint16_t
    {
        return static_cast<std::uint16_t>(base() + (layers && layer1 ? 1 : 0) + onTier * inner());
    }
    [[nodiscard]] auto isTerrace(const std::uint16_t node) const -> bool
    {
        return strip(node) >= base();
    }
    [[nodiscard]] auto layer1(const std::uint16_t node) const -> bool
    {
        const auto n = strip(node);
        return isTerrace(n) ? n == base() + 1 : layers && n >= zones && n < base();
    }
    [[nodiscard]] auto zone(const std::uint16_t node) const -> std::uint16_t
    {
        const auto n = strip(node);
        if (isTerrace(n))
        {
            return kNorthGustaberg;
        }
        return static_cast<std::uint16_t>(layers && n >= zones ? n - zones : n);
    }
    // The node for a bot (or a landing) at height y in `zone` on that layer (and tier).
    [[nodiscard]] auto nodeOf(const std::uint16_t zoneId, const bool layer1, const float y, const std::uint8_t onTier = 0) const -> std::uint16_t
    {
        if (zoneId == kNorthGustaberg && !ngOffTerrace(y))
        {
            return terrace(layer1, onTier);
        }
        return static_cast<std::uint16_t>((layers && layer1 ? zoneId + zones : zoneId) + onTier * inner());
    }
    // Where a zone line out of `from` goes: nullopt when the line does not leave from that node's level. S415 R34c:
    // `dungeon` (the line enters a counted dungeon) lands one tier up; nullopt past the last tier (too many dungeons).
    [[nodiscard]] auto lineTarget(const std::uint16_t from, const std::string_view tag, const std::uint16_t toZone, const float landY, const bool dungeon = false) const
        -> std::optional<std::uint16_t>
    {
        if (ngLineOffLevel(zone(from), tag, isTerrace(from)))
        {
            return std::nullopt;
        }
        const auto onTier = static_cast<std::uint8_t>(tier(from) + (dungeon ? 1 : 0));
        if (onTier >= (tiers == 0 ? 1 : tiers))
        {
            return std::nullopt;
        }
        return nodeOf(toZone, layer1(from), landY, onTier);
    }
};

// ---- 2. Head out with who's here ----

// R16 (3): startHeadOut reaches its apart check (Timeout and the hopeless rules) when it would head out, or when a
// party still forming has a member apart. R18 (1): and, with PARTY_LOCAL_FIRST, whenever a party with a recruit row is
// short (forming, camped or heading out) and a listed member is apart, every tick (past the head-out throttle and the
// busy test). This replaces R16's leftWithApart mark and R17's FollowUp mark, which could end (leader change) or lose
// a member (unlisted while zoning) and leave the seat held.
struct ApartGate
{
    bool full{};
    bool depart{};
    bool localGo{};
    bool localForming{}; // PARTY_LOCAL_FIRST on and the party still forming
    bool localShort{};   // R18: PARTY_LOCAL_FIRST on, a recruit row (not a farm) and the party not full
    bool apart{};
};

inline auto apartCheckRuns(const ApartGate& g) -> bool
{
    return g.full || g.depart || g.localGo || ((g.localForming || g.localShort) && g.apart);
}

// R18 (1): only the apart check runs this tick (no head-out): a short party with a member apart that has no head-out
// due now (throttled, or no localGo to leave on).
inline auto apartOnly(const ApartGate& g, const bool throttled) -> bool
{
    return g.localShort && g.apart && (throttled || !g.localGo);
}

// R18 (1, 4): a member missing from the party's member list (PopMember while it crosses a zone line) still holds the
// party when its accounts_parties row carries this party's id and it is not listed in another party. Zoning alone is
// not enough (it may be zoning out of a party it already left).
inline auto unlistedHolds(const bool listedElsewhere, const std::uint32_t rowPartyId, const std::uint32_t partyId) -> bool
{
    return !listedElsewhere && partyId != 0 && rowPartyId == partyId;
}

// R18 (2): CParty::SetLeader renumbers the party to the new leader's id, so the apart tables keyed (leader, member)
// would restart every clock on a leader change. A member of this leader's party with no row of its own takes the
// earliest row another leader holds for it. A row of a leader that still leads a party of its own is stale (the member
// changed parties) and is dropped instead. Every other leader's row of the member ends. Returns the leader the row came
// from (0: nothing carried).
template <typename T, typename StillLeads>
auto carryApartRow(std::map<PairKey, T>& rows, const std::uint32_t leaderId, const std::uint32_t memberId, StillLeads&& stillLeads) -> std::uint32_t
{
    if (rows.contains({ leaderId, memberId }))
    {
        return 0;
    }
    std::uint32_t from = 0;
    for (auto it = rows.begin(); it != rows.end();)
    {
        if (it->first.second != memberId || it->first.first == leaderId)
        {
            ++it;
            continue;
        }
        if (stillLeads(it->first.first))
        {
            it = rows.erase(it);
            continue;
        }
        if (from == 0 || it->second < rows.at({ from, memberId }))
        {
            from = it->first.first;
        }
        ++it;
    }
    if (from == 0)
    {
        return 0;
    }
    auto node  = rows.extract({ from, memberId });
    node.key() = { leaderId, memberId };
    std::erase_if(rows, [&](const auto& row) { return row.first.second == memberId && row.first.first != leaderId; });
    rows.insert(std::move(node));
    return from;
}

// The companion table (apartZone) follows the row carryApartRow moved: from -> leaderId, every other leader's row of
// the member ends.
template <typename T>
void moveApartRow(std::map<PairKey, T>& rows, const std::uint32_t from, const std::uint32_t leaderId, const std::uint32_t memberId)
{
    auto node = rows.extract({ from, memberId });
    std::erase_if(rows, [&](const auto& row) { return row.first.second == memberId && row.first.first != leaderId; });
    if (!node.empty() && !rows.contains({ leaderId, memberId }))
    {
        node.key() = { leaderId, memberId };
        rows.insert(std::move(node));
    }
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

// S415 R42 (owner, 2026-12-06: "Fight closer while recruiting, but only when a player is in the zone"). A bot-only party
// still recruiting at avg kEarlyGoLo..kEarlyGoHi, short, with kHereToGo or more here, that localHeadOut does not send
// yet (under kShortWaitSec) may head out NOW to the camp it would pick, with its current tier, and keep recruiting, but
// only when a real player (not a pool bot) is in that camp's zone. No player there: nothing changes (localHeadOut's
// wait and bound, as before). earlyGoTry: a camp is picked to look for a player (at most every kEarlyLookSec).
inline constexpr int          kEarlyGoLo    = 10;
inline constexpr int          kEarlyGoHi    = 14;
inline constexpr std::int64_t kEarlyLookSec = 30;

inline auto earlyGoTry(const HeadOutFacts& facts, const int avg) -> bool
{
    return avg >= kEarlyGoLo && avg <= kEarlyGoHi && !facts.full && facts.here >= kHereToGo && !localHeadOut(facts);
}

// S415 R42b: why an early try stays in town (None: it goes). Checked in this order once the camp is picked: no camp,
// the zone-loop avoid on that camp, the camp rejected for the level (partyCampMatches / partyCampZone), then no real
// player in its zone. A refused table pin with nowhere to walk (PinRefused) is found later, in the pin preview. Every
// stay leaves the head-out throttle as it was (earlyNextHeadOut) and changes no claim, stay or depart state, so today's
// rule (full at once, short after kShortWaitSec) runs on time.
enum class EarlyStay : std::uint8_t
{
    None,
    NoCamp,
    LoopAvoid,
    Rejected,
    NoPlayer,
    PinRefused,
};

struct EarlyCheck
{
    bool camp{};
    bool loopAvoid{};
    bool allowed{};
    bool player{};
};

inline auto earlyStayWhy(const EarlyCheck& c) -> EarlyStay
{
    if (!c.camp)
    {
        return EarlyStay::NoCamp;
    }
    if (c.loopAvoid)
    {
        return EarlyStay::LoopAvoid;
    }
    if (!c.allowed)
    {
        return EarlyStay::Rejected;
    }
    return c.player ? EarlyStay::None : EarlyStay::NoPlayer;
}

inline auto earlyStayText(const EarlyStay why) -> const char*
{
    switch (why)
    {
        case EarlyStay::NoCamp: return "no camp";
        case EarlyStay::LoopAvoid: return "camp zone avoided (zone loop)";
        case EarlyStay::Rejected: return "camp rejected for the level";
        case EarlyStay::NoPlayer: return "no player in the camp zone";
        case EarlyStay::PinRefused: return "camp spot refused";
        case EarlyStay::None: break;
    }
    return "";
}

// The head-out throttle after an early try: the look's own value when it goes, the value before the look when it stays.
// S415 R43: a template so startHeadOut's earlyStay calls it on its own timer::time_point (the test guards the live line).
template <typename T>
inline auto earlyNextHeadOut(const EarlyStay why, const T before, const T look) -> T
{
    return why == EarlyStay::None ? look : before;
}

// The head-out decision for a forming party once its camp is known: today's rule, or the early go with a real player in
// the camp's zone.
inline auto formingHeadOut(const HeadOutFacts& facts, const int avg, const bool playerInCampZone) -> bool
{
    return localHeadOut(facts) || (earlyGoTry(facts, avg) && playerInCampZone);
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
    bool         leaderWalks{}; // R17 (5): PARTY_LOCAL_FIRST, the member stands in rec->zone or a meet zone and the
                                // leader is outside all of them: the leader is the one still walking
};

// R18 (3): the leaderWalks exemption holds for this long from when the member went apart; after it the Timeout (and
// the other rules) apply as for anyone.
inline constexpr std::int64_t kLeaderWalksCapMs = 2 * kApartKickMs;

// R16 (2): the progress clock restarts on a zone change, or when a member on a route (hops in hand) moved
// kProgressMoveYalms since the last sample.
inline auto apartProgress(const bool zoneChanged, const bool stepping, const float movedYalms) -> bool
{
    return zoneChanged || (stepping && movedYalms >= kProgressMoveYalms);
}

inline auto apartDrop(const ApartFacts& facts, const bool localFirst) -> ApartDrop
{
    // R17 (5): members waiting where the party meets are not timed out (nor "no progress") while the leader walks
    // there. A stuck walk still drops them. The caller sets leaderWalks only with the switch on. R18 (3): at most
    // kLeaderWalksCapMs, then the rules below (Timeout first).
    if (facts.leaderWalks && facts.apartMs < kLeaderWalksCapMs)
    {
        return localFirst && facts.incidents >= kStuckIncidents ? ApartDrop::Stuck : ApartDrop::Keep;
    }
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

// ---- 5. Party fight counter ----

inline constexpr std::int64_t kKillDedupMs = 60'000; // a mob id counted as a kill is not counted again this soon

struct FightWindow
{
    std::int64_t           pulls{};
    std::int64_t           kills{};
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
    std::int64_t farCapped{};  // a party pass with no local pick, at kMaxFar far members (R17: both recruit paths)
    std::set<std::uint32_t> farStalled; // candidates skipped (char ids): walk trouble in the last 10 minutes (R17: far,
                                        // and local ones outside the leader's zone)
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

// Three holds in startHeadOut had no clock, so a party with no camp yet could sit forever (always on since
// 41.5.57). Each ends after kLeaderWalksCapMs.

enum class LeaderOddAct : std::uint8_t
{
    Hold = 0,
    Hand,  // an eligible heir is with the group
    Leave, // no heir and no real player. A real player who is not that heir is Hold
};

// Alive, not zoning, standing in the zone the group is in. A real player in another zone is not an heir.
struct HeirView
{
    bool present{};
    bool alive{};
    bool zoning{};
    bool inGroupZone{};
};

inline auto heirEligible(const HeirView& heir) -> bool
{
    return heir.present && heir.alive && !heir.zoning && heir.inGroupZone;
}

// (a) The leader is the one away from a group of two or more. Held until kLeaderWalksCapMs.
// groupMember: an eligible heir is in the group's zone. A real player who is not that heir does not take the lead
// from another zone, and the bot does not leave their party.
inline auto leaderOddAct(const bool leaderOdd, const std::int64_t oddMs, const bool groupMember, const bool realPlayer) -> LeaderOddAct
{
    if (!leaderOdd || oddMs < kLeaderWalksCapMs)
    {
        return LeaderOddAct::Hold;
    }
    if (groupMember)
    {
        return LeaderOddAct::Hand;
    }
    if (realPlayer)
    {
        return LeaderOddAct::Hold;
    }
    return LeaderOddAct::Leave;
}

enum class OddStep : std::uint8_t
{
    Hold = 0,
    Hand,
    Leave,
};

// What the call site does with leaderOddAct. Leave is the inline leave: no eligible heir, no real player.
inline auto leaderOddStep(const bool leaderOdd, const std::int64_t oddMs, const bool eligibleHeir, const bool realPlayer) -> OddStep
{
    const auto act = leaderOddAct(leaderOdd, oddMs, eligibleHeir, realPlayer);
    if (act == LeaderOddAct::Hand && eligibleHeir)
    {
        return OddStep::Hand;
    }
    if (act == LeaderOddAct::Leave)
    {
        return OddStep::Leave;
    }
    return OddStep::Hold;
}

// (b) No recruit row and no pull. The drop check runs after the same cap.
inline auto noRowDropDue(const bool hasRecruit, const bool hasPull, const std::int64_t idleMs) -> bool
{
    return !hasRecruit && !hasPull && idleMs >= kLeaderWalksCapMs;
}

enum class ReturnHold : std::uint8_t
{
    Open = 0, // returnUntil is not set
    Block,    // startHeadOut returns at once
    Clear,    // clear returnUntil and log once
};

// (c) returnUntil's early return. A party with a pull is not idle. Idle past the cap: Clear.
inline auto returnUntilHold(const bool returnSet, const bool idle, const std::int64_t heldMs) -> ReturnHold
{
    if (!returnSet)
    {
        return ReturnHold::Open;
    }
    if (!idle || heldMs < kLeaderWalksCapMs)
    {
        return ReturnHold::Block;
    }
    return ReturnHold::Clear;
}

// A set returnUntil is idle only with no pull, no route progress, and not a chained or extended walk.
inline auto returnWalkIdle(const bool returnSet, const bool hasPull, const bool routeProgress, const bool chainedOrExtended) -> bool
{
    return returnSet && !hasPull && !routeProgress && !chainedOrExtended;
}

// The idle stamp for one walk. sinceMs 0: none. armedUntilMs is the returnUntil it was armed for.
// Unset, or not idle: erase. A different deadline is a new walk and re-arms.
struct ReturnStamp
{
    std::int64_t sinceMs{};
    std::int64_t armedUntilMs{};
};

inline auto stepReturnStamp(ReturnStamp stamp, const bool returnSet, const std::int64_t untilMs, const std::int64_t nowMs, const bool idle) -> ReturnStamp
{
    if (!returnSet || !idle)
    {
        return {};
    }
    if (stamp.sinceMs <= 0 || stamp.armedUntilMs != untilMs)
    {
        stamp.sinceMs      = nowMs;
        stamp.armedUntilMs = untilMs;
    }
    return stamp;
}

inline auto returnHeldMs(const ReturnStamp& stamp, const std::int64_t nowMs) -> std::int64_t
{
    if (stamp.sinceMs <= 0 || nowMs < stamp.sinceMs)
    {
        return 0;
    }
    return nowMs - stamp.sinceMs;
}

// An apart episode. seenMs is the last tick it was observed. A gap longer than this starts a new one.
inline constexpr std::int64_t kEpisodeGapMs = 5 * 1000;

struct Episode
{
    std::int64_t sinceMs{};
    std::int64_t seenMs{};
};

inline auto stepEpisode(Episode episode, const bool active, const std::int64_t nowMs) -> Episode
{
    if (!active)
    {
        return {};
    }
    if (episode.seenMs <= 0 || nowMs - episode.seenMs > kEpisodeGapMs)
    {
        episode.sinceMs = nowMs;
    }
    episode.seenMs = nowMs;
    return episode;
}

inline auto episodeAgeMs(const Episode& episode, const std::int64_t nowMs) -> std::int64_t
{
    if (episode.sinceMs <= 0 || nowMs < episode.sinceMs)
    {
        return 0;
    }
    return nowMs - episode.sinceMs;
}

} // namespace bots::partylocal
