#pragma once

// S415 R28 Part B (PARTY_LOCAL_FIRST): a party's camp walk failures, and the head-out line said once per head-out.
// No server types: tests/camp_reach_test.cc compiles this header alone.
//
// Live (sync41.5.14): 33 of 41 idle parties were "heading out" to camps they could not reach within the hop cap
// (Selbina -> Giddeus). The walk failed ("over the hop cap") or ran out its 10 min ("stopped heading out"), and the
// next head-out picked the same camp again: every minute after a failed route (nextHeadOut = moveEvery), every 10 min
// after a capped walk (then; S415 R38: a camp head-out now runs kHeadOutCap, 25 min). Here, per party leader and camp zone:
// - a route over the hop cap avoids that zone for kAvoidMs at once;
// - any other failure or a capped walk counts; kFailsToAvoid of them inside kFailWindowMs (70 min, R38) avoid it for
//   kAvoidMs;
// - arriving in the zone forgets its row.
// The camp pickers ask avoidLeft (bot_ai.cpp CampAvoid), so the next pick is another camp.

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace bots::campreach
{

inline constexpr std::int64_t kAvoidMs      = 30 * 60 * 1000;
// R38 final: two walk fails count together when within this (a camp head-out now runs 25 min, kHeadOutCap).
inline constexpr std::int64_t kFailWindowMs = 70 * 60 * 1000;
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
    if (row.fails > 0 && now - row.lastMs > kFailWindowMs)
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

// Rows with nothing left to say (no avoid running, last failure older than kFailWindowMs).
inline void prune(Memo& memo, const std::int64_t now)
{
    std::erase_if(memo.zones, [&](const auto& row) { return row.second.avoidUntilMs <= now && now - row.second.lastMs > kFailWindowMs; });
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

// S415 R29 (4): a head-out walk stops after its cap (then 10 min, kReturnCap; S415 R38: kHeadOutCap, 25 min) while the
// reach test allows walks up to the hop cap (30 min), so a camp 25 min away used to be dropped after two capped walks that had covered most of the road. A capped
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
    else if (p.fromHops >= 0)
    {
        made = false; // S415 R46: from a known road to none ("hops 4 -> -1") is not progress (roadLost)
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

// S415 R46 (PARTY_LOCAL_FIRST): a head-out left the leader in a zone with no foot walk to the camp inside the hop cap
// (recruitFootHops -1) after it started on a known road. The walk can't get there from here: re-plan (another camp) at
// once, not after the head-out's 25 min. A head-out that started with unknown hops (the reach-off fallback) never trips it.
inline auto roadLost(const int fromHops, const int hopsNow) -> bool
{
    return fromHops >= 0 && hopsNow < 0;
}

// S415 R46: the walk a camp's head-out needs, from its foot hops (recruitFootHops). Live party crossings take a median
// 12-20 min a zone line (41.5.21/41.5.27: Valkurm -> La Theine 8-12, La Theine -> West Ronfaure 20), while the planner's
// straight-line price says 2-4: the estimate is the hop count at the low median. A camp whose estimate is over the
// head-out (kHeadOutCapMs, bot_ai.cpp kHeadOutCap) is left out of the pick when another camp fits (CampAvoid::fit).
inline constexpr std::int64_t kHopWalkMs    = 12 * 60 * 1000;
inline constexpr std::int64_t kHeadOutCapMs = 25 * 60 * 1000;

inline auto walkEstimateMs(const int hops) -> std::int64_t
{
    return hops < 0 ? -1 : static_cast<std::int64_t>(hops) * kHopWalkMs;
}

// Unknown hops (-1) are the reach test's business, not this one's: they fit here.
inline auto fitsHeadOut(const int hops) -> bool
{
    return hops < 0 || walkEstimateMs(hops) <= kHeadOutCapMs;
}

// S415 R29 (5): the head-out pickers' fallback, shared by startHeadOut's shape and watchCampLevel. `avoid` has `reach`
// (the reach test on) and `reachCut` (a camp was left out for reach only). Nothing picked with a reach cut: pick again
// with the reach test off (the failed-walk and wipe marks stay).
// S415 R46: an Avoid with `fit` / `fitCut` (a camp left out only because its walk is over the head-out) first picks again
// with that cut off and the reach test still on (the nearest-fitting rule gives way only when nothing fits).
template <typename Avoid, typename Pick>
auto pickWithReachFallback(Avoid& avoid, Pick&& pick) -> decltype(pick())
{
    auto got = pick();
    if constexpr (requires { avoid.fitCut; avoid.fit; })
    {
        if (!got && avoid.fitCut)
        {
            avoid.fit = false;
            got       = pick();
        }
    }
    if (!got && avoid.reachCut)
    {
        avoid.reach = false;
        got         = pick();
    }
    return got;
}

} // namespace bots::campreach
