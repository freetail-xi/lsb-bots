//
// MEET_KEEPS_TRIP. A live party-meet is not handed to a lower solo errand, in the
// current zone or on the way to another. The decision does not look at the zone.
// Accepting Gobbiebag and working toward a missing piece is a wider gate than the
// walk to Lower Jeuno to turn the quest in. tests/bagmeet_test.cc compiles this
// header on its own.
//

#pragma once

#include <string_view>

namespace bots::meetkeep
{

// bag, shop, bazaar, farm, gather, fish, craft. A mission walk, a follow, a join, and an order are not these.
inline auto soloErrand(const std::string_view what) -> bool
{
    return what == "bag" || what == "shop" || what == "bazaar" || what == "farm" || what == "gather" || what == "fish" || what == "craft";
}

// True when `incoming` may take the route. Switch off, or no meet walk: today's replacement.
// A solo errand does not. Anything else does, including a mission walk the card is on.
inline auto mayReplaceMeet(const bool switchOn, const bool meetWalkLive, const std::string_view incoming) -> bool
{
    if (!switchOn || !meetWalkLive)
    {
        return true;
    }
    if (soloErrand(incoming))
    {
        return false;
    }
    return true;
}

// True when a mission trip may clear the meet so that trip can walk.
// Switch off: any mission clears, as before.
// The level goal is the meet. A mission beside it does not clear the walk.
// A steered goal that is not a level step may: that quest comes before the meet.
inline auto missionClearsMeet(const bool switchOn, const bool goalSteer, const bool goalLeveling) -> bool
{
    if (!switchOn)
    {
        return true;
    }
    return goalSteer && !goalLeveling;
}

// walkKind: 0 no used walk, 1 the party-meet walk, 2 some other walk.
// A party label with no live meet does not hold. A live meet holds when its walk
// is already party, or when no other trip has taken the route yet (the meet walker
// is about to label it). Another trip's walk is left alone.
inline auto meetRouteHeld(const bool partyMeetLive, const int walkKind) -> bool
{
    if (!partyMeetLive)
    {
        return false;
    }
    return walkKind != 2;
}

// Less than 30 yalms of net movement across 3 minutes of time that was not a fight, a rest,
// an event, or a zone. A hop or a zone change clears it. A failed walk is a stall at once.
inline constexpr float kMeetMoveYalms   = 30.0f;
inline constexpr int   kMeetMoveMinutes = 3;

struct MeetMove
{
    bool  hopAdvanced{};
    bool  zoneChanged{};
    bool  walkFailed{};
    bool  held{}; // fighting, resting, in an event, or zoning
    int   minutesOpen{};
    float netYalms{};
};

inline auto meetTripStalled(const MeetMove& in) -> bool
{
    if (in.hopAdvanced || in.zoneChanged)
    {
        return false;
    }
    if (in.walkFailed)
    {
        return true;
    }
    if (in.held || in.minutesOpen < kMeetMoveMinutes)
    {
        return false;
    }
    return in.netYalms < kMeetMoveYalms;
}

// Waiting at the dock, aboard, or already on the voyage. The walk to the dock is not this.
inline auto dockWaitHeld(const bool waiting, const bool aboard, const bool boarded, const bool onVoyage) -> bool
{
    return waiting || aboard || boarded || onVoyage;
}

// Standing in the meet zone after the route has arrived. That wait is the meet, not a stall.
inline auto meetPointHeld(const bool inMeetZone) -> bool
{
    return inMeetZone;
}

// Seconds the stall window has been open. Time the bot was held does not count, including a gap
// between two samples that was entirely a fight, a rest, or a ride.
inline auto openSeconds(const int wallSeconds, const int heldSeconds) -> int
{
    if (wallSeconds <= 0)
    {
        return 0;
    }
    if (heldSeconds <= 0)
    {
        return wallSeconds;
    }
    if (heldSeconds >= wallSeconds)
    {
        return 0;
    }
    return wallSeconds - heldSeconds;
}

// Whether this errand may take the tick. False: it yields, same zone or not.
// The zone is not an input. A stall lets the errand run again.
struct ErrandTick
{
    bool     switchOn{};
    bool     partyMeetLive{};
    int      walkKind{};
    bool     missionClears{};
    MeetMove move{};
};

inline auto errandTakesTick(const ErrandTick& in, const std::string_view errand) -> bool
{
    if (!in.switchOn || !soloErrand(errand) || in.missionClears)
    {
        return true;
    }
    if (!meetRouteHeld(in.partyMeetLive, in.walkKind))
    {
        return true;
    }
    if (meetTripStalled(in.move))
    {
        return true;
    }
    return false;
}

// Accepting Gobbiebag, and farming, crafting, gathering, or buying a missing piece.
// Fame is required. A level goal under 18 with a meet town open is not.
// canFinish is not required here.
struct BagWork
{
    bool switchOn{};
    bool fameMet{};
    bool level18OrMore{};
    bool meetInReach{};
};

inline auto bagMayWork(const BagWork& in) -> bool
{
    if (!in.switchOn)
    {
        return true;
    }
    if (!in.fameMet)
    {
        return false;
    }
    if (!in.level18OrMore && in.meetInReach)
    {
        return false;
    }
    return true;
}

// The walk to Lower Jeuno to turn the quest in. The work gate, and the turn-in
// can be finished now (pieces or stew in hand, or the gil covers an open shelf).
inline auto bagMayTurnIn(const BagWork& in, const bool canFinish) -> bool
{
    if (!in.switchOn)
    {
        return true;
    }
    if (!bagMayWork(in))
    {
        return false;
    }
    return canFinish;
}

} // namespace bots::meetkeep
