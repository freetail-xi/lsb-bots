#pragma once

// S415 R28 Part B (PARTY_LOCAL_FIRST): a party's camp walk failures, and the head-out line said once per head-out.
// No server types: tests/camp_reach_test.cc compiles this header alone.
//
// Live (sync41.5.14): 33 of 41 idle parties were "heading out" to camps they could not reach within the hop cap
// (Selbina -> Giddeus). The walk failed ("over the hop cap") or ran out its 10 min ("stopped heading out"), and the
// next head-out picked the same camp again: every minute after a failed route (nextHeadOut = moveEvery), every 10 min
// after a capped walk. Here, per party leader and camp zone:
// - a route over the hop cap avoids that zone for kAvoidMs at once;
// - any other failure or a capped walk counts; kFailsToAvoid of them inside kAvoidMs avoid it for kAvoidMs;
// - arriving in the zone forgets its row.
// The camp pickers ask avoidLeft (bot_ai.cpp CampAvoid), so the next pick is another camp.

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace bots::campreach
{

inline constexpr std::int64_t kAvoidMs      = 30 * 60 * 1000;
inline constexpr int          kFailsToAvoid = 2;

struct Fail
{
    int          fails{};
    std::int64_t lastMs{};
    std::int64_t avoidUntilMs{};
};

struct Memo
{
    std::map<std::uint16_t, Fail> zones;
};

// ms left on the zone's avoid (0: not avoided).
inline auto avoidLeft(const Memo& memo, const std::uint16_t zone, const std::int64_t now) -> std::int64_t
{
    const auto it = memo.zones.find(zone);
    if (it == memo.zones.end() || it->second.avoidUntilMs <= now)
    {
        return 0;
    }
    return it->second.avoidUntilMs - now;
}

// One failed or capped walk to `zone`. True when the zone is avoided from now on (it was not before).
inline auto noteFail(Memo& memo, const std::uint16_t zone, const bool overCap, const std::int64_t now) -> bool
{
    auto& row = memo.zones[zone];
    if (row.avoidUntilMs > now)
    {
        row.lastMs = now;
        return false;
    }
    if (row.fails > 0 && now - row.lastMs > kAvoidMs)
    {
        row.fails = 0; // an old failure does not count with a new one
    }
    row.lastMs = now;
    ++row.fails;
    if (overCap || row.fails >= kFailsToAvoid)
    {
        row.fails        = 0;
        row.avoidUntilMs = now + kAvoidMs;
        return true;
    }
    return false;
}

// Failures counted toward the avoid (0 once avoided or forgotten).
inline auto failsOf(const Memo& memo, const std::uint16_t zone) -> int
{
    const auto it = memo.zones.find(zone);
    return it == memo.zones.end() ? 0 : it->second.fails;
}

// The party reached the zone: its failures are forgotten (an avoid already set stays until it runs out).
inline void noteArrived(Memo& memo, const std::uint16_t zone, const std::int64_t now)
{
    const auto it = memo.zones.find(zone);
    if (it != memo.zones.end() && it->second.avoidUntilMs <= now)
    {
        memo.zones.erase(it);
    }
}

// Rows with nothing left to say (no avoid running, last failure older than kAvoidMs).
inline void prune(Memo& memo, const std::int64_t now)
{
    std::erase_if(memo.zones, [&](const auto& row) { return row.second.avoidUntilMs <= now && now - row.second.lastMs > kAvoidMs; });
}

// The head-out line ("is full, heading to camp in zone Z", "camp choice: ..."): once per head-out. Another head-out to
// the same zone within kAvoidMs is the same one retried (a failed route came back a minute later) and is not said again.
struct HeadSaid
{
    std::uint16_t zone{};
    std::int64_t  atMs{-1};
};

inline auto headLineDue(HeadSaid& said, const std::uint16_t zone, const std::int64_t now) -> bool
{
    if (said.atMs >= 0 && said.zone == zone && now >= said.atMs && now - said.atMs < kAvoidMs)
    {
        return false;
    }
    said.zone = zone;
    said.atMs = now;
    return true;
}

// S415 R29 (4): a head-out walk stops after 10 min (kReturnCap) while the reach test allows walks up to the hop cap (30
// min), so a camp 25 min away used to be dropped after two capped walks that had covered most of the road. A capped
// walk that made progress is not a failure. Per leader: the head-out (its returnUntil, `walk`), the zone it started in
// and the foot hops left from there (recruitFootHops; -1 unknown).
// Progress = fewer hops left than at the start (both known), or, when the hops can't be judged, a zone not seen at any
// earlier head-out start or cap toward this camp (a walk going back and forth between two zones is not progress).
struct Progress
{
    std::uint16_t              camp{};
    std::int64_t               walk{};
    int                        fromHops{-1};
    std::vector<std::uint16_t> zones; // zones this camp's head-outs started or stopped in
};

inline auto progressSeen(const Progress& p, const std::uint16_t zone) -> bool
{
    return std::find(p.zones.begin(), p.zones.end(), zone) != p.zones.end();
}

// Called on the head-out's ticks: the first tick of a new head-out records where it started.
inline void progressStart(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops)
{
    if (p.camp == camp && p.walk == walk)
    {
        return;
    }
    if (p.camp != camp)
    {
        p.zones.clear();
    }
    p.camp     = camp;
    p.walk     = walk;
    p.fromHops = hops;
    if (!progressSeen(p, zone))
    {
        p.zones.push_back(zone);
    }
}

// The head-out ran out its time in `zone` with `hops` left: true when it made progress (not counted as a failure).
// A head-out whose start was not seen counts as before (a failure).
inline auto progressMade(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops) -> bool
{
    if (p.camp != camp || p.walk != walk)
    {
        return false;
    }
    bool made = false;
    if (hops >= 0 && p.fromHops >= 0)
    {
        made = hops < p.fromHops;
    }
    else
    {
        made = !progressSeen(p, zone);
    }
    if (!progressSeen(p, zone))
    {
        p.zones.push_back(zone);
    }
    return made;
}

// S415 R38c: the camp walk judge (replaces R29 (4)'s per-head-out progress and R38 / R38b's walk windows and strikes,
// whose accounting - per-head-out walking time, strikes, fresh windows - kept missing cases, as the pull escapes did).
// Zone crossings take a median 12-20 min live, so a 10-min head-out judged alone dropped camps one hop short.
// One record per party leader and camp zone, in WALL time (gather waits, gaps between head-outs and per-tick rounding do
// not matter):
// - bestHops: the fewest foot hops to the camp seen on this walk; lastProgressMs: when bestHops last went down (or the
//   walk started); startMs. Progress = hops < bestHops (hops unknown: a zone not seen on this walk). A head-out that
//   starts farther out resets nothing: bestHops stays the lowest of the chain, so bouncing between two zones, or going
//   back to the same stall point, is never progress.
// - Drop the camp when now - lastProgressMs > stallLimit = clamp(1.6 x the priced time of the hop from bestHops, 30 min,
//   45 min) (the existing drop path: noteCampWalkFail, the 30-min avoid). The floor covers the live p90 crossing (up to
//   40 min, Valkurm -> La Theine) when the planner prices the hop low.
// - R38e: per (leader, camp zone) (LeaderWalks). Erased only on arrival in the camp zone, the stall drop, or an age over
//   2 h (pruned). Nothing else resets it (JOB_FINDINGS: freeze, don't reset - every R38d reset opened a never-drop path).
//   Re-based instead (lastProgressMs = now, bestHops kept): on the leader's death, once per record (a road that kills
//   every time still drops), and at a head-out tick when the record was last touched more than 30 min ago (an abandoned
//   walk picked up again: a long gather is not a stall). A node change (North Gustaberg's terrace / lowland) is noted
//   like a zone change; a head-out's first tick never drops; a party with a real player keeps no record.
// - The 10-min head-out cadence (kReturnCap) only decides when to re-head-out; it never strikes.
inline constexpr std::int64_t kStallMinMs      = 30 * 60 * 1000; // live 41.5.20-21: median zone crossing 12-20 min, p90 up to 40
inline constexpr std::int64_t kStallMaxMs      = 45 * 60 * 1000;
inline constexpr int          kStallTenths     = 16; // 1.6 x the hop's priced time
inline constexpr std::int64_t kWalkRecordMaxMs = 2 * 60 * 60 * 1000;
inline constexpr std::int64_t kOldCapMs        = 10 * 60 * 1000; // the old judge's 10 min (the line said once past it)

struct WalkRecord
{
    std::uint16_t              camp{};
    int                        bestHops{-1};
    double                     bestHopSecs{-1.0}; // the priced time of the hop from bestHops (<= 0 unknown)
    std::int64_t               startMs{-1};
    std::int64_t               lastProgressMs{-1};
    std::uint16_t              lastNode{};        // R38d: the planner node last noted (North Gustaberg: terrace / lowland)
    std::int64_t               lastNoteMs{-1};    // R38e: the last head-out tick toward this camp (walkTick)
    bool                       deathRebaseUsed{}; // R38e: the leader's death re-based it once already
    bool                       past10Said{};
    std::vector<std::uint16_t> zones; // zones seen on this walk (progress when the hops are unknown)
};

// S415 R38d/R38e: per leader, one record per camp zone (a head-out to another camp leaves the first one's record alone,
// so X, Y, X, Y still drops X) and the leader's current head-out (a record never drops on the first tick of a head-out).
inline constexpr std::int64_t kAbandonedMs = 30 * 60 * 1000; // a record untouched this long is re-based when picked up

struct LeaderWalks
{
    std::map<std::uint16_t, WalkRecord> camps;
    std::int64_t                        walkId{-1};
    bool                                firstTick{};
};

// hopSecs: the planner's priced seconds for the hop from where the walk stands best (<= 0: unknown -> the 30-min floor).
inline auto stallLimitMs(const double hopSecs) -> std::int64_t
{
    if (!(hopSecs > 0.0))
    {
        return kStallMinMs;
    }
    const auto priced = static_cast<std::int64_t>(hopSecs * 1000.0 * kStallTenths / 10.0);
    return std::clamp(priced, kStallMinMs, kStallMaxMs);
}

inline auto walkFresh(const WalkRecord& r, const std::int64_t now) -> bool
{
    return r.startMs < 0 || now - r.startMs > kWalkRecordMaxMs;
}

inline void walkRebase(WalkRecord& r, const std::int64_t now)
{
    r.lastProgressMs = now;
    r.past10Said     = false;
}

// Every head-out tick of the leader toward `camp` (walkId: the head-out, its returnUntil): the 2-h prune, the first-tick
// flag, and the abandoned re-base (last touched over kAbandonedMs ago). Returns that camp's record; nullptr for an exempt
// party (a real player in it): nothing is created.
inline auto walkTick(LeaderWalks& w, const std::uint16_t camp, const std::int64_t walkId, const std::int64_t now, const bool exempt = false)
    -> WalkRecord*
{
    if (exempt)
    {
        return nullptr;
    }
    std::erase_if(w.camps, [&](const auto& row) { return row.second.startMs >= 0 && now - row.second.startMs > kWalkRecordMaxMs; });
    w.firstTick = walkId != w.walkId;
    w.walkId    = walkId;
    auto& r     = w.camps[camp];
    r.camp      = camp;
    if (r.startMs >= 0 && r.lastNoteMs >= 0 && now - r.lastNoteMs > kAbandonedMs)
    {
        walkRebase(r, now);
    }
    r.lastNoteMs = now;
    return &r;
}

// The leader died: each record is re-based, at most once per record.
inline void walkDeath(LeaderWalks& w, const std::int64_t now)
{
    for (auto& [camp, r] : w.camps)
    {
        if (r.startMs >= 0 && !r.deathRebaseUsed)
        {
            r.deathRebaseUsed = true;
            walkRebase(r, now);
        }
    }
}

// The caller computes the hops and the hop price only when this is true (a new record, or another planner node: a zone
// change, or North Gustaberg's terrace / lowland).
inline auto walkNeedsNote(const WalkRecord& r, const std::uint16_t node, const std::int64_t now) -> bool
{
    return walkFresh(r, now) || r.lastNode != node;
}

// The leader heading out toward `camp` stands in `zone` (planner node `node`), `hops` from it (-1 unknown), the hop
// from there priced hopSecs. R38e: a jump back (more hops) is never a reset; bestHops stays.
inline void walkNote(WalkRecord& r, const std::uint16_t camp, const std::uint16_t zone, const std::uint16_t node, const int hops, const double hopSecs,
                     const std::int64_t now)
{
    if (walkFresh(r, now))
    {
        r                = WalkRecord{};
        r.camp           = camp;
        r.bestHops       = hops;
        r.bestHopSecs    = hopSecs;
        r.startMs        = now;
        r.lastProgressMs = now;
        r.lastNode       = node;
        r.lastNoteMs     = now;
        r.zones.push_back(zone);
        return;
    }
    r.lastNode      = node;
    const bool seen = std::find(r.zones.begin(), r.zones.end(), zone) != r.zones.end();
    if (!seen)
    {
        r.zones.push_back(zone);
    }
    const bool made = hops >= 0 ? (r.bestHops < 0 || hops < r.bestHops) : !seen;
    if (made)
    {
        if (hops >= 0)
        {
            r.bestHops = hops;
        }
        r.bestHopSecs    = hopSecs;
        r.lastProgressMs = now;
        r.past10Said     = false;
    }
}

struct WalkStall
{
    bool         drop{};      // now - lastProgressMs > the limit (never on the head-out's first tick)
    bool         say{};       // drop, or the first look past the old 10 min with no progress (once per stall)
    std::int64_t stalledMs{};
    std::int64_t limitMs{};
    int          bestHops{-1};
};

inline auto walkStall(WalkRecord& r, const std::int64_t now, const bool firstTick = false) -> WalkStall
{
    WalkStall out;
    if (r.startMs < 0)
    {
        return out;
    }
    out.stalledMs = now - r.lastProgressMs;
    out.limitMs   = stallLimitMs(r.bestHopSecs);
    out.bestHops  = r.bestHops;
    out.drop      = !firstTick && out.stalledMs > out.limitMs;
    if (out.drop)
    {
        out.say = true;
    }
    else if (!r.past10Said && out.stalledMs >= kOldCapMs)
    {
        r.past10Said = true;
        out.say      = true;
    }
    return out;
}

// S415 R29 (5): the head-out pickers' fallback, shared by startHeadOut's shape and watchCampLevel. `avoid` has `reach`
// (the reach test on) and `reachCut` (a camp was left out for reach only). Nothing picked with a reach cut: pick again
// with the reach test off (the failed-walk and wipe marks stay).
template <typename Avoid, typename Pick>
auto pickWithReachFallback(Avoid& avoid, Pick&& pick) -> decltype(pick())
{
    auto got = pick();
    if (!got && avoid.reachCut)
    {
        avoid.reach = false;
        got         = pick();
    }
    return got;
}

} // namespace bots::campreach
