#pragma once

// When a party walk's 60s no-progress clock is running.
// No server types: tests/recruit_test.cc compiles this header alone.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

// Party follow, a recruit yank, a camp walk, the meet, a real follow, and the starter yank.
inline auto partyWalkLabel(const std::string_view what) -> bool
{
    return what == "pfollow" || what == "follow" || what == "recruit" || what == "camp" || what == "party" || what == "starter";
}

// An instant party hop ends these walks. "follow" is the name a cross-zone follow uses when
// MOVE_PARTY is off; leaving that walk running keeps the bot on the old route after the hop.
inline auto dropsPartyRoute(const std::string_view what) -> bool
{
    return partyWalkLabel(what);
}

// MOVE_FALLBACK_SECONDS 0 arms nothing. Every party label arms while it is on: a bot standing on the
// snapped zone-line stand keeps the clock. (A leftover battle target is cleared, not clocked: pauseStep.)
inline auto stallArms(const std::string_view label, const std::uint32_t fallbackSeconds) -> bool
{
    return fallbackSeconds > 0 && partyWalkLabel(label);
}

// Within 5 yalms is "arrived" for a shop, a warp NPC, a dock, or a citizen, so the clock starts over.
// partyLine: a party walk measured against a zone line's snapped stand. Standing there has not
// crossed the line, so that proximity is not progress (the silent zone-line freeze).
// Gaining 5 yalms on the target, or still walking on, is progress for both.
inline auto stallResets(const bool partyLine, const bool withinFive, const bool gained, const bool walkedOn) -> bool
{
    if (gained || walkedOn)
    {
        return true;
    }
    return withinFive && !partyLine;
}

// The clock is due when it is armed, this tick was not progress, and the window has elapsed.
inline auto stallDue(const bool armed, const bool resets, const std::uint32_t elapsed, const std::uint32_t fallbackSeconds) -> bool
{
    if (!armed || resets || fallbackSeconds == 0)
    {
        return false;
    }
    return elapsed >= fallbackSeconds;
}

// One "stalled at <line>" line per stand. The next tick of the same stall stays quiet.
inline auto stallLog(const bool due, const bool alreadyLogged) -> bool
{
    return due && !alreadyLogged;
}

// What a paused walk's battle target is fighting. A mob on this bot, a party member, an alliance
// member, or a pet, avatar, or wyvern whose master is one of those is a real fight. A dead mob,
// or one fighting nobody, or nobody of ours, is a leftover target.
struct TargetSeen
{
    bool foe{};        // the bot has a battle target and is not engaged
    bool foeDead{};
    bool onNobody{};
    bool onSelf{};
    bool onParty{};    // the mob's target is in this bot's party
    bool onAlliance{}; // ... or in another party of the same alliance
    bool onOurPet{};   // ... or is a pet whose master is this bot, its party, or its alliance
};

inline auto staleTarget(const TargetSeen& seen) -> bool
{
    if (!seen.foe)
    {
        return false;
    }
    if (seen.foeDead || seen.onNobody)
    {
        return true;
    }
    return !(seen.onSelf || seen.onParty || seen.onAlliance || seen.onOurPet);
}

// What routeToZone does with a paused walk. A stale target is cleared and the walk goes on this
// same tick: no clock, so a dead deck mob cannot pull a bot off a ferry and a walk with no record
// yet cannot freeze. Anything else (engaged, dead, a real fight) waits as before.
enum class PauseStep
{
    Wait,
    ClearAndWalk,
};

inline auto pauseStep(const TargetSeen& seen) -> PauseStep
{
    return staleTarget(seen) ? PauseStep::ClearAndWalk : PauseStep::Wait;
}

// routeToZone was not called for a while (a fight path, a rest, a menu that returns first).
// The clock restarts: that gap is not time spent standing at the line. thinkMs is how often this
// bot thinks (AWAY_THINK_EVERY x 400 ms): a slow-thinking bot's normal cadence is never a gap, or
// the clock would restart on every call and never fire.
inline auto stallGapMs(const std::int64_t thinkMs) -> std::int64_t
{
    return thinkMs * 2 > 5000 ? thinkMs * 2 : 5000;
}

inline auto stallResumeRestarts(const bool clockOn, const std::int64_t gapMs, const std::int64_t thinkMs) -> bool
{
    return clockOn && gapMs > stallGapMs(thinkMs);
}

// routeToZone drove this walk within two of the bot's think slots (never under 5 s, so a lagging
// server tick or one skipped think does not drop a walk that is still being driven).
inline auto walkDrivenRecently(const std::int64_t gapMs, const std::int64_t thinkMs) -> bool
{
    return gapMs >= 0 && gapMs <= stallGapMs(thinkMs);
}

