// PARTY_HOLDS_TRIPS. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_trip_test.cc -o /tmp/party_trip_test && /tmp/party_trip_test

#include "bot_party_trip.h"
#include "bot_quest_group.h"

#include <iostream>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

namespace pt = bots::partytrip;

auto facts(const bool on, const bool camp, const bool realPlayer, const bool helper, const pt::Kind trip) -> pt::Facts
{
    pt::Facts f;
    f.on         = on;
    f.camp       = camp;
    f.realPlayer = realPlayer;
    f.helper     = helper;
    f.trip       = trip;
    return f;
}

int main()
{
    check(pt::soloTripAllowed(facts(false, true, false, false, pt::Kind::Mission)), "off: a camp mission is allowed");
    check(pt::soloTripAllowed(facts(false, true, false, false, pt::Kind::Subjob)), "off: a camp subjob farm is allowed");
    check(pt::soloTripAllowed(facts(false, true, false, false, pt::Kind::Errand)), "off: a camp errand is allowed");
    check(pt::soloTripAllowed(facts(false, true, true, true, pt::Kind::Subjob)), "off: flags do not matter");

    check(pt::soloTripAllowed(facts(true, false, false, false, pt::Kind::Mission)), "on, no camp: a mission is allowed");
    check(pt::soloTripAllowed(facts(true, false, false, false, pt::Kind::Subjob)), "on, no camp: a subjob farm is allowed");
    check(pt::soloTripAllowed(facts(true, false, false, false, pt::Kind::Errand)), "on, no camp: an errand is allowed");

    check(!pt::soloTripAllowed(facts(true, true, false, false, pt::Kind::Mission)), "on, camp: a mission is blocked");
    check(!pt::soloTripAllowed(facts(true, true, false, false, pt::Kind::Subjob)), "on, camp: a subjob farm is blocked");
    check(!pt::soloTripAllowed(facts(true, true, false, false, pt::Kind::Errand)), "on, camp: an errand is blocked");
    check(pt::soloTripAllowed(facts(true, true, false, false, pt::Kind::Other)), "on, camp: a follow or camp walk is allowed");

    check(pt::soloTripAllowed(facts(true, true, true, false, pt::Kind::Mission)), "real player: a mission is allowed");
    check(pt::soloTripAllowed(facts(true, true, true, false, pt::Kind::Subjob)), "real player: a subjob farm is allowed");
    check(pt::soloTripAllowed(facts(true, true, true, false, pt::Kind::Errand)), "real player: an errand is allowed");

    check(pt::soloTripAllowed(facts(true, true, false, true, pt::Kind::Subjob)), "helper: a subjob farm is allowed");
    check(pt::soloTripAllowed(facts(true, true, false, true, pt::Kind::Mission)), "helper: a mission is allowed");
    check(pt::soloTripAllowed(facts(true, true, false, true, pt::Kind::Errand)), "helper: an errand is allowed");

    auto campMission = facts(true, true, false, false, pt::Kind::Mission);
    campMission.questGrouped = true;
    check(pt::soloTripAllowed(campMission), "questGrouped: a mission is allowed");

    campMission = facts(true, true, false, false, pt::Kind::Mission);
    campMission.questMission = true;
    check(pt::soloTripAllowed(campMission), "quest mission: a mission is allowed");

    campMission = facts(true, true, false, false, pt::Kind::Subjob);
    campMission.battlefieldMission = true;
    check(pt::soloTripAllowed(campMission), "battlefield: a subjob farm is allowed");

    campMission = facts(true, true, false, false, pt::Kind::Errand);
    campMission.cohortMission = true;
    check(pt::soloTripAllowed(campMission), "cohort business: an errand is allowed");

    campMission = facts(true, true, false, false, pt::Kind::Mission);
    campMission.leaderHasTrip = true;
    check(pt::soloTripAllowed(campMission), "leader has a trip: a mission is allowed");

    campMission = facts(true, true, false, false, pt::Kind::Mission);
    campMission.leaderAtCircle = true;
    check(pt::soloTripAllowed(campMission), "leader at circle: a mission is allowed");

    auto off = facts(false, true, false, false, pt::Kind::Mission);
    off.questGrouped       = true;
    off.questMission       = true;
    off.battlefieldMission = true;
    off.cohortMission      = true;
    off.leaderHasTrip      = true;
    off.leaderAtCircle     = true;
    check(pt::soloTripAllowed(off), "off: leader-hold exemptions do not matter");

    // PARTY_HOLDS_FORMING. Off, a forming row is the 41.5.47 walk (no camp, trip allowed).
    auto forming = facts(true, false, false, false, pt::Kind::Mission);
    forming.forming = true;
    check(pt::soloTripAllowed(forming), "forming, switch off: a mission is allowed");
    forming.trip = pt::Kind::Subjob;
    check(pt::soloTripAllowed(forming), "forming, switch off: a subjob farm is allowed");
    forming.trip = pt::Kind::Errand;
    check(pt::soloTripAllowed(forming), "forming, switch off: an errand is allowed");

    forming            = facts(true, false, false, false, pt::Kind::Mission);
    forming.forming    = true;
    forming.formingOn  = true;
    check(!pt::soloTripAllowed(forming), "forming, switch on: a mission is blocked");
    forming.trip = pt::Kind::Subjob;
    check(!pt::soloTripAllowed(forming), "forming, switch on: a subjob farm is blocked");
    forming.trip = pt::Kind::Errand;
    check(!pt::soloTripAllowed(forming), "forming, switch on: an errand is blocked");
    forming.trip = pt::Kind::Other;
    check(pt::soloTripAllowed(forming), "forming, switch on: a follow or camp walk is allowed");

    forming           = facts(false, false, false, false, pt::Kind::Mission);
    forming.forming   = true;
    forming.formingOn = true;
    check(pt::soloTripAllowed(forming), "trips off: forming does not block");

    forming           = facts(true, false, true, false, pt::Kind::Subjob);
    forming.forming   = true;
    forming.formingOn = true;
    check(pt::soloTripAllowed(forming), "forming: a real player still wins");

    forming           = facts(true, false, false, true, pt::Kind::Errand);
    forming.forming   = true;
    forming.formingOn = true;
    check(pt::soloTripAllowed(forming), "forming: the helper flow still wins");

    forming              = facts(true, false, false, false, pt::Kind::Mission);
    forming.forming      = true;
    forming.formingOn    = true;
    forming.questGrouped = true;
    check(pt::soloTripAllowed(forming), "forming: questGrouped still wins");

    forming             = facts(true, false, false, false, pt::Kind::Mission);
    forming.forming     = true;
    forming.formingOn   = true;
    forming.questMission = true;
    check(pt::soloTripAllowed(forming), "forming: quest mission still wins");

    forming                  = facts(true, false, false, false, pt::Kind::Subjob);
    forming.forming          = true;
    forming.formingOn        = true;
    forming.battlefieldMission = true;
    check(pt::soloTripAllowed(forming), "forming: battlefield still wins");

    forming              = facts(true, false, false, false, pt::Kind::Errand);
    forming.forming      = true;
    forming.formingOn    = true;
    forming.cohortMission = true;
    check(pt::soloTripAllowed(forming), "forming: cohort business still wins");

    forming             = facts(true, false, false, false, pt::Kind::Mission);
    forming.forming     = true;
    forming.formingOn   = true;
    forming.leaderHasTrip = true;
    check(pt::soloTripAllowed(forming), "forming: leader has a trip still wins");

    forming               = facts(true, false, false, false, pt::Kind::Mission);
    forming.forming       = true;
    forming.formingOn     = true;
    forming.leaderAtCircle = true;
    check(pt::soloTripAllowed(forming), "forming: leader at circle still wins");

    // FORM_CAMP_MIN. Apart does not matter. The due pass asks for one pick. The next disbands.
    pt::FormClock clock;
    clock.tripsOn   = true;
    clock.formingOn = true;
    clock.forming   = true;
    clock.ageSec    = 10 * 60;
    clock.limitSec  = 10 * 60;
    check(pt::formingAct(clock) == pt::FormAct::Pick, "forming 10 min: one camp pick, apart or not");
    check(!pt::formingDisbands(clock), "forming 10 min, pick not asked yet: does not disband");
    clock.pickAsked = true;
    check(pt::formingDisbands(clock), "forming 10 min, pick found no camp: disbands");

    clock.pickAsked = false;
    clock.ageSec    = 10 * 60 - 1;
    check(pt::formingAct(clock) == pt::FormAct::Wait, "forming under the limit: waits");
    clock.ageSec    = 10 * 60;
    clock.pickAsked = true;

    clock.tripsOn = false;
    check(!pt::formingDisbands(clock), "trips off: the forming clock does not disband");
    clock.tripsOn   = true;
    clock.formingOn = false;
    check(!pt::formingDisbands(clock), "forming switch off: the old short disband, not this clock");
    clock.formingOn = true;

    clock.forming = false;
    check(!pt::formingDisbands(clock), "a camp or a head-out: not the forming clock");
    clock.forming = true;

    clock.realPlayer = true;
    check(!pt::formingDisbands(clock), "a real player: the forming clock waits");
    clock.realPlayer = false;

    clock.remoteUnseen = true;
    check(!pt::formingDisbands(clock), "split-mode unseen member: the forming clock waits");
    clock.remoteUnseen = false;

    clock.limitSec = 0;
    check(!pt::formingDisbands(clock), "FORM_CAMP_MIN 0: never disbands");
    clock.limitSec = 10 * 60;

    auto offClock      = clock;
    offClock.tripsOn   = false;
    offClock.formingOn = false;
    offClock.pickAsked = true;
    offClock.ageSec    = 30 * 60;
    check(!pt::formingDisbands(offClock), "off: a 30 min forming row is unchanged");

    // A row that had a camp (stamp cleared) and loses it starts again. The old recruit age is not the clock.
    const auto lost = pt::stepFormingStamp({}, true, 30 * 60);
    check(pt::formingAgeSec(lost, 30 * 60) == 0, "a row that had a camp and loses it starts forming now");
    check(pt::formingAgeSec(lost, 30 * 60 + 10 * 60 - 1) < 10 * 60, "camp lost: still inside FORM_CAMP_MIN");
    pt::FormClock restarted = clock;
    restarted.pickAsked     = true;
    restarted.ageSec        = pt::formingAgeSec(lost, 30 * 60);
    restarted.limitSec      = 10 * 60;
    check(!pt::formingDisbands(restarted), "a row that had a camp and loses it gets a full FORM_CAMP_MIN again");
    restarted.ageSec = pt::formingAgeSec(lost, 30 * 60 + 10 * 60);
    check(pt::formingDisbands(restarted), "a full FORM_CAMP_MIN after the loss, pick found nothing: disbands");

    const auto still = pt::stepFormingStamp(lost, true, 30 * 60 + 60);
    check(still.forming && still.sinceSec == lost.sinceSec, "still forming: the stamp stays");
    const auto camped = pt::stepFormingStamp(still, false, 30 * 60 + 120);
    check(!camped.forming && camped.sinceSec == 0, "a camp or a head-out clears the forming stamp");

    check(bots::questgroup::isOwnTripLabel("subjob"), "subjob is an own-trip label");
    check(bots::questgroup::isOwnTripLabel("mission"), "mission is an own-trip label");
    check(bots::questgroup::isOwnTripLabel("hourglass"), "hourglass is an own-trip label");
    check(bots::questgroup::isOwnTripLabel("bag"), "bag is an own-trip label");
    check(!bots::questgroup::isOwnTripLabel("subhelp"), "subhelp is not an own-trip label");
    check(!bots::questgroup::isOwnTripLabel(static_cast<const char*>(nullptr)), "a null label is not an own trip");
    check(bots::questgroup::errandTrip("subjob") && !bots::questgroup::errandTrip("subhelp"), "errandTrip uses the same list");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
