// LVL18 round 2. The meet walk yields for a hunt only in the one case the notes name.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/lvl18_test.cc -o /tmp/lvl18_test && /tmp/lvl18_test

#include "bot_lvl18.h"
#include "bot_solo_pick.h"

#include <iostream>
#include <string>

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

auto conAt(const bots::SoloCon con) -> std::uint8_t
{
    return static_cast<std::uint8_t>(con);
}

} // namespace

int main()
{
    using namespace bots;

    check(!lvl18RoadHunt(false, false, false, kLvl18Level, true, true, true), "switch off keeps the walk");
    check(!lvl18RoadHunt(true, true, false, kLvl18Level, true, true, true), "a party keeps the walk");
    check(!lvl18RoadHunt(true, false, true, kLvl18Level, true, true, true), "a party already here keeps the walk");
    check(!lvl18RoadHunt(true, false, false, 17, true, true, true), "under 18 keeps the walk");
    check(!lvl18RoadHunt(true, false, false, 19, true, true, true), "over 18 keeps the walk");
    check(!lvl18RoadHunt(true, false, false, kLvl18Level, false, true, true), "a city keeps the walk");
    check(!lvl18RoadHunt(true, false, false, kLvl18Level, true, false, true), "no hop list keeps the walk");
    check(!lvl18RoadHunt(true, false, false, kLvl18Level, true, true, false), "HUNT off keeps the walk");
    check(lvl18RoadHunt(true, false, false, kLvl18Level, true, true, true), "an unpartied 18 in a field hunts");

    const auto pool = lvl18Bars(true);
    check(pool.hp == kLvl18RoadPickHp && pool.mp == kLvl18BarMp && !pool.mpIgnored, "a job with MP uses 90 HP and 50 MP");
    const auto noMp = lvl18Bars(false);
    check(noMp.hp == kLvl18RoadPickHp && noMp.mpIgnored, "no MP pool ignores MP");

    check(lvl18OnRoad(true, false, 89, 100, pool) == Lvl18Road::Rest, "89 HP kneels (round 4 bar 90)");
    check(lvl18OnRoad(true, false, 90, 49, pool) == Lvl18Road::Rest, "49 MP kneels");
    check(lvl18OnRoad(true, false, 100, 0, pool) == Lvl18Road::Rest, "empty MP kneels when the job has a pool");
    check(lvl18OnRoad(true, false, 90, 50, pool) == Lvl18Road::Hunt, "90 HP and 50 MP hunts");
    check(lvl18OnRoad(true, false, 100, 0, noMp) == Lvl18Road::Hunt, "full HP and no MP pool hunts");
    check(lvl18OnRoad(true, false, 38, 0, noMp) == Lvl18Road::Rest, "38 HP kneels on live percent");
    check(lvl18OnRoad(true, true, 3, 0, pool) == Lvl18Road::Walk, "engaged at 3 HP does not kneel");
    check(lvl18OnRoad(true, true, 100, 100, pool) == Lvl18Road::Walk, "engaged does not start a hunt");
    check(lvl18OnRoad(false, false, 10, 0, pool) == Lvl18Road::Walk, "off the road walk keeps walking");

    check(roadConAllowed(conAt(SoloCon::EvenMatch)), "Even Match is a road con");
    check(!roadConAllowed(conAt(SoloCon::Tough)), "Tough is not a road con");
    check(!roadConAllowed(conAt(SoloCon::VeryTough)), "Very Tough is not a road con");
    check(!roadConAllowed(conAt(SoloCon::IncrediblyTough)), "Incredibly Tough is not a road con");
    check(!roadPickRefused(conAt(SoloCon::EvenMatch), 18, 18), "own level Even Match passes the subjob-farm cap");
    check(roadHuntRefused(conAt(SoloCon::EvenMatch), 18, 18), "round 4: Even Match is not a road hunt pick");
    check(!roadHuntRefused(conAt(SoloCon::DecentChallenge), 17, 18), "round 4: Decent Challenge is a road hunt pick");
    check(!roadHuntRefused(conAt(SoloCon::EasyPrey), 15, 18), "Easy Prey is a road hunt pick");
    check(roadHuntRefused(conAt(SoloCon::DecentChallenge), 19, 18), "a mob above the bot is refused on the road");
    check(roadPickRefused(conAt(SoloCon::Tough), 18, 18), "same-level Tough is refused");
    check(roadPickRefused(conAt(SoloCon::EvenMatch), 19, 18), "a mob above the bot is refused");
    check(!soloConAllowed(conAt(SoloCon::Tough), false, false), "the old solo gate still stops at Even Match");

    ToughPickFacts road;
    road.focus    = true;
    road.road     = true;
    road.botLevel = 18;
    road.mobLevel = 19;
    road.con      = conAt(SoloCon::Tough);
    check(toughPickKept(road) == EngageKept::Refused && refuseToughPick(road), "Tough on the road is refused");
    check(engageKeptNote(road, "pick")[0] == '\0', "kept: lvl18 does not override Tough");

    road.con = conAt(SoloCon::VeryTough);
    check(toughPickKept(road) == EngageKept::Refused && refuseToughPick(road), "Very Tough on the road is refused");

    road.con      = conAt(SoloCon::EvenMatch);
    road.mobLevel = 19;
    check(toughPickKept(road) == EngageKept::Refused && refuseToughPick(road), "Even Match above the bot is refused on the road");

    road.mobLevel = 18;
    check(toughPickKept(road) == EngageKept::Refused && refuseToughPick(road), "round 4: Even Match at the bot's level is refused on the road");
    road.con = conAt(SoloCon::DecentChallenge);
    check(toughPickKept(road) == EngageKept::Weak && !refuseToughPick(road), "Decent Challenge at the bot's level stays the weak keep");

    road.onBot = true;
    road.con   = conAt(SoloCon::Tough);
    road.mobLevel = 19;
    check(toughPickKept(road) == EngageKept::OnBot && !refuseToughPick(road), "a mob already on the bot is still fought");

    road.onBot = false;
    road.road  = false;
    road.con   = conAt(SoloCon::Tough);
    check(toughPickKept(road) == EngageKept::Refused && refuseToughPick(road), "Tough is refused when the road flag is off");

    check(!lvl18SkipZone(false, 2, 1000 + kLvl18DeathSec, 2, 0, 1000), "switch off does not skip the death zone");
    check(lvl18SkipZone(true, 2, 1000 + kLvl18DeathSec, 2, 0, 1000), "switch on skips the death zone");
    check(!lvl18SkipZone(true, 2, 1000 + kLvl18DeathSec, 2, 2, 1000), "the goal zone is not skipped");
    check(!lvl18SkipZone(true, 2, 1000 + kLvl18DeathSec, 9, 0, 1000), "another zone is not skipped");
    check(!lvl18SkipZone(true, 2, 1000 + kLvl18DeathSec, 2, 0, 1000 + kLvl18DeathSec), "the skip ends at 60 min");

    Lvl18DeathBook book;
    book.remember(7, 2, 1000);
    check(book.blocks(7, 2, 0, 1000 + kLvl18DeathSec - 1), "that bot's zone is cooling one second early");
    check(!book.blocks(7, 9, 0, 1000), "a different zone is not that death");
    check(!book.blocks(8, 2, 0, 1000), "another bot is not cooling");
    check(book.takeTell(7, 2), "the other-road line is once");
    check(!book.takeTell(7, 2), "the other-road line does not repeat");
    check(!book.blocks(7, 2, 0, 1000 + kLvl18DeathSec), "the row is gone at 60 min");

    Lvl18DeathBook two;
    two.remember(7, 2, 1000);
    two.remember(7, 9, 2000);
    check(two.blocks(7, 2, 0, 2000), "a death in B does not reopen A");
    check(two.blocks(7, 9, 0, 2000), "B is cooling on its own clock");
    check(two.takeTell(7, 2) && two.takeTell(7, 9), "each cooled zone is named once");
    check(!two.takeTell(7, 2) && !two.takeTell(7, 9), "a second edge into either zone stays quiet");
    check(!two.blocks(7, 2, 0, 1000 + kLvl18DeathSec), "A opens when its own hour ends");
    check(two.blocks(7, 9, 0, 1000 + kLvl18DeathSec), "B is still cooling when A opens");

    Lvl18DeathBook capped;
    capped.remember(7, 1, 1000);
    capped.remember(7, 2, 1001);
    capped.remember(7, 3, 1002);
    capped.remember(7, 4, 1003);
    capped.remember(7, 5, 1004);
    check(capped.count(7) == kLvl18ZonesPerBot, "a bot keeps four zones");
    check(!capped.blocks(7, 1, 0, 1004), "the fifth zone drops the one that ends first");
    check(capped.blocks(7, 2, 0, 1004) && capped.blocks(7, 5, 0, 1004), "the later zones stay");

    Lvl18DeathBook bounded;
    for (std::uint32_t id = 1; id <= static_cast<std::uint32_t>(kLvl18DeathBookCap) + 40; ++id)
    {
        bounded.remember(id, 2, 5000);
    }
    check(bounded.zones() <= kLvl18DeathBookCap, "the book stays within its cap");
    check(bounded.blocks(static_cast<std::uint32_t>(kLvl18DeathBookCap) + 40, 2, 0, 5000), "the newest death is kept");
    check(!bounded.blocks(1, 2, 0, 5000), "the oldest bot is dropped when the book is full");
    check(bounded.blocks(100, 2, 0, 5000), "a row still inside the cap is cooling");
    bounded.remember(3, 4, 5000 + kLvl18DeathSec);
    check(bounded.zones() == 1, "remember drops every expired row");
    check(!bounded.blocks(100, 2, 0, 5000 + kLvl18DeathSec), "an expired row is not that bot's road anymore");

    Lvl18DeathBook gone;
    gone.remember(7, 2, 1000);
    gone.forget(7);
    check(!gone.blocks(7, 2, 0, 1000) && gone.count(7) == 0, "logout drops that bot's zones");

    check(lvl18RoadBarReady(90, 50, true) && lvl18OnRoad(true, false, 90, 50, pool) == Lvl18Road::Hunt, "90 HP hunts on the road bar");
    check(!lvl18RoadBarReady(79, 50, true) && lvl18OnRoad(true, false, 79, 50, pool) == Lvl18Road::Rest, "round 4: 79 HP rests (bar 90), it never stalls between rest and hunt");
    check(!lvl18RoadBarReady(71, 100, true) && lvl18OnRoad(true, false, 71, 100, pool) == Lvl18Road::Rest, "71 HP (the Aelle case) rests and is not a pick");
    check(!lvl18RoadBarReady(95, 49, true) && lvl18OnRoad(true, false, 95, 49, pool) == Lvl18Road::Rest, "95 HP with low MP still rests");
    check(lvl18RoadBarReady(90, 0, false) && lvl18OnRoad(true, false, 90, 0, noMp) == Lvl18Road::Hunt, "90 HP with no MP pool hunts");

    check(lvl18HoldMeetTick(true, false, kLvl18Level, true, false), "a yielded meet tick does not pick an uncapped mob");
    check(!lvl18HoldMeetTick(true, false, kLvl18Level, true, true), "a trip with the meet still set still runs");
    check(!lvl18HoldMeetTick(false, false, kLvl18Level, true, false), "switch off still falls through after a yield");
    check(!lvl18HoldMeetTick(true, true, kLvl18Level, true, false), "a party does not hold the yielded tick");
    check(!lvl18HoldMeetTick(true, false, 19, true, false), "level 19 does not hold the yielded tick");
    check(!lvl18HoldMeetTick(true, false, kLvl18Level, false, false), "no meet does not hold the tick");

    check(lvl18RoadGate(true, conAt(SoloCon::Tough), 18, 18), "road Tough is refused");
    check(!lvl18RoadGate(false, conAt(SoloCon::Tough), 18, 18), "a non-road con is not the road gate");
    check(lvl18RoadGate(true, conAt(SoloCon::EvenMatch), 19, 18), "a higher level is refused on the road");
    check(!lvl18RoadGate(true, conAt(SoloCon::DecentChallenge), 18, 18), "Decent Challenge at 18 is still a road pick");

    ToughPickFacts safeOff;
    safeOff.road     = true;
    safeOff.focus    = true;
    safeOff.botLevel = 18;
    safeOff.mobLevel = 18;
    safeOff.con      = conAt(SoloCon::Tough);
    check(toughPickKept(safeOff) == EngageKept::Refused && refuseToughPick(safeOff), "dropToughPick refuses road Tough");
    check(engageKeptNote(safeOff, "pick")[0] == '\0', "a refused road Tough does not print kept: lvl18");
    safeOff.onBot = true;
    check(toughPickKept(safeOff) == EngageKept::OnBot && !refuseToughPick(safeOff), "a mob already on the bot is kept");
    safeOff.onBot = false;
    safeOff.road  = false;
    // The old "switch off keeps a non-road Tough" case was SAFE_SOLO_PICKS.
    check(toughPickKept(safeOff) == EngageKept::Refused && refuseToughPick(safeOff), "a plain Tough hunt is refused");

    check(lvl18SkipCrowd(0), "a road hunt skips the crowd pick");
    check(!lvl18SkipCrowd(-1), "a normal hunt still uses the crowd pick");

    check(lvl18SkipRoad(true, false, kLvl18Level, true, true), "nearestExit skips a cooled zone");
    check(!lvl18SkipRoad(true, false, kLvl18Level, true, false), "an exit into an open zone is kept");
    check(!lvl18SkipRoad(true, true, kLvl18Level, true, true), "a party does not skip the cooled exit");
    check(!lvl18SkipRoad(true, false, 19, true, true), "level 19 does not skip the cooled exit");
    check(!lvl18SkipRoad(false, false, kLvl18Level, true, true), "switch off does not skip the exit");
    check(!lvl18SkipRoad(true, false, kLvl18Level, false, true), "a non-party walk does not skip the exit");

    check(lvl18MeetOnFail(true, true, true) == Lvl18MeetMiss::Park, "no walking route while a zone cools parks, no travel");
    check(lvl18MeetOnFail(true, true, false) == Lvl18MeetMiss::AsBefore, "a failure with nothing cooling is the old meet");
    check(lvl18MeetOnFail(false, true, true) == Lvl18MeetMiss::AsBefore, "switch off still travels");
    check(lvl18MeetOnFail(true, false, true) == Lvl18MeetMiss::AsBefore, "a partied or older bot still travels");
    check(lvl18WaitMinutes(1000 + kLvl18DeathSec, 1000) == 60, "a fresh cooldown waits 60 min");
    check(lvl18WaitMinutes(1000 + 90, 1000) == 2, "a short remainder rounds up to the next minute");

    Lvl18DeathFacts death;
    death.fixOn      = true;
    death.markedHere = true;
    death.level      = kLvl18Level;
    death.field      = true;
    death.huntOn     = true;
    death.stepping   = true;
    death.meetSet    = true;
    check(lvl18RecordDeath(death), "a road-hunt death cools the zone");
    death.markedHere = false;
    check(!lvl18RecordDeath(death), "a death off the road hunt does not cool");
    death.markedHere = true;
    death.onTrip     = true;
    check(!lvl18RecordDeath(death), "a trip death does not cool and does not end that route");
    death.onTrip  = false;
    death.helping = true;
    check(!lvl18RecordDeath(death), "a help death does not cool");
    death.helping = false;
    death.ordered = true;
    check(!lvl18RecordDeath(death), "an ordered fight does not cool");
    death.ordered  = false;
    death.shipHeld = true;
    check(!lvl18RecordDeath(death), "a ship stand does not cool");
    death.shipHeld = false;
    death.huntOn   = false;
    check(!lvl18RecordDeath(death), "HUNT off does not cool");
    death.huntOn    = true;
    death.partyHere = true;
    check(!lvl18RecordDeath(death), "a party already in the zone does not cool");
    death.partyHere = false;
    death.inParty   = true;
    check(!lvl18RecordDeath(death), "a party member does not cool");
    death.inParty = false;
    death.fixOn   = false;
    check(!lvl18RecordDeath(death), "switch off does not cool a death");
    death.fixOn = true;
    death.field = false;
    check(!lvl18RecordDeath(death), "a city death does not cool");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