// The late empty-zone idle stand lets a party walk run only while it is a live one: the bot is in
// a party, the walk is in use, it was driven recently, and its goal zone is not where the bot
// already stands. A finished or abandoned walk stays in gWalks (a member kicked mid-pfollow, a
// party that disbanded, a walk its caller stopped driving).
inline auto partyWalkActive(const std::string_view label, const bool used, const bool inParty, const bool goalSet, const bool inGoalZone, const bool drivenRecently) -> bool
{
    return partyWalkLabel(label) && used && inParty && goalSet && !inGoalZone && drivenRecently;
}

// A party walk that reached the snapped stand steps on toward the line. Once started for this
// line and hop it stays in charge until the hop changes (crossed, replanned, new snap), so guardWalk
// never pulls it back to the stand and the two never take turns.
inline auto stepOnNow(const bool partyWalk, const bool alreadyStepping, const bool atStand) -> bool
{
    return partyWalk && (alreadyStepping || atStand);
}

// The tick the step-on first latches for a hop. The clock's distance was measured against the
// snapped stand; from here it measures against the line, so its baseline moves to the line too.
inline auto stepOnLatches(const bool partyWalk, const bool alreadyStepping, const bool atStand) -> bool
{
    return !alreadyStepping && stepOnNow(partyWalk, alreadyStepping, atStand);
}

// Re-base the no-progress baseline (distance, last moving spot, previous window) to the line.
// progressAt is kept: the time already stood at the stand still counts.
template <typename Clock, typename Pos>
void stepOnRebase(Clock& walk, const float distToLine, const Pos& at)
{
    walk.progressDist    = distToLine;
    walk.progressPos     = at;
    walk.progressHasPrev = false;
}

// S415 R1. A stand snapped from far away (snappedFar) is judged once more when the bot is within nearYalms of the line:
// lineStandPoint keeps the stand on the floor the bot stood on when it was snapped. Only a stand that exists.
inline auto standResnap(const bool standSet, const bool sameLine, const bool snappedFar, const float flatToLine, const float nearYalms) -> bool
{
    return standSet && sameLine && snappedFar && flatToLine <= nearYalms;
}

// S415 R2. "No stand" judged from far away is not final either. lineStandPoint keeps the stand within 8 yalms of the
// bot's height, so from 500 yalms across a field (12-27 yalms lower or higher than the line) it is None almost always.
// That None is judged once more when the bot is within nearYalms; one re-judge per hop (the caller clears judgedFar).
inline auto noStandResnap(const bool noneSet, const bool sameLine, const bool judgedFar, const float flatToLine, const float nearYalms) -> bool
{
    return noneSet && sameLine && judgedFar && flatToLine <= nearYalms;
}

// S415 R2. The walk to a far line with no stand plans its own route on the navmesh. The navmesh search
// (Detour, 2048 nodes) gives up on a far goal behind a hill or a ravine and returns a "partial" path to the
// node nearest the goal in a straight line: a dead end. Every re-query from there returns the same dead end,
// so the bot stands still until the 60 s clock fails the walk (the log showed many bots stalled at the same
// point: West Ronfaure -335,-24,-142 for z2sc, Batallia x 43-51 for z2x0, Meriphataud -438.8,-9.2,190.4).
// Full:    the forward search reached the goal.
// Reverse: the forward search was partial; the search from the goal back to the bot reached the bot.
// Joined:  both were partial; a third search joined their two ends.
// Partial: no full route: the forward partial path, as before (the clock still fails it).
enum class FarRoute : std::uint8_t
{
    None = 0,
    Full,
    Reverse,
    Joined,
    Partial,
};

inline auto farRouteKind(const bool fwdOk, const bool fwdPartial, const bool revOk, const bool revPartial, const bool midOk, const bool midPartial) -> FarRoute
{
    if (fwdOk && !fwdPartial)
    {
        return FarRoute::Full;
    }
    if (revOk && !revPartial)
    {
        return FarRoute::Reverse;
    }
    if (fwdOk && revOk && midOk && !midPartial)
    {
        return FarRoute::Joined;
    }
    return fwdOk ? FarRoute::Partial : FarRoute::None;
}

inline constexpr auto farRouteLabel(const FarRoute kind) -> const char*
{
    switch (kind)
    {
        case FarRoute::Full: return "full";
        case FarRoute::Reverse: return "reverse";
        case FarRoute::Joined: return "joined";
        case FarRoute::Partial: return "partial";
        case FarRoute::None: break;
    }
    return "none";
}

