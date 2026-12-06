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
// - The record is reset only on arriving in the camp zone (the caller erases it), another camp zone, or an age of 2 h
//   (and by the caller when it drops the camp: the walk is over).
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
    std::uint16_t              lastZone{};
    bool                       past10Said{};
    std::vector<std::uint16_t> zones; // zones seen on this walk (progress when the hops are unknown)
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

inline auto walkFresh(const WalkRecord& r, const std::uint16_t camp, const std::int64_t now) -> bool
{
    return r.startMs < 0 || r.camp != camp || now - r.startMs > kWalkRecordMaxMs;
}

// The caller computes the hops and the hop price only when this is true (a new record or another zone).
inline auto walkNeedsNote(const WalkRecord& r, const std::uint16_t camp, const std::uint16_t zone, const std::int64_t now) -> bool
{
    return walkFresh(r, camp, now) || r.lastZone != zone;
}

// The leader heading out toward `camp` stands in `zone`, `hops` from it (-1 unknown), the hop from there priced hopSecs.
inline void walkNote(WalkRecord& r, const std::uint16_t camp, const std::uint16_t zone, const int hops, const double hopSecs, const std::int64_t now)
{
    if (walkFresh(r, camp, now))
    {
        r                = WalkRecord{};
        r.camp           = camp;
        r.bestHops       = hops;
        r.bestHopSecs    = hopSecs;
        r.startMs        = now;
        r.lastProgressMs = now;
        r.lastZone       = zone;
        r.zones.push_back(zone);
        return;
    }
    r.lastZone      = zone;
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
    bool         drop{};      // now - lastProgressMs > the limit
    bool         say{};       // drop, or the first look past the old 10 min with no progress (once per stall)
    std::int64_t stalledMs{};
    std::int64_t limitMs{};
    int          bestHops{-1};
};

inline auto walkStall(WalkRecord& r, const std::int64_t now) -> WalkStall
{
    WalkStall out;
    if (r.startMs < 0)
    {
        return out;
    }
    out.stalledMs = now - r.lastProgressMs;
    out.limitMs   = stallLimitMs(r.bestHopSecs);
    out.bestHops  = r.bestHops;
    out.drop      = out.stalledMs > out.limitMs;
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
