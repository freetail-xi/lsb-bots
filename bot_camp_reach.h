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
#include <optional>
#include <string>
#include <vector>
#include <utility>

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
// S415 R46: hops known -> -1 is not progress, unless the camp's road is not foot only (`nonFoot`: a ferry, warp or dungeon
// road the foot hops can't follow; R46c), which keeps the R29 zone-not-seen test.
inline auto progressMade(Progress& p, const std::uint16_t camp, const std::int64_t walk, const std::uint16_t zone, const int hops,
                         const bool nonFoot = false) -> bool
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
    else if (p.fromHops >= 0 && !nonFoot)
    {
        made = false; // S415 R46: from a known road to none ("hops 4 -> -1") is not progress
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

// S415 R46: the walk a camp's head-out needs, from its foot hops (recruitFootHops). Live party crossings take a median
// 12-20 min a zone line (41.5.21/41.5.27: Valkurm -> La Theine 8-12, La Theine -> West Ronfaure 20), while the planner's
// straight-line price says 2-4: the estimate is the hop count at the low median. A camp whose estimate is over the
// head-out (kHeadOutCapMs, bot_ai.cpp kHeadOutCap) is left out of the pick when another camp fits (CampAvoid::fit).
// S415 R48: 15 min a foot line (was 12). Party legs run ~15-20 min a line live (members gather, rest, wait; 41.5.29
// Valkurm -> La Theine 1-15, La Theine -> West Ronfaure 17-20). With the 25-min head-out only 0-1 line camps fit; a camp
// 2+ lines away is "beyond it" (the fallback, a chained walk), unless nothing nearer is left.
inline constexpr std::int64_t kHopWalkMs    = 15 * 60 * 1000;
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

// The beyond-pick line's crowd clause. The fit-off retry ranks by foot hops, then spot count. It does not ask how many
// parties are already camping the zone (partiesCamping) or walking to it (remoteGoing). The clause is so the next run
// can see a pile (41.5.29: every Valkurm avg-11 pick was Ghelsba Outpost).
inline auto beyondCrowdClause(const int camping, const int walking) -> std::string
{
    return std::to_string(camping) + " camping, " + std::to_string(walking) + " already walking there";
}

// S415 R48b: when nothing fits the head-out (the fit-off retry), pickPartyCamp ranks the beyond camps nearest first: foot
// hops ascending, a zone with no foot road (-1) last, the camp spot count only breaking ties (more first). It ranked by
// spot count alone, so a 7-line camp with more spots could win over a 3-line one.
inline auto beyondBefore(const int hopsA, const int spotsA, const int hopsB, const int spotsB) -> bool
{
    const auto key = [](const int hops) { return hops < 0 ? 1'000'000 : hops; };
    if (key(hopsA) != key(hopsB))
    {
        return key(hopsA) < key(hopsB);
    }
    return spotsA > spotsB;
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

// S415 R48 item 4 (a): a head-out that ran out with progress chains to the SAME camp. The run-out notes the camp (zone,
// table row or kNoRow); the leader's next pick takes it once (one-shot, within kChainMs) and asks only that camp again
// (unsafe after a wipe, its walk failed, dry, or out of band / prey window: the normal pick's own tests). It re-picks
// only when that camp no longer passes them. 41.5.29: Kokoliru / Yayakiri (-> Fort Ghelsba) and Elotte / Jinri (-> KRT)
// re-picked a different far camp mid-route and started a new long walk.
inline constexpr std::int64_t  kChainMs = 5 * 60 * 1000;
inline constexpr std::uint16_t kNoRow   = 0xFFFF;

struct ChainCamp
{
    std::uint16_t zone{};
    std::uint16_t row{ kNoRow };
    std::int64_t  atMs{};
    std::int64_t  keepToMs{}; // S415 R49b: kept live past kChainMs while the landing hold delays the pick (keepUntil)
};

// S415 R49b: a chain row is live until the later of atMs + kChainMs and its keepToMs.
inline auto chainLive(const ChainCamp& row, const std::int64_t nowMs) -> bool
{
    return nowMs - row.atMs <= kChainMs || nowMs <= row.keepToMs;
}

// S415 R49b: the landing hold (bot_party_local.h headOutHoldMs) keeps the chain row live until the hold ends + this.
inline constexpr std::int64_t kChainAfterHoldMs = 2 * 60 * 1000;

struct ChainBook
{
    std::map<std::uint32_t, ChainCamp> rows;

    void note(const std::uint32_t leader, const std::uint16_t zone, const std::uint16_t row, const std::int64_t nowMs)
    {
        rows[leader] = ChainCamp{ zone, row, nowMs, 0 };
        if (rows.size() > 4096)
        {
            std::erase_if(rows, [&](const auto& r) { return !chainLive(r.second, nowMs); });
        }
    }

    // S415 R49b: the live row, not taken (the landing hold reads it before the pick).
    auto peek(const std::uint32_t leader, const std::int64_t nowMs) const -> std::optional<ChainCamp>
    {
        const auto it = rows.find(leader);
        if (it == rows.end() || !chainLive(it->second, nowMs))
        {
            return std::nullopt;
        }
        return it->second;
    }

    // S415 R49b: a live row stays live at least until untilMs (the landing hold's end + kChainAfterHoldMs).
    void keepUntil(const std::uint32_t leader, const std::int64_t untilMs, const std::int64_t nowMs)
    {
        const auto it = rows.find(leader);
        if (it != rows.end() && chainLive(it->second, nowMs))
        {
            it->second.keepToMs = std::max(it->second.keepToMs, untilMs);
        }
    }

    // One-shot: the record is gone after this, fresh or not.
    auto take(const std::uint32_t leader, const std::int64_t nowMs) -> std::optional<ChainCamp>
    {
        const auto it = rows.find(leader);
        if (it == rows.end())
        {
            return std::nullopt;
        }
        const auto row = it->second;
        rows.erase(it);
        if (!chainLive(row, nowMs))
        {
            return std::nullopt;
        }
        return row;
    }

    void drop(const std::uint32_t leader)
    {
        rows.erase(leader);
    }
};

// The pick with a chain: `same(chain)` asks only that camp (true: it still passes and was picked); otherwise, or with no
// fresh chain, `fresh()` is the normal pick. Returns the chain asked (for the log), or nullopt.
template <typename Same, typename Fresh>
auto pickChained(ChainBook& book, const std::uint32_t leader, const std::int64_t nowMs, Same&& same, Fresh&& fresh) -> std::optional<ChainCamp>
{
    const auto chain = book.take(leader, nowMs);
    if (chain && same(*chain))
    {
        return chain;
    }
    fresh();
    return chain;
}

// S415 R49 item 3b (PARTY_LOCAL_FIRST): the last leg. 41.5.31: 18 of 39 chained parties reached Ghelsba Outpost and never
// camped. Their 25-min head-out ran out ~1 min after the zone-in, short of the spot: the run-out dropped the walk and a full
// re-pick followed. A leader in the camp zone, or one foot line from it, gets kLastLegMs more, once per head-out (the
// extended deadline is remembered, so the extended walk running out again is the end).
inline constexpr std::int64_t kLastLegMs = 10 * 60 * 1000;

struct LastLeg
{
    std::int64_t extendedTo{}; // the deadline this leader's last extension set (ms)
    std::int64_t arrivedTo{};  // S415 R49d: the deadline the leader's walk had when it reached the camp zone (noteCampWalkArrived)
};

// untilMs: the head-out deadline that just ran out. hopsLeft: foot lines to the camp zone (0: in it; -1: unknown).
// True: extend to untilMs + kLastLegMs (recorded); false: the run-out stands.
inline auto lastLegExtends(LastLeg& row, const std::int64_t untilMs, const int hopsLeft) -> bool
{
    if (hopsLeft < 0 || hopsLeft > 1 || row.extendedTo == untilMs)
    {
        return false;
    }
    row.extendedTo = untilMs + kLastLegMs;
    return true;
}

// S415 R49b/R49c: a member's run-out against its leader's last leg. The member may think before its leader in the tick
// both run out: it waits (Defer) while the leader's own walk still has the deadline they share (regardless of the
// member's own hops, since the leader's hops decide the extension), at most kLegDecideMs; Adopt once the leader's outing
// (or campWalks after the leader arrived) carries that leader's recorded extension; else the run-out stands (AsBefore).
// joinOuting keeps a leader's expired outing for kLegDecideMs while the leader still holds it.
inline constexpr std::int64_t kLegDecideMs = 30 * 1000;

enum class MemberLeg : std::uint8_t
{
    AsBefore,
    Defer,
    Adopt,
};

// leadOuting: the leader's own outing still stands (same camp zone). walkUntilMs: its deadline, or campWalks' deadline
// after the leader arrived (0 if none); leadExtendedTo: that leader's LastLeg::extendedTo; ownUntilMs: the member's.
// S415 R49d: leadArrived: the leader actually arrived (in the camp zone within the stand distance, or noteCampWalkArrived
// ran for this walk). Without its outing, only an arrived leader's campWalks deadline is adopted (a dropped walk is not).
inline auto memberLastLeg(const bool leadOuting, const bool leadArrived, const std::int64_t walkUntilMs, const std::int64_t leadExtendedTo,
                          const std::int64_t ownUntilMs, const std::int64_t nowMs) -> MemberLeg
{
    if ((leadOuting || leadArrived) && walkUntilMs > ownUntilMs && walkUntilMs == leadExtendedTo && nowMs < walkUntilMs)
    {
        return MemberLeg::Adopt;
    }
    if (leadOuting && nowMs >= ownUntilMs && walkUntilMs == ownUntilMs && nowMs - ownUntilMs <= kLegDecideMs)
    {
        return MemberLeg::Defer;
    }
    return MemberLeg::AsBefore;
}

// S415 R49e: the stamp beside noteCampWalkArrived, only when the leader actually arrived (not a walk dropped in the zone).
inline void noteLegArrived(LastLeg& row, const bool arrived, const std::int64_t untilMs)
{
    if (arrived)
    {
        row.arrivedTo = untilMs;
    }
}

// S415 R49d/R49e: memberLastLeg's leadArrived for the campWalks fallback (no outing, a deadline): the leader is still in
// the camp zone, and stands at the spot or its walk with this deadline arrived (arrivedTo).
inline auto leadArrivedFor(const bool leadOuting, const std::int64_t walkMs, const bool leadInCampZone, const bool leadAtSpot,
                           const std::int64_t arrivedTo) -> bool
{
    return !leadOuting && walkMs != 0 && leadInCampZone && (leadAtSpot || arrivedTo == walkMs);
}

// joinOuting's expired-walk erase: kept while the leader's own outing still stands, for at most kLegDecideMs past it.
inline auto expiredOutingKept(const bool leadOuting, const std::int64_t untilMs, const std::int64_t nowMs) -> bool
{
    return leadOuting && nowMs - untilMs <= kLegDecideMs;
}

// S415 R49 item 3c (PARTY_LOCAL_FIRST): camp points a leader's in-zone walk gave up on ("stuck going to camp"). The next
// spot (and an in-zone re-pick) leaves out every point within kStuckSpotNear of one, for kStuckSpotMs. Per leader, at most
// kStuckSpotsMax rows (the oldest goes).
inline constexpr std::int64_t kStuckSpotMs   = 30 * 60 * 1000;
inline constexpr float        kStuckSpotNear = 15.0f;
inline constexpr std::size_t  kStuckSpotsMax = 8;

struct StuckSpot
{
    std::uint16_t zone{};
    float         x{};
    float         z{};
    std::int64_t  atMs{};
};

struct StuckSpots
{
    std::map<std::uint32_t, std::vector<StuckSpot>> rows;
    std::map<std::uint32_t, StuckSpot>              noneAt; // S415 R49c: last stand with no open alternative (suppresses per-tick retries/logs)

    void note(const std::uint32_t leader, const std::uint16_t zone, const float x, const float z, const std::int64_t nowMs)
    {
        auto& list = rows[leader];
        std::erase_if(list, [&](const StuckSpot& s) { return nowMs - s.atMs > kStuckSpotMs; });
        if (list.size() >= kStuckSpotsMax)
        {
            list.erase(list.begin());
        }
        list.push_back(StuckSpot{ zone, x, z, nowMs });
        if (rows.size() > 4096)
        {
            std::erase_if(rows, [&](const auto& r) { return r.second.empty() || nowMs - r.second.back().atMs > kStuckSpotMs; });
        }
    }

    auto near(const std::uint32_t leader, const std::uint16_t zone, const float x, const float z, const std::int64_t nowMs) const -> bool
    {
        const auto it = rows.find(leader);
        if (it == rows.end())
        {
            return false;
        }
        for (const auto& s : it->second)
        {
            const float dx = s.x - x;
            const float dz = s.z - z;
            if (s.zone == zone && nowMs - s.atMs <= kStuckSpotMs && dx * dx + dz * dz <= kStuckSpotNear * kStuckSpotNear)
            {
                return true;
            }
        }
        return false;
    }

    void noteNone(const std::uint32_t leader, const std::uint16_t zone, const float x, const float z, const std::int64_t nowMs)
    {
        noneAt[leader] = StuckSpot{ zone, x, z, nowMs };
        if (noneAt.size() > 4096)
        {
            std::erase_if(noneAt, [&](const auto& r) { return nowMs - r.second.atMs > kStuckSpotMs; });
        }
    }

    void clearNone(const std::uint32_t leader)
    {
        noneAt.erase(leader);
    }

    auto isNoneAt(const std::uint32_t leader, const std::uint16_t zone, const float x, const float z, const std::int64_t nowMs) const -> bool
    {
        const auto it = noneAt.find(leader);
        if (it == noneAt.end())
        {
            return false;
        }
        const auto& s  = it->second;
        const float dx = s.x - x;
        const float dz = s.z - z;
        return s.zone == zone && nowMs - s.atMs <= kStuckSpotMs && dx * dx + dz * dz <= 4.0f;
    }
};

// Indices of candidate (x, z) spots not near a stuck point of this leader in this zone (R49c: outside-zone picks too).
inline auto openSpotIndices(const StuckSpots& stuck, const std::uint32_t leader, const std::uint16_t zone,
                            const std::vector<std::pair<float, float>>& spots, const std::int64_t nowMs) -> std::vector<std::size_t>
{
    std::vector<std::size_t> open;
    open.reserve(spots.size());
    for (std::size_t i = 0; i < spots.size(); ++i)
    {
        const auto [x, z] = spots[i];
        if (!stuck.near(leader, zone, x, z, nowMs))
        {
            open.push_back(i);
        }
    }
    return open;
}

// The nearest candidate (x, z) to (fromX, fromZ) that is not near a stuck point of this leader in this zone. -1: none.
inline auto nextOpenSpot(const StuckSpots& stuck, const std::uint32_t leader, const std::uint16_t zone, const std::vector<std::pair<float, float>>& spots,
                         const float fromX, const float fromZ, const std::int64_t nowMs) -> int
{
    int   best  = -1;
    float best2 = 0.0f;
    for (std::size_t i = 0; i < spots.size(); ++i)
    {
        const auto [x, z] = spots[i];
        if (stuck.near(leader, zone, x, z, nowMs))
        {
            continue;
        }
        const float dx = x - fromX;
        const float dz = z - fromZ;
        const float d2 = dx * dx + dz * dz;
        if (best < 0 || d2 < best2)
        {
            best  = static_cast<int>(i);
            best2 = d2;
        }
    }
    return best;
}

} // namespace bots::campreach