// The walking order of a route. fwd: points from the bot (start excluded). mid: from fwd's end to rev's end.
// rev: points of the search from the goal (goal excluded), so its last point is near the bot side; it is
// walked backwards and the goal appended. Reverse uses rev alone, Joined all three, Full and Partial fwd alone.
template <typename Pos>
auto farRoutePoints(const FarRoute kind, const std::vector<Pos>& fwd, const std::vector<Pos>& mid, const std::vector<Pos>& rev, const Pos& goal) -> std::vector<Pos>
{
    std::vector<Pos> out;
    if (kind == FarRoute::Full || kind == FarRoute::Partial)
    {
        return fwd;
    }
    if (kind == FarRoute::None)
    {
        return out;
    }
    if (kind == FarRoute::Joined)
    {
        out.insert(out.end(), fwd.begin(), fwd.end());
        out.insert(out.end(), mid.begin(), mid.end());
    }
    for (auto it = rev.rbegin(); it != rev.rend(); ++it)
    {
        out.push_back(*it);
    }
    out.push_back(goal);
    return out;
}

// S415 R3. Only a route that reaches the line is walked. Partial (the forward dead end) and None are the old
// walk at the origin, with no far search on top.
inline constexpr auto farRouteWalked(const FarRoute kind) -> bool
{
    return kind == FarRoute::Full || kind == FarRoute::Reverse || kind == FarRoute::Joined;
}

// S415 R4. Chained partials. A Partial plan's end is the closest point to the line the search got to (the 2048-node
// limit cuts a long search short, not only a dead end). It is walked to that end as one link of a chain, then planned
// again from there, while: fewer than maxLinks links were taken on this hop, and the new link ends at least `margin`
// yalms (flat, to the aim) closer than the bar. The bar is the start's distance for the first link, the previous
// link's end once that end was reached, and the previous link's own bar when a link was left early (a fight, off the
// route): a link that ends where the last one did (a true dead end) is final, and the old walk takes over.
inline auto farChainLink(const int links, const int maxLinks, const float endFlat, const float barFlat, const float margin) -> bool
{
    return links < maxLinks && endFlat + margin <= barFlat;
}

inline auto farChainBar(const bool chained, const bool reachedEnd, const float prevEnd, const float prevBar, const float startFlat) -> float
{
    if (!chained)
    {
        return startFlat;
    }
    return reachedEnd ? prevEnd : prevBar;
}

// S415 R4. What the far walk follows: a route that reaches the line, or a Partial taken as a chain link.
inline constexpr auto farRouteFollowed(const FarRoute kind, const bool chainLink) -> bool
{
    return farRouteWalked(kind) || (kind == FarRoute::Partial && chainLink);
}

// S415 R3. Whether the far walk may spend a new plan (up to three far searches). planned: a plan exists for this
// line and hop. A None plan, or a Partial that is not a chain link (R4), is final for the hop (the old walk takes over,
// no searches every 10 s); a followed route (or chain link) is planned again only when due (kFarReplan, or at a
// chain link's end) and at most maxPlans times per hop.
inline auto farPlanAgain(const bool planned, const FarRoute kind, const bool chainLink, const int plans, const int maxPlans, const bool due) -> bool
{
    if (plans >= maxPlans)
    {
        return false;
    }
    if (!planned)
    {
        return true;
    }
    return farRouteFollowed(kind, chainLink) && due;
}

// Where a walker on the route picks up (S415 R3). fresh: the route was just planned from where the bot stands and
// no leg was walked yet, so it starts at `from` with no radius check (findPath drops the start point, so the first
// corner can be hundreds of yalms off in an open field). Otherwise: the route SEGMENT nearest the bot at or after
// `from`, measured flat to the closest point on the segment, which must be within maxYalms flat and maxDy in
// height (the segment's height there; a later loop of a switchback overhead is not a pick). The walker goes on to
// the segment's end point, or to its start when the closest point is the start itself. Ties (strict <) stay on the
// earlier segment. -1: nothing in reach, so plan again.
template <typename Pos>
auto farRouteResume(const std::vector<Pos>& route, const std::size_t from, const Pos& at, const float maxYalms, const float maxDy, const bool fresh) -> long
{
    if (from >= route.size())
    {
        return -1;
    }
    if (fresh)
    {
        return static_cast<long>(from);
    }
    long  best     = -1;
    float bestD    = maxYalms * maxYalms;
    const auto try_ = [&](const std::size_t target, const float px, const float py, const float pz)
    {
        if (std::fabs(py - at.y) > maxDy)
        {
            return;
        }
        const float dx = px - at.x;
        const float dz = pz - at.z;
        const float d  = dx * dx + dz * dz;
        if (d < bestD || (best < 0 && d <= bestD))
        {
            bestD = d;
            best  = static_cast<long>(target);
        }
    };
    try_(from, route[from].x, route[from].y, route[from].z);
    for (std::size_t i = from; i + 1 < route.size(); ++i)
    {
        const auto& a   = route[i];
        const auto& b   = route[i + 1];
        const float sx  = b.x - a.x;
        const float sz  = b.z - a.z;
        const float len = sx * sx + sz * sz;
        float       t   = len > 0.0f ? ((at.x - a.x) * sx + (at.z - a.z) * sz) / len : 0.0f;
        t               = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        try_(t > 0.0f ? i + 1 : i, a.x + t * sx, a.y + t * (b.y - a.y), a.z + t * sz);
    }
    return best;
}

