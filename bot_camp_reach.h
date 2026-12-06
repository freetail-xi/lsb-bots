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
    // S415 R38 (judgeWalk): the walk window, kept across this camp's head-outs. Hops left when it started (-1 unknown),
    // the walking time it has run (capped head-outs only: time stood between head-outs never counts), the strikes it gave
    // since the last progress, and where the current head-out started (zone-in or 10 yalms off it = still moving).
    int                        winHops{-1};
    std::int64_t               winWalkedMs{};
    int                        strikes{};
    std::int64_t               walkStartMs{-1};
    std::uint16_t              startZone{};
    float                      startX{};
    float                      startZ{};
};

inline auto progressSeen(const Progress& p, const std::uint16_t zone) -> bool
{
    return std::find(p.zones.begin(), p.zones.end(), zone) != p.zones.end();
}

// Called on the head-out's ticks: the first tick of a new head-out records where it started.
// S415 R38: now (ms) and the leader's x/z start the head-out's walking time and its "still moving" reference.
inline void progressStart(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops,
                          const std::int64_t now = -1, const float x = 0.0f, const float z = 0.0f)
{
    if (p.camp == camp && p.walk == walk)
    {
        return;
    }
    if (p.camp != camp)
    {
        p.zones.clear();
        p.winHops     = hops;
        p.winWalkedMs = 0;
        p.strikes     = 0;
    }
    else if (p.winHops < 0 && hops >= 0 && p.winWalkedMs == 0)
    {
        p.winHops = hops;
    }
    p.walkStartMs = now;
    p.startZone   = zone;
    p.startX      = x;
    p.startZ      = z;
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

// S415 R38: the camp walk judge. Zone crossings take a median 12-20 min live (Valkurm -> La Theine 12.1, La Theine ->
// W.Ronfaure 19.8), so a capped 10-min head-out with no hop progress was most often a walk half way across one zone, and
// two of them dropped camps one hop short. A walk now strikes only when it made NO hop progress (hops to camp not
// reduced; hops unknown: no new zone) over a window of max(10 min, 1.6 x the planner's priced time for the current hop),
// at most 30 min, of walking time (capped head-outs added up; standing between head-outs does not count). Progress resets
// the window and the strikes. Within 1 hop of the camp and still moving (zoned, or 10+ yalms from where the head-out
// started) it does not strike, up to kNearMovingMaxMs of walking with no progress and only before its first strike (a
// truly stuck walk still drops: a moving one 1 hop out by kNearMovingMaxMs + one window).
// kFailsToAvoid strikes since the last progress drop the camp (Strike's `drop`; the caller forces the avoid).
inline constexpr std::int64_t kWalkWindowMinMs = 10 * 60 * 1000;
inline constexpr std::int64_t kWalkWindowMaxMs = 30 * 60 * 1000;
inline constexpr int          kWalkWindowTenths = 16; // 1.6 x the hop's priced time
inline constexpr std::int64_t kNearMovingMaxMs = 2 * kWalkWindowMaxMs;
inline constexpr float        kMovedYalms      = 10.0f;

// hopSecs: the planner's priced seconds for the hop from where the leader stands (<= 0: unknown -> the 10-min floor).
inline auto walkWindowMs(const double hopSecs) -> std::int64_t
{
    if (!(hopSecs > 0.0))
    {
        return kWalkWindowMinMs;
    }
    const auto priced = static_cast<std::int64_t>(hopSecs * 1000.0 * kWalkWindowTenths / 10.0);
    return std::clamp(priced, kWalkWindowMinMs, kWalkWindowMaxMs);
}

enum class WalkKind : std::uint8_t
{
    Progress,   // hops reduced (or a new zone): not counted, window reset
    InWindow,   // no progress yet, the window has not run out: not counted
    NearMoving, // within 1 hop and still moving: not counted
    Strike,     // counted (noteCampWalkFail)
};

struct WalkVerdict
{
    WalkKind     kind{ WalkKind::Strike };
    int          fromHops{-1}; // the window's hops (Progress: before the reset)
    int          toHops{-1};
    std::int64_t walkedMs{};   // walking time in the window at this cap
    std::int64_t windowMs{};
    bool         drop{};       // Strike: kFailsToAvoid strikes since the last progress
};

// A capped head-out toward `camp` in `zone` with `hops` left, standing at x/z at `now`.
inline auto judgeWalk(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops, const double hopSecs,
                      const float x, const float z, const std::int64_t now) -> WalkVerdict
{
    WalkVerdict v;
    v.toHops   = hops;
    v.windowMs = walkWindowMs(hopSecs);
    if (p.camp != camp || p.walk != walk)
    {
        return v; // a head-out whose start was not seen counts as before
    }
    if (p.walkStartMs >= 0 && now > p.walkStartMs)
    {
        p.winWalkedMs += now - p.walkStartMs;
    }
    p.walkStartMs = -1;
    v.fromHops    = p.winHops;
    v.walkedMs    = p.winWalkedMs;
    bool made     = false;
    if (hops >= 0 && p.winHops >= 0)
    {
        made = hops < p.winHops;
    }
    else
    {
        made = !progressSeen(p, zone);
    }
    if (!progressSeen(p, zone))
    {
        p.zones.push_back(zone);
    }
    if (made)
    {
        p.winHops     = hops;
        p.winWalkedMs = 0;
        p.strikes     = 0;
        v.kind        = WalkKind::Progress;
        return v;
    }
    if (p.winHops < 0 && hops >= 0)
    {
        p.winHops = hops;
    }
    if (p.winWalkedMs < v.windowMs)
    {
        v.kind = WalkKind::InWindow;
        return v;
    }
    const float dx    = x - p.startX;
    const float dz    = z - p.startZ;
    const bool  moved = zone != p.startZone || dx * dx + dz * dz >= kMovedYalms * kMovedYalms;
    if (hops >= 0 && hops <= 1 && moved && p.strikes == 0 && p.winWalkedMs < kNearMovingMaxMs)
    {
        v.kind = WalkKind::NearMoving;
        return v;
    }
    ++p.strikes;
    p.winWalkedMs = 0; // the next strike needs a whole window more
    v.kind        = WalkKind::Strike;
    v.drop        = p.strikes >= kFailsToAvoid;
    return v;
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
