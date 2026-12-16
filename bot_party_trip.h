//
// PARTY_HOLDS_TRIPS (default false). A bot whose bot-only party has a recruit row with a camp
// or a head-out does not start a solo trip that leaves that camp, and one already walking is
// dropped so the bot walks to the camp instead. The trip starts again once the party ends.
// PARTY_HOLDS_FORMING (default false, and only while PARTY_HOLDS_TRIPS is on) treats a forming
// row (no camp, no head-out) the same way. Once that phase is FORM_CAMP_MIN old the party tries
// one camp pick, then disbands if it finds none. A real player, or a split-mode member this map
// cannot see, is not this disband. A subjob-helper party (the needy bot walking to its helper, or
// a helper who has that job) and a party with a real player are not this hold. A quest group,
// the leader's own trip or circle, a shared fight, and cohort business are not this hold
// either: the leader hold already lets those trips walk. Off: every trip is allowed, which is
// the old walk.
// No server types: tests/party_trip_test.cc compiles this header alone.
//

#pragma once

#include <cstdint>

namespace bots::partytrip
{

enum class Kind : std::uint8_t
{
    Other = 0, // follow, camp, recruit, shop, the helper's own walk
    Mission,   // a nation mission
    Subjob,    // the subjob item farm (The Old Lady / Elder Memories)
    Errand,    // bag or hourglass
};

struct Facts
{
    bool on{};                 // PARTY_HOLDS_TRIPS
    bool camp{};               // party set, bot-only, recruit row with a camp or a head-out
    bool realPlayer{};         // a real player in the party
    bool helper{};             // subjob help, a claimed needy bot, or a helper who has a job
    bool questGrouped{};       // this bot's quest step is the party's
    bool questMission{};       // afGrouped, or the hold's quest mission
    bool battlefieldMission{}; // shared circle, limit-break party fight, or the trip's mob
    bool cohortMission{};      // cohort business: an endgame event, not a camp
    bool leaderHasTrip{};      // a member: the bot leader has a trip
    bool leaderAtCircle{};     // a member: that leader is at its circle
    bool formingOn{};          // PARTY_HOLDS_FORMING
    bool forming{};            // recruit row, no camp, no head-out
    Kind trip{ Kind::Other };
};

// True when the trip may start or keep walking. Off, a real player, the helper flow, no camp
// row, a leader-hold exemption, or a trip that is not a mission, subjob farm, or errand: allowed.
// A forming row counts as a camp only when formingOn is set.
inline auto soloTripAllowed(const Facts& f) -> bool
{
    const bool held = f.camp || (f.formingOn && f.forming);
    if (!f.on || f.realPlayer || f.helper || !held)
    {
        return true;
    }
    if (f.questGrouped || f.questMission || f.battlefieldMission || f.cohortMission || f.leaderHasTrip || f.leaderAtCircle)
    {
        return true;
    }
    return f.trip == Kind::Other;
}

// The forming phase, not the recruit row's `since`. A camp or a head-out clears it. Losing the
// camp starts it again, so a stale recruit age does not disband the party at once.
struct FormStamp
{
    bool         forming{};
    std::int64_t sinceSec{}; // 0 when not forming
};

inline auto stepFormingStamp(const FormStamp& prior, const bool formingNow, const std::int64_t nowSec) -> FormStamp
{
    if (!formingNow)
    {
        return {};
    }
    if (!prior.forming || prior.sinceSec <= 0)
    {
        FormStamp started;
        started.forming  = true;
        started.sinceSec = nowSec;
        return started;
    }
    return prior;
}

inline auto formingAgeSec(const FormStamp& stamp, const std::int64_t nowSec) -> std::int64_t
{
    if (!stamp.forming || stamp.sinceSec <= 0 || nowSec < stamp.sinceSec)
    {
        return 0;
    }
    return nowSec - stamp.sinceSec;
}

// FORM_CAMP_MIN. Apart does not matter. The first due pass asks for one camp pick. The next
// pass disbands if that pick found no camp. formParties skips a farm row before it builds this.
enum class FormAct : std::uint8_t
{
    Wait = 0,
    Pick,
    Disband,
};

struct FormClock
{
    bool         tripsOn{};     // PARTY_HOLDS_TRIPS
    bool         formingOn{};   // PARTY_HOLDS_FORMING
    bool         forming{};     // recruit row, no camp, no head-out. The caller skips a farm row
    bool         realPlayer{};
    bool         remoteUnseen{}; // split mode: more members than this map lists
    bool         pickAsked{};   // the one camp pick was already asked
    std::int64_t ageSec{};
    std::int64_t limitSec{}; // FORM_CAMP_MIN minutes, in seconds. 0: never
};

inline auto formingAct(const FormClock& c) -> FormAct
{
    if (!c.tripsOn || !c.formingOn || !c.forming || c.realPlayer || c.remoteUnseen || c.limitSec <= 0 || c.ageSec < c.limitSec)
    {
        return FormAct::Wait;
    }
    if (!c.pickAsked)
    {
        return FormAct::Pick;
    }
    return FormAct::Disband;
}

inline auto formingDisbands(const FormClock& c) -> bool
{
    return formingAct(c) == FormAct::Disband;
}

} // namespace bots::partytrip