// S415 R1. A party walk that stalled at a line takes one other line to the same zone per trip before it fails.
inline auto stallRetryOk(const bool partyWalk, const bool alreadyRetried, const bool otherLine) -> bool
{
    return partyWalk && !alreadyRetried && otherLine;
}

// S415 R12 (routing fix, no switch): a learned, decaying per-line stall penalty for the hop planner.
// Every "stalled at" a line (the 60 s no-progress clock firing on a line hop, any trip) adds one to the line's
// score; the score halves every kLineStallHalfLifeMs; a walk that crosses the line takes kLineStallCredit off.
// The planner prices the line kLineStallSeconds per stall above the first kLineStallFree (one stall can be the
// bot's own: a fight, a pull), at most kLineStallMax. The penalty is a preference only: the hop cap is judged
// on the walk's real seconds, so a penalised only road is still taken.
// S415 R13: the planner's search costs are real seconds only (the penalty is not in Search::dist). The penalty
// orders candidate lines (nearestExit: next-best line, partyStallRetry, takeNextLine, route out) only.
// S415 R14: the R13 alternative-line re-plan is gone; the search has no penalty input at all.
inline constexpr std::int64_t kLineStallHalfLifeMs = 30LL * 60 * 1000;
inline constexpr float        kLineStallFree       = 1.0f;
inline constexpr float        kLineStallSeconds    = 60.0f;
inline constexpr float        kLineStallMax        = 600.0f;
inline constexpr float        kLineStallCredit     = 0.5f;
inline constexpr float        kLineStallForget     = 0.05f; // below this the entry is dropped

struct LineStall
{
    float        score{};    // decayed stall count at atMs
    std::int64_t atMs{};
    int          stalls{};   // stalls counted in total (the log line)
    float        loggedPen{}; // penalty the last "penalised" line named
    std::int64_t loggedMs{};
};

inline auto lineStallDecayed(const float score, const std::int64_t fromMs, const std::int64_t nowMs, const std::int64_t halfLifeMs = kLineStallHalfLifeMs) -> float
{
    if (score <= 0.0f)
    {
        return 0.0f;
    }
    if (nowMs <= fromMs || halfLifeMs <= 0)
    {
        return score;
    }
    return score * static_cast<float>(std::exp2(-static_cast<double>(nowMs - fromMs) / static_cast<double>(halfLifeMs)));
}

inline auto lineStallPenalty(const float score, const float freeStalls = kLineStallFree, const float perStall = kLineStallSeconds, const float maxSeconds = kLineStallMax)
    -> float
{
    const float over = score - freeStalls;
    if (!(over > 0.0f))
    {
        return 0.0f;
    }
    const float pen = over * perStall;
    return pen > maxSeconds ? maxSeconds : pen;
}

// The penalty now (decayed to nowMs). Read-only: the planner prices lines with it.
inline auto lineStallPenaltyAt(const LineStall& row, const std::int64_t nowMs) -> float
{
    return lineStallPenalty(lineStallDecayed(row.score, row.atMs, nowMs));
}

// One stall at the line. Returns the new decayed score.
inline auto lineStallAdd(LineStall& row, const std::int64_t nowMs) -> float
{
    row.score = lineStallDecayed(row.score, row.atMs, nowMs) + 1.0f;
    row.atMs  = nowMs;
    ++row.stalls;
    return row.score;
}

// A walk crossed the line. Returns the new score; at or under kLineStallForget the caller drops the row.
inline auto lineStallCross(LineStall& row, const std::int64_t nowMs) -> float
{
    const float left = lineStallDecayed(row.score, row.atMs, nowMs) - kLineStallCredit;
    row.score        = left > 0.0f ? left : 0.0f;
    row.atMs         = nowMs;
    return row.score;
}

