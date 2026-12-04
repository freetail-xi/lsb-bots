#pragma once

// When a party walk's 60s no-progress clock is running.
// No server types: tests/recruit_test.cc compiles this header alone.

#include <cstdint>
#include <string_view>

namespace bots
{

// Party follow, a recruit yank, a camp walk, the meet, a real follow, and the starter yank.
inline auto partyWalkLabel(const std::string_view what) -> bool
{
    return what == "pfollow" || what == "follow" || what == "recruit" || what == "camp" || what == "party" || what == "starter";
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

// S415 R1. A party walk that stalled at a line takes one other line to the same zone per trip before it fails.
inline auto stallRetryOk(const bool partyWalk, const bool alreadyRetried, const bool otherLine) -> bool
{
    return partyWalk && !alreadyRetried && otherLine;
}

} // namespace bots
