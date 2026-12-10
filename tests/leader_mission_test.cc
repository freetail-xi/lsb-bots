// A leader of a forming or formed camp party holds a personal mission trip (bot_party_ready.h). Not part of the
// xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/leader_mission_test.cc -o /tmp/leader_mission_test && /tmp/leader_mission_test

#include "bot_party_ready.h"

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
    check(!decideLeaderHold(cohort).hold, "leader in a cohort mission party does not hold");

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
    check(!decideLeaderHold(intoCohort).hold, "lead handed over into a cohort mission: the new leader does not hold");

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
    poolMate.leaderHasTrip = false;
    const auto mate = decideLeaderHold(poolMate);
    check(!mate.hold && !mate.memberHeld && !mate.campParty, "a pool member of a cohort-led party on its mission keeps its trip");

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

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