// "line N penalised" once the penalty is on, then again when it has grown by about a stall's seconds (90%: the
// decay between two stalls takes a little off), or a minute after the last line when it grew at all. A falling
// penalty is not logged.
inline auto lineStallLogDue(const LineStall& row, const float pen, const std::int64_t nowMs) -> bool
{
    if (!(pen > 0.0f))
    {
        return false;
    }
    if (row.loggedMs == 0 || pen >= row.loggedPen + 0.9f * kLineStallSeconds)
    {
        return true;
    }
    return nowMs - row.loggedMs >= 60'000 && pen > row.loggedPen;
}

// S415 R13: a row whose decayed score fell to kLineStallForget is dropped when it is read.
inline auto lineStallForgotten(const LineStall& row, const std::int64_t nowMs) -> bool
{
    return lineStallDecayed(row.score, row.atMs, nowMs) <= kLineStallForget;
}

// S415 R13: one candidate line, for the order in which lines are tried (nearestExit) and the alternative pick.
struct LineOption
{
    std::uint32_t index{};
    float         walkSec{}; // the bot's walk to the line
    float         pen{};     // lineStallPenaltyAt now
};

// The order: walk seconds plus the learned penalty, lowest first; the first of equal ones wins.
inline auto lineOrderSeconds(const LineOption& option) -> float
{
    return option.walkSec + option.pen;
}

inline auto lineStallPick(const std::vector<LineOption>& options) -> std::optional<std::uint32_t>
{
    std::optional<std::uint32_t> best;
    float                        bestSec = std::numeric_limits<float>::infinity();
    for (const auto& option : options)
    {
        const float sec = lineOrderSeconds(option);
        if (sec < bestSec)
        {
            bestSec = sec;
            best    = option.index;
        }
    }
    return best;
}

// WALKS2 B: a long walk's via point (bot_ai.cpp viaFor) is a waypoint to pass, within kViaDone. pathNear asked for the
// via with the WALK's stop-short distance (within * 0.75), and CPathFind::FollowPath ends a stop-short path at that
// distance + kPathStopSlack from its destination. A camp walk to a raw camp point stands 30 yalms off (kHeadOutNear:
// 22.5 to the path), so the leader stopped 22.7 yalms short of its via, the via was never passed, and every later query
// answered "found" with a path that was already over: the leader stood still until guardWalk's 30 s said "stuck"
// (41.5.38: Ninizoto 13 and Thogg 11 "can't reach the camp point" lines, every one a walk of 73 yalms or more; the one
// walk under kViaFrom, 49 yalms, arrived in 16 s). The via is asked for with viaStop: never further than kViaStop.
// Fix round: kViaStop 2.0 (was 3.5): the done test is 3D and the path's last node is snapped, so 0.3 yalms of margin
// could be lost on a slope. kViaFrom lives here so the test reads the real number. A via asked kViaAsks times without
// being passed (a partial path that ends short of it) is dropped and the walk goes to its goal (viaSpent).
inline constexpr float kViaFrom       = 50.0f; // viaFor: a walk this long or longer goes through a via
inline constexpr float kViaDone       = 4.0f;
inline constexpr float kPathStopSlack = 0.2f;
inline constexpr float kViaStop       = 2.0f;
inline constexpr int   kViaAsks       = 3;

inline constexpr auto viaSpent(const int asks) -> bool
{
    return asks >= kViaAsks;
}

inline constexpr auto viaStop(const float within) -> float
{
    return within < kViaStop ? within : kViaStop;
}

// The bot ends a path asked with this stop-short distance inside the via's done range.
inline constexpr auto viaPassedAt(const float stop) -> bool
{
    return stop + kPathStopSlack < kViaDone;
}

// WALKS2 fix round (C): the dead line's crossing (bot_route.cpp deadLineCross) is only for a bot that walked to the end
// of what the mesh allows toward the line. A stall anywhere else in the zone (a fight at the landing, a far search still
// waiting on the budget, a snag by the entrance) is handled as before the round. Evidence, any one of:
// - nearLine: the bot is within the stand's judging range of the line itself (kMeshResnapFar);
// - standReached: the line has a snapped stand and the bot is at it or stepping on from it;
// - the far planner is finished on this hop with a Partial that is not a chain link (a link that gained nothing: the
//   true dead end, JOB_FINDINGS' "partial final ... at -6.0,-25.7,-206.0") and the bot stands within kDeadEndNear of
//   that plan's end;
// - guardStuck: guardWalk gave up on a stand snapped from far (no far plan exists on that path), after the bot gained
//   kDeadEndGain or more toward the line on this hop.
// No fixed point is tested: a bot in from Pashhow starts nearer the line than one from North Gustaberg.
struct DeadEndFacts
{
    bool  nearLine{};
    bool  standReached{};
    bool  farFinal{};
    float toFarEnd{ -1.0f }; // flat, to the final plan's last point (-1: no such plan)
    bool  guardStuck{};
    float gained{};          // flat yalms nearer the line than where this hop began
};

