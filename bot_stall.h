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

// MOVE_FALLBACK_SECONDS 0 arms nothing. Every party label arms while it is on: a walk paused by a
// leftover battle target, and a bot standing on the snapped zone-line stand, both keep the clock.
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

// routeToZone was not called for a while (a fight path, a rest, a menu that returns first).
// The clock restarts: that gap is not time spent standing at the line. thinkMs is how often this
// bot thinks (AWAY_THINK_EVERY x 400 ms): a slow-thinking bot's normal cadence is never a gap, or
// the clock would restart on every call and never fire.
inline auto stallResumeRestarts(const bool clockOn, const std::int64_t gapMs, const std::int64_t thinkMs) -> bool
{
    const std::int64_t gap = thinkMs * 2 > 5000 ? thinkMs * 2 : 5000;
    return clockOn && gapMs > gap;
}

// The late empty-zone idle stand lets a party walk run only while it is a live one: the bot is in
// a party, the walk is in use, and its goal zone is not where the bot already stands. A finished
// or abandoned walk stays in gWalks (a member kicked mid-pfollow, a party that disbanded).
inline auto partyWalkActive(const std::string_view label, const bool used, const bool inParty, const bool goalSet, const bool inGoalZone) -> bool
{
    return partyWalkLabel(label) && used && inParty && goalSet && !inGoalZone;
}

// A party walk that reached the snapped stand steps on toward the line. Once started for this
// line and hop it stays in charge until the hop changes (crossed, replanned, new snap), so guardWalk
// never pulls it back to the stand and the two never take turns.
inline auto stepOnNow(const bool partyWalk, const bool alreadyStepping, const bool atStand) -> bool
{
    return partyWalk && (alreadyStepping || atStand);
}

} // namespace bots
