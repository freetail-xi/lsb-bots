// A leader of a forming or formed camp party holds a personal mission trip (bot_party_ready.h). Not part of the
// xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/leader_mission_test.cc -o /tmp/leader_mission_test && /tmp/leader_mission_test

#include "bot_party_ready.h"

#include <cstring>
#include <iostream>

namespace
{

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

using namespace bots::partyready;

// A pool bot leading a camp party that already has a member. The trip itself is the caller's; this is the hold.
auto campWorld() -> LeaderHoldWorld
{
    LeaderHoldWorld w;
    w.partyLocal = true;
    w.party      = true;
    w.leads      = true;
    w.listed     = 2;
    w.accounted  = 2;
    w.recruit    = true;
    return w;
}

auto liveMark() -> QuestMarkFacts
{
    QuestMarkFacts m;
    m.marked        = true;
    m.markParty     = 10;
    m.partyId       = 10;
    m.inParty       = true;
    m.partyTogether = true;
    m.missionsOn    = true;
    m.poolErrands   = true;
    m.questGroups   = true;
    m.tripSet       = true;
    m.factMatches   = true;
    return m;
}

} // namespace

auto main() -> int
{
    const auto camp = decideLeaderHold(campWorld());
    check(camp.hold && camp.leads && camp.memberJoined && camp.campParty, "leader with a mission and a new member holds");

    auto cohort = campWorld();
    cohort.cohortLeader  = true;
    cohort.cohortParty   = true;
    cohort.recruitOnTrip = true;
    const auto cohortCamp = decideLeaderHold(cohort);
    check(cohortCamp.hold && cohortCamp.campParty && !cohortCamp.cohortMission, "cohort camp party is held");
    check(std::strcmp(cohortCamp.reason, "leading a party that is forming") == 0, "cohort camp hold logs leading a party that is forming");

    auto cohortEvent = cohort;
    cohortEvent.cohortEvent = true;
    const auto eventParty = decideLeaderHold(cohortEvent);
    check(!eventParty.hold && eventParty.cohortMission && !eventParty.campParty, "cohort endgame event: the leader keeps the trip");

    auto cohortPull = cohort;
    cohortPull.recruit = false;
    cohortPull.campPull = true;
    check(decideLeaderHold(cohortPull).hold, "cohort party at a camp pull is held");

    auto quest = campWorld();
    quest.questTogether = true;
    check(!decideLeaderHold(quest).hold, "leader in a quest-group mission party does not hold");

    auto circle = campWorld();
    circle.sharedCircle = true;
    check(!decideLeaderHold(circle).hold && decideLeaderHold(circle).battlefieldMission, "shared circle: the party keeps the trip");

    auto lb = campWorld();
    lb.limitPartyFight = true;
    check(!decideLeaderHold(lb).hold, "limit-break party fight: the leader keeps the trip");

    auto fight = campWorld();
    fight.engagedMob = true;
    check(!decideLeaderHold(fight).hold, "engaged with the trip's mob: the trip stays");

    auto real = campWorld();
    real.realPlayer = true;
    check(!decideLeaderHold(real).hold, "a real player in the party: the leader does not hold");

    auto remote = campWorld();
    remote.remoteUnseen = true;
    check(!decideLeaderHold(remote).hold, "split, a member on another process: the leader does not hold");

    // The lead moved. The bot that now leads is held; the one who no longer leads is not. Nothing remembers the old leader.
    auto handed = campWorld();
    check(decideLeaderHold(handed).hold, "lead handed over mid-mission: the new leader holds");
    handed.leads = false;
    const auto wasLead = decideLeaderHold(handed);
    check(!wasLead.hold && wasLead.memberHeld, "lead handed over: the previous leader is a member of the camp party");
    auto intoCohort = campWorld();
    intoCohort.cohortLeader  = true;
    intoCohort.cohortParty   = true;
    intoCohort.recruitOnTrip = true;
    intoCohort.cohortEvent   = true;
    check(!decideLeaderHold(intoCohort).hold, "lead handed over into a cohort endgame event: the new leader does not hold");

    auto over = campWorld();
    over.listed    = 1;
    over.accounted = 1;
    check(!decideLeaderHold(over).hold && !decideLeaderHold(over).memberJoined, "party ends: the trip resumes");

    auto cross = campWorld();
    cross.listed    = 1;
    cross.accounted = 2;
    check(decideLeaderHold(cross).hold && decideLeaderHold(cross).memberJoined, "a mate on another map or in transit: the party has not ended");

    auto alone = campWorld();
    alone.accounted = 1;
    alone.listed    = 1;
    check(!decideLeaderHold(alone).hold, "still recruiting, nobody has joined: not held yet");

    auto missionParty = campWorld();
    missionParty.recruit = false;
    check(!decideLeaderHold(missionParty).hold, "no camp row, pull, or head-out: a mission party is not held");

    auto harem = campWorld();
    harem.cohortLeader = false;
    harem.cohortParty  = false;
    check(decideLeaderHold(harem).hold, "a Harem camp party is not a cohort mission party");

    // The row's leader is the cohort, not the pool member this decision is about.
    auto poolMate = campWorld();
    poolMate.leads         = false;
    poolMate.cohortLeader  = true;
    poolMate.cohortParty   = true;
    poolMate.recruitOnTrip = true;
    poolMate.cohortEvent   = true;
    poolMate.leaderHasTrip = false;
    const auto mate = decideLeaderHold(poolMate);
    check(!mate.hold && !mate.memberHeld && !mate.campParty, "a pool member of a cohort event party keeps its trip");

    auto campMate = campWorld();
    campMate.leads         = false;
    campMate.cohortLeader  = true;
    campMate.cohortParty   = true;
    campMate.recruitOnTrip = true;
    campMate.leaderHasTrip = false;
    const auto campMember = decideLeaderHold(campMate);
    check(campMember.memberHeld && !campMember.hold, "a member of a cohort camp party holds its trip");
    check(std::strcmp(campMember.reason, "party forming") == 0, "member hold logs party forming");

    auto staleWorld = campWorld();
    staleWorld.questTogether = false;
    check(decideLeaderHold(staleWorld).hold, "a stale quest mark does not keep the trip");

    check(questMarkLive(liveMark()), "quest mark live: this party, this fact");
    auto staleMark = liveMark();
    staleMark.partyId = 99;
    check(!questMarkLive(staleMark), "stale quest mark: a different party");
    auto handedMark = staleMark;
    handedMark.handoverSame = true;
    check(questMarkLive(handedMark), "quest mark follows a lead handover of the same party");
    auto ended = liveMark();
    ended.partyTogether = false;
    check(!questMarkLive(ended), "quest mark clears when the party is down to one");
    auto zoning = liveMark();
    zoning.inParty       = false;
    zoning.partyTogether = false;
    zoning.selfZoning    = true;
    check(questMarkLive(zoning), "quest mark stays while this bot is crossing a zone");
    auto mateZoning = liveMark();
    mateZoning.partyTogether = true;
    check(questMarkLive(mateZoning), "quest mark stays while a mate is on another map or in transit");
    auto off = liveMark();
    off.missionsOn = false;
    check(!questMarkLive(off), "quest mark clears when missions are off");
    auto poolOff = liveMark();
    poolOff.poolErrands = false;
    check(!questMarkLive(poolOff), "quest mark clears when pool errands are off");
    auto typed = liveMark();
    typed.typedTrip = true;
    typed.tripSet   = false;
    check(!questMarkLive(typed), "quest mark clears on a typed trip");
    auto moved = liveMark();
    moved.tripSet     = false;
    moved.factMatches = false;
    check(!questMarkLive(moved), "quest mark clears when the fact moves on");

    // Yatah: one tick she is not the leader ("partied", "party forming"), the party is still the
    // forming cohort camp, then one tick the member list looks empty. The trip stays held.
    auto yatah = campWorld();
    yatah.leads          = false;
    yatah.cohortLeader   = true;
    yatah.cohortParty    = true;
    yatah.recruitOnTrip  = true;
    yatah.leaderHasTrip  = false;
    const auto yatahDrop = decideLeaderHold(yatah);
    check(yatahDrop.memberHeld && std::strcmp(yatahDrop.reason, "party forming") == 0, "Yatah drop: member of the forming cohort party");
    auto yatahMem = noteLeaderHold({}, yatahDrop);

    auto yatahLeads = campWorld();
    yatahLeads.cohortLeader  = true;
    yatahLeads.cohortParty   = true;
    yatahLeads.recruitOnTrip = true;
    yatahLeads.wasHeld       = yatahMem.wasHeld;
    yatahLeads.clearTicks    = yatahMem.clearTicks;
    const auto yatahStill = decideLeaderHold(yatahLeads);
    check(yatahStill.hold && !yatahStill.stuck, "Yatah leads the same forming party: the trip stays held");
    yatahMem = noteLeaderHold(yatahMem, yatahStill);

    auto yatahDip = yatahLeads;
    yatahDip.listed     = 1;
    yatahDip.accounted  = 1;
    yatahDip.wasHeld    = yatahMem.wasHeld;
    yatahDip.clearTicks = yatahMem.clearTicks;
    const auto yatahBlip = decideLeaderHold(yatahDip);
    check(yatahBlip.hold && yatahBlip.stuck, "one tick with nobody else listed: still held");
    yatahMem = noteLeaderHold(yatahMem, yatahBlip);

    auto yatahBack = yatahLeads;
    yatahBack.wasHeld    = yatahMem.wasHeld;
    yatahBack.clearTicks = yatahMem.clearTicks;
    check(decideLeaderHold(yatahBack).hold, "the forming party is back: the trip does not resume");

    auto endedOnce = campWorld();
    endedOnce.listed     = 1;
    endedOnce.accounted  = 1;
    endedOnce.recruit    = false;
    endedOnce.wasHeld    = true;
    endedOnce.clearTicks = 0;
    const auto oneTick = decideLeaderHold(endedOnce);
    check(oneTick.stuck && oneTick.hold, "party looks over for one tick: the trip stays held");
    auto endedTwice = endedOnce;
    endedTwice.clearTicks = 1;
    const auto twoTicks = decideLeaderHold(endedTwice);
    check(!twoTicks.hold && !twoTicks.memberHeld && !twoTicks.stuck, "party still over on the next tick: the trip resumes");

    // The member hold ends because the leader is on a trip or at the circle. That is not an empty
    // observation, so it must not stick for a tick and drop the member's trip.
    auto leaderTrip = campMate;
    leaderTrip.wasHeld       = true;
    leaderTrip.clearTicks    = 0;
    leaderTrip.leaderHasTrip = true;
    const auto released = decideLeaderHold(leaderTrip);
    check(!released.hold && !released.memberHeld && !released.stuck, "the leader's trip ends the member hold this tick");
    auto atCircle = campMate;
    atCircle.wasHeld        = true;
    atCircle.clearTicks     = 0;
    atCircle.leaderAtCircle = true;
    const auto circled = decideLeaderHold(atCircle);
    check(!circled.hold && !circled.memberHeld && !circled.stuck, "the leader at the circle ends the member hold this tick");

    LeaderHoldWorld loggedIn;
    loggedIn.partyLocal = true;
    check(!decideLeaderHold(loggedIn).hold, "login before a session party: the trip is not held");
    auto session = campWorld();
    session.cohortLeader  = true;
    session.cohortParty   = true;
    session.recruitOnTrip = true;
    check(decideLeaderHold(session).hold, "session camp already has a member: the trip is held before it can start");

    check(eventGatherWalkHome(true), "event gathering walks home while a camp hold is set");
    check(eventGatherWalkHome(false), "event gathering walks home with no camp hold");

    const auto untouched = noteLeaderHold({}, {});
    check(!untouched.wasHeld && !untouched.wasLeader && untouched.clearTicks == 0, "a never-held bot leaves the hold memory empty");
    const auto stillUntouched = noteLeaderHold(untouched, {});
    check(!stillUntouched.wasHeld && stillUntouched.clearTicks == 0, "a second unheld tick still leaves the hold memory empty");

    LeaderHoldMemory heldMem;
    heldMem.wasHeld   = true;
    heldMem.wasLeader = true;
    const auto releasedMem = noteLeaderHold(heldMem, {});
    check(!releasedMem.wasHeld && !releasedMem.wasLeader && releasedMem.clearTicks == 0, "a real release clears the hold memory on that tick");

    LeaderHoldView offTick;
    offTick.stuck = true;
    offTick.hold  = true;
    offTick.leads = true;
    const auto stuckOnce = noteLeaderHold(heldMem, offTick);
    check(stuckOnce.wasHeld && stuckOnce.wasLeader && stuckOnce.clearTicks == 1, "one off tick counts as one tick");
    const auto stuckTwice = noteLeaderHold(stuckOnce, {});
    check(!stuckTwice.wasHeld && stuckTwice.clearTicks == 0, "the next off tick clears the memory");

    auto gap = campWorld();
    gap.party      = false;
    gap.leads      = false;
    gap.listed     = 0;
    gap.accounted  = 0;
    gap.wasHeld    = true;
    gap.wasLeader  = true;
    gap.clearTicks = 0;
    const auto noParty = decideLeaderHold(gap);
    check(noParty.hold && noParty.stuck && !noParty.memberHeld, "a one-tick party gap keeps the leader hold");

    auto memberGap = campWorld();
    memberGap.party      = false;
    memberGap.leads      = false;
    memberGap.listed     = 0;
    memberGap.accounted  = 0;
    memberGap.wasHeld    = true;
    memberGap.wasLeader  = false;
    memberGap.clearTicks = 0;
    const auto memberGone = decideLeaderHold(memberGap);
    check(memberGone.stuck && !memberGone.hold && !memberGone.memberHeld, "a no-party stuck tick does not take the member hold");

    auto lostLead = campWorld();
    lostLead.leads      = false;
    lostLead.wasHeld    = true;
    lostLead.wasLeader  = true;
    lostLead.clearTicks = 0;
    const auto leadLoss = decideLeaderHold(lostLead);
    check(leadLoss.hold && leadLoss.memberHeld && !leadLoss.stuck, "a one-tick lead loss keeps the leader hold");

    auto signalGap = campWorld();
    signalGap.leads      = false;
    signalGap.recruit    = false;
    signalGap.wasHeld    = true;
    signalGap.wasLeader  = true;
    signalGap.clearTicks = 0;
    const auto lostSignal = decideLeaderHold(signalGap);
    check(lostSignal.stuck && lostSignal.hold && lostSignal.memberHeld, "a one-tick camp-signal gap keeps the leader and member holds");
    auto lossMem = noteLeaderHold(heldMem, leadLoss);
    check(lossMem.wasHeld && !lossMem.wasLeader, "the lead-loss tick does not keep the leader mark");
    auto stayed = campWorld();
    stayed.leads      = false;
    stayed.wasHeld    = lossMem.wasHeld;
    stayed.wasLeader  = lossMem.wasLeader;
    stayed.clearTicks = lossMem.clearTicks;
    const auto memberNow = decideLeaderHold(stayed);
    check(!memberNow.hold && memberNow.memberHeld, "a lead that stays moved is only a member hold");

    auto poolField = campWorld();
    poolField.cohortLeader = false;
    poolField.cohortEvent  = true;
    poolField.campPull     = true;
    const auto poolBattle = decideLeaderHold(poolField);
    check(poolBattle.hold && poolBattle.campParty && !poolBattle.cohortMission, "a pool camp stays a camp when its leader is in a battlefield");
    auto poolMemberField = poolField;
    poolMemberField.leads = false;
    const auto poolMemberHeld = decideLeaderHold(poolMemberField);
    check(poolMemberHeld.memberHeld && !poolMemberHeld.hold, "a pool camp member stays held in a battlefield");

    auto cohortOff = cohort;
    cohortOff.cohortEvent = true;
    cohortOff.wasHeld     = true;
    cohortOff.wasLeader   = true;
    const auto cohortReleased = decideLeaderHold(cohortOff);
    check(!cohortReleased.hold && !cohortReleased.stuck, "a cohort endgame event ends the hold on that tick");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