inline constexpr float kDeadEndNear = 40.0f;
inline constexpr float kDeadEndGain = 50.0f;

inline constexpr auto deadEndReached(const DeadEndFacts& f) -> bool
{
    if (f.nearLine || f.standReached)
    {
        return true;
    }
    if (f.farFinal && f.toFarEnd >= 0.0f && f.toFarEnd <= kDeadEndNear)
    {
        return true;
    }
    return f.guardStuck && f.gained >= kDeadEndGain;
}

// The crossing's travel() was refused (a zone-loop hold, a priced bazaar): the walk waits and tries again on the next
// stall tick, for kDeadRefusedMs from the first refusal; then the stall is handled as before the round (Old), and a
// later refusal starts a new wait. A wait not looked at for kDeadRefusedStaleMs past its end starts over.
inline constexpr std::int64_t kDeadRefusedMs      = 2 * 60 * 1000;
inline constexpr std::int64_t kDeadRefusedStaleMs = 60 * 1000;

enum class DeadRefused : std::uint8_t
{
    Wait,
    Old,
};

inline constexpr auto deadRefusedStep(std::int64_t& sinceMs, const std::int64_t nowMs) -> DeadRefused
{
    if (sinceMs == 0 || nowMs < sinceMs || nowMs - sinceMs > kDeadRefusedMs + kDeadRefusedStaleMs)
    {
        sinceMs = nowMs != 0 ? nowMs : 1;
    }
    if (nowMs - sinceMs < kDeadRefusedMs)
    {
        return DeadRefused::Wait;
    }
    sinceMs = 0;
    return DeadRefused::Old;
}

// z2w2's origin sits about 16 yalms under the nearest ground, and a walker in the ravine is about 23 under the
// origin. The stand snap's floor gap (8) rejects both. Only that line, and only with the town-walk fix on.
inline constexpr float kJugnerLineGap = 24.0f;

// A mesh point is the stand when it is on the bot's floor. wide: also when it is on the line's own floor, so a bot
// standing in the ravine still aims at the line instead of "no stand".
inline auto lineStandKept(const bool wide, const float pointY, const float botY, const float originY, const float meshGap, const float wideGap) -> bool
{
    if (std::fabs(pointY - botY) <= meshGap)
    {
        return true;
    }
    if (!wide)
    {
        return false;
    }
    return std::fabs(pointY - originY) <= wideGap;
}

// No stand inside the cross radius. Off: fail at once ("no path"). On, and any distance past the radius: walk
// toward the origin. The progress clock is what fails a walk that does not move.
enum class NoStandStep : std::uint8_t
{
    Fail = 0,
    Walk,
};

inline auto noStandInRange(const bool fixOn, const float flat, const float lineRange) -> NoStandStep
{
    if (flat > lineRange)
    {
        return NoStandStep::Walk;
    }
    if (fixOn)
    {
        return NoStandStep::Walk;
    }
    return NoStandStep::Fail;
}

// moveToward takes no step once the bot is inside `within`. The cross radius is 40, so a bot already
// 23.5 yalms from the door (Upper Jeuno crystal to z6s0) looks arrived and never moves. Inside the
// cross, stop at the stand radius. Past it, the cross radius is still the arrival.
inline auto noStandStepWithin(const float flat, const float lineRange, const float standWithin) -> float
{
    if (flat <= lineRange)
    {
        return standWithin;
    }
    return lineRange;
}

// No stand inside the cross: walk, do not zone from the crystal. Within the stand radius the cross
// runs. A stand, or the switch off, still crosses at the cross radius.
inline auto noStandSkipCross(const bool fixOn, const bool hasStand, const float flat, const float lineRange, const float standWithin) -> bool
{
    if (!fixOn || hasStand || flat > lineRange)
    {
        return false;
    }
    return flat > standWithin;
}

// FAR_PROBE. Logging only: why a far partial dies where it dies. No walk reads these.
// One clock hour is nowMs / kFarProbeHourMs (a restart logs again; the set is per process).
inline constexpr std::int64_t kFarProbeHourMs = 3'600'000;
// Meriphataud Mountains. The probe table's zone. Jugner (z2w2) is a later row, not this one.
inline constexpr std::uint16_t kFarProbeMeriph = 119;

inline constexpr auto farProbeRuns(const bool settingOn) -> bool
{
    return settingOn;
}

