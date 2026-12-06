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
    // since the last progress. R38b: when the last strike and the last cap were (staleness, kAvoidMs), the distance to the
    // next line toward the camp when the window started (-1 unknown: "moving" = it shrank), and whether the one
    // NearMoving window was used.
    int                        winHops{-1};
    std::int64_t               winWalkedMs{};
    int                        strikes{};
    std::int64_t               walkStartMs{-1};
    std::int64_t               lastStrikeMs{-1};
    std::int64_t               lastJudgeMs{-1};
    float                      winLineDist{-1.0f};
    bool                       nearUsed{};
};

inline auto progressSeen(const Progress& p, const std::uint16_t zone) -> bool
{
    return std::find(p.zones.begin(), p.zones.end(), zone) != p.zones.end();
}

// S415 R38b: a new walk window from here (hops left, the distance to the next line); strikes kept unless `fresh`.
inline void newWindow(Progress& p, const int hops, const float lineDist, const bool fresh)
{
    p.winHops     = hops;
    p.winWalkedMs = 0;
    p.winLineDist = lineDist;
    p.nearUsed    = false;
    if (fresh)
    {
        p.strikes      = 0;
        p.lastStrikeMs = -1;
    }
}

// Called on the head-out's ticks: the first tick of a new head-out records where it started.
// S415 R38: now (ms) starts the head-out's walking time. R38b: lineDist = the leader's distance to the next line toward
// the camp (bot_route.cpp footLineDistance; -1 unknown). A fresh window (strikes forgotten) on another camp, a head-out
// that starts farther out than the window's hops, or a window idle kAvoidMs (no cap judged toward this camp that long);
// strikes alone are forgotten kAvoidMs after the last one.
inline void progressStart(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops,
                          const std::int64_t now = -1, const float lineDist = -1.0f)
{
    if (p.camp == camp && p.walk == walk)
    {
        return;
    }
    if (p.camp != camp)
    {
        p.zones.clear();
        newWindow(p, hops, lineDist, true);
        p.lastJudgeMs = -1;
    }
    else if (now >= 0 && p.lastJudgeMs >= 0 && now - p.lastJudgeMs > kAvoidMs)
    {
        newWindow(p, hops, lineDist, true);
    }
    else if (hops >= 0 && (p.winHops < 0 || hops > p.winHops))
    {
        newWindow(p, hops, lineDist, true);
    }
    if (now >= 0 && p.lastStrikeMs >= 0 && now - p.lastStrikeMs > kAvoidMs)
    {
        p.strikes      = 0;
        p.lastStrikeMs = -1;
    }
    p.walkStartMs = now;
    p.camp        = camp;
    p.walk        = walk;
    p.fromHops    = hops;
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
// the window and the strikes.
// R38b:
// - NearMoving: the window ran out within 1 hop of the camp while the leader got nearer the next line toward the camp
//   than it was when the window started (by kMovedYalms; bouncing between zones or back to the same stall point is not
//   moving): one more window, once. Then it strikes as any other walk.
// - After a strike the next window is kWalkWindowMinMs: the first strike already proved a whole window with no progress.
// - The second strike within kAvoidMs of the first forces the drop (`drop`); older strikes are forgotten (progressStart).
inline constexpr std::int64_t kWalkWindowMinMs = 10 * 60 * 1000;
inline constexpr std::int64_t kWalkWindowMaxMs = 30 * 60 * 1000;
inline constexpr int          kWalkWindowTenths = 16; // 1.6 x the hop's priced time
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
    NearMoving, // within 1 hop, nearer the next line: one more window, not counted
    Strike,     // counted (noteCampWalkFail)
};

struct WalkVerdict
{
    WalkKind     kind{ WalkKind::Strike };
    int          fromHops{-1}; // the window's hops (Progress: before the reset)
    int          toHops{-1};
    std::int64_t walkedMs{};   // walking time in the window at this cap
    std::int64_t windowMs{};
    bool         drop{};       // Strike: the second strike within kAvoidMs
    bool         oldStrike{};  // the R29 judge (progress over this head-out alone) would have counted it
};

// A capped head-out toward `camp` in `zone` with `hops` left, `lineDist` from the next line toward the camp, at `now`.
inline auto judgeWalk(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops, const double hopSecs,
                      const float lineDist, const std::int64_t now) -> WalkVerdict
{
    WalkVerdict v;
    v.toHops   = hops;
    v.windowMs = walkWindowMs(hopSecs);
    if (p.camp != camp || p.walk != walk)
    {
        v.oldStrike = true;
        return v; // a head-out whose start was not seen counts as before
    }
    if (p.walkStartMs >= 0 && now > p.walkStartMs)
    {
        p.winWalkedMs += now - p.walkStartMs;
    }
    p.walkStartMs = -1;
    p.lastJudgeMs = now;
    v.fromHops    = p.winHops;
    v.walkedMs    = p.winWalkedMs;
    const bool seen = progressSeen(p, zone);
    v.oldStrike     = !(hops >= 0 && p.fromHops >= 0 ? hops < p.fromHops : !seen);
    const bool made = hops >= 0 && p.winHops >= 0 ? hops < p.winHops : !seen;
    if (!seen)
    {
        p.zones.push_back(zone);
    }
    if (made)
    {
        newWindow(p, hops, lineDist, true);
        v.kind = WalkKind::Progress;
        return v;
    }
    if (p.winHops < 0 && hops >= 0)
    {
        p.winHops = hops;
    }
    const auto window = p.strikes > 0 ? kWalkWindowMinMs : v.windowMs;
    v.windowMs        = window;
    if (p.winWalkedMs < window)
    {
        v.kind = WalkKind::InWindow;
        return v;
    }
    const bool nearer = lineDist >= 0.0f && p.winLineDist >= 0.0f && lineDist <= p.winLineDist - kMovedYalms;
    if (hops >= 0 && hops <= 1 && nearer && !p.nearUsed && p.strikes == 0)
    {
        p.nearUsed    = true;
        p.winWalkedMs = 0; // one more window
        p.winLineDist = lineDist;
        v.kind        = WalkKind::NearMoving;
        return v;
    }
    const bool recent = p.lastStrikeMs >= 0 && now - p.lastStrikeMs <= kAvoidMs;
    p.strikes         = recent ? p.strikes + 1 : 1;
    p.lastStrikeMs    = now;
    const bool used   = p.nearUsed;
    newWindow(p, hops, lineDist, false);
    p.nearUsed = used; // no second NearMoving before progress
    v.kind     = WalkKind::Strike;
    v.drop     = p.strikes >= kFailsToAvoid;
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