inline constexpr auto farProbeHour(const std::int64_t nowMs) -> std::int64_t
{
    if (nowMs <= 0)
    {
        return 0;
    }
    return nowMs / kFarProbeHourMs;
}

// haveRun false: the process has not probed this zone yet, so the first tick is due.
inline constexpr auto farProbeHourDue(const std::int64_t lastHour, const bool haveRun, const std::int64_t nowMs) -> bool
{
    if (!haveRun)
    {
        return true;
    }
    return farProbeHour(nowMs) != lastHour;
}

// Nearest 10 yalms. Halves go away from zero (-15 -> -20, 15 -> 20). A non-finite value is 0.
inline auto farProbeRound10(const float v) -> int
{
    if (!std::isfinite(v))
    {
        return 0;
    }
    return static_cast<int>(std::lround(static_cast<double>(v) / 10.0)) * 10;
}

// Once per zone, line and rounded end per hour. Equal keys are the same log.
struct FarProbeDedupe
{
    std::uint16_t zone{};
    std::uint32_t line{};
    int           x{};
    int           y{};
    int           z{};
    std::int64_t  hour{};

    constexpr auto operator==(const FarProbeDedupe& other) const -> bool
    {
        return zone == other.zone && line == other.line && x == other.x && y == other.y && z == other.z && hour == other.hour;
    }
};

inline auto farProbeDedupe(const std::uint16_t zone, const std::uint32_t line, const float x, const float y, const float z, const std::int64_t nowMs) -> FarProbeDedupe
{
    return FarProbeDedupe{ zone, line, farProbeRound10(x), farProbeRound10(y), farProbeRound10(z), farProbeHour(nowMs) };
}

// One fixed point. lineAim: the caller fills it with the line's far aim (farAimPoint), not x/y/z.
struct FarProbePoint
{
    const char* name;
    float       x;
    float       y;
    float       z;
    bool        lineAim;
};

struct FarProbeHop
{
    std::uint8_t from;
    std::uint8_t to;
};

// points and hops are fixed at 4 so a later zone (Jugner z2w2) is another row, not a new type.
struct FarProbeSet
{
    std::uint16_t zone;
    const char*   zoneName;
    const char*   lineTag;
    FarProbePoint points[4];
    FarProbeHop   hops[4];
    std::uint8_t  pointCount;
    std::uint8_t  hopCount;
};

// a guide -> z3b2 aim. b link-2 start -> guide. c basin -> guide. d aim -> basin.
inline constexpr FarProbeSet kFarProbeSets[] = {
    {
        .zone      = kFarProbeMeriph,
        .zoneName  = "Meriphataud Mountains",
        .lineTag   = "z3b2",
        .points    = {
            { "guide", -298.8f, 16.9f, 421.2f, false },
            { "link2", -248.8f, 6.6f, -126.0f, false },
            { "basin", -277.0f, -13.0f, 171.0f, false },
            { "aim", 0.0f, 0.0f, 0.0f, true },
        },
        .hops = {
            { 0, 3 },
            { 1, 0 },
            { 2, 0 },
            { 3, 2 },
        },
        .pointCount = 4,
        .hopCount   = 4,
    },
};

inline constexpr auto farProbeZoneCount() -> std::size_t
{
    return sizeof(kFarProbeSets) / sizeof(kFarProbeSets[0]);
}

inline constexpr auto farProbeHopsInRange(const FarProbeSet& set) -> bool
{
    if (set.pointCount == 0 || set.pointCount > 4 || set.hopCount > 4)
    {
        return false;
    }
    for (std::uint8_t i = 0; i < set.hopCount; ++i)
    {
        if (set.hops[i].from >= set.pointCount || set.hops[i].to >= set.pointCount)
        {
            return false;
        }
    }
    return true;
}

static_assert(farProbeZoneCount() >= 1);
static_assert(farProbeHopsInRange(kFarProbeSets[0]));

inline auto farProbeForZone(const std::uint16_t zone) -> const FarProbeSet*
{
    for (const auto& row : kFarProbeSets)
    {
        if (row.zone == zone)
        {
            return &row;
        }
    }
    return nullptr;
}

inline auto farProbePointAt(const FarProbeSet& set, const std::uint8_t index) -> const FarProbePoint*
{
    if (index >= set.pointCount || index >= 4)
    {
        return nullptr;
    }
    return &set.points[index];
}

inline auto farProbeHopAt(const FarProbeSet& set, const std::uint8_t index) -> const FarProbeHop*
{
    if (index >= set.hopCount || index >= 4)
    {
        return nullptr;
    }
    return &set.hops[index];
}

// One findPath: full reached the goal, partial stopped early, none found nothing.
inline auto farProbeKind(const bool found, const bool partial) -> const char*
{
    if (!found)
    {
        return "none";
    }
    return partial ? "partial" : "full";
}

inline auto farProbeFlat(const float ax, const float az, const float bx, const float bz) -> float
{
    const float dx = ax - bx;
    const float dz = az - bz;
    return std::sqrt(dx * dx + dz * dz);
}

// Polyline length of the points findPath returned, yalms, height included. An empty path is 0.
template <typename Pos>
auto farProbePathYalms(const std::vector<Pos>& points) -> float
{
    float len = 0.0f;
    for (std::size_t i = 1; i < points.size(); ++i)
    {
        const float dx = points[i].x - points[i - 1].x;
        const float dy = points[i].y - points[i - 1].y;
        const float dz = points[i].z - points[i - 1].z;
        len += std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    return len;
}

inline void farProbeAppend1(std::string& out, const float v)
{
    char buf[32];
    (void)std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(v));
    out.append(buf);
}

struct FarProbeVec
{
    float x{};
    float y{};
    float z{};
    bool  ok{};
};

// "bots: farprobe <zone> line <tag> fwd x,y,z rev x,y,z partial 0|1|none flat <yalms>|none aim x,y,z gap <yalms>|none"
// flat is the reverse end to the zone line. gap is the two ends, flat. A missing end is "none".
inline auto farProbeFinalLine(const std::string_view zone, const std::string_view tag, const FarProbeVec& fwd, const FarProbeVec& rev, const bool revPartial,
                               const FarProbeVec& aim, const FarProbeVec& line) -> std::string
{
    std::string out = "bots: farprobe ";
    out.append(zone);
    out.append(" line ");
    out.append(tag);
    out.append(" fwd ");
    if (!fwd.ok)
    {
        out.append("none");
    }
    else
    {
        farProbeAppend1(out, fwd.x);
        out.push_back(',');
        farProbeAppend1(out, fwd.y);
        out.push_back(',');
        farProbeAppend1(out, fwd.z);
    }
    out.append(" rev ");
    if (!rev.ok)
    {
        out.append("none partial none flat none");
    }
    else
    {
        farProbeAppend1(out, rev.x);
        out.push_back(',');
        farProbeAppend1(out, rev.y);
        out.push_back(',');
        farProbeAppend1(out, rev.z);
        out.append(revPartial ? " partial 1" : " partial 0");
        out.append(" flat ");
        if (line.ok)
        {
            farProbeAppend1(out, farProbeFlat(rev.x, rev.z, line.x, line.z));
        }
        else if (aim.ok)
        {
            farProbeAppend1(out, farProbeFlat(rev.x, rev.z, aim.x, aim.z));
        }
        else
        {
            out.append("none");
        }
    }
    out.append(" aim ");
    if (!aim.ok)
    {
        out.append("none");
    }
    else
    {
        farProbeAppend1(out, aim.x);
        out.push_back(',');
        farProbeAppend1(out, aim.y);
        out.push_back(',');
        farProbeAppend1(out, aim.z);
    }
    out.append(" gap ");
    if (fwd.ok && rev.ok)
    {
        farProbeAppend1(out, farProbeFlat(fwd.x, fwd.z, rev.x, rev.z));
    }
    else
    {
        out.append("none");
    }
    return out;
}

// "bots: farprobe <zone> <tag> <from>-><to> full|partial|none end x,y,z|none points N len <yalms>"
// len is farProbePathYalms. points is how many findPath returned.
inline auto farProbePathLine(const std::string_view zone, const std::string_view tag, const std::string_view from, const std::string_view to,
                              const std::string_view kind, const bool haveEnd, const float x, const float y, const float z, const int points,
                              const float length) -> std::string
{
    std::string out = "bots: farprobe ";
    out.append(zone);
    out.push_back(' ');
    out.append(tag);
    out.push_back(' ');
    out.append(from);
    out.append("->");
    out.append(to);
    out.push_back(' ');
    out.append(kind);
    out.append(" end ");
    if (!haveEnd)
    {
        out.append("none");
    }
    else
    {
        farProbeAppend1(out, x);
        out.push_back(',');
        farProbeAppend1(out, y);
        out.push_back(',');
        farProbeAppend1(out, z);
    }
    out.append(" points ");
    out.append(std::to_string(points));
    out.append(" len ");
    farProbeAppend1(out, length);
    return out;
}

inline auto farProbeNoMeshLine(const std::string_view zone) -> std::string
{
    std::string out = "bots: farprobe ";
    out.append(zone);
    out.append(" no mesh");
    return out;
}

} // namespace bots
