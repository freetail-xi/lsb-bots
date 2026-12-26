// MEET_WALK_FIX and the movement stall. The closed-pair table, the scaled hop budget, and the stall rule.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/meetwalk_test.cc -o /tmp/meetwalk_test && /tmp/meetwalk_test

#include "bot_meet_keep.h"
#include "bot_meet_walk.h"

#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

int main()
{
    using bots::meetkeep::MeetMove;
    using bots::meetwalk::FlatPt;

    // Movement stall. A long crossing that is still moving is not a stall.
    {
        MeetMove moving;
        moving.minutesOpen = 10;
        moving.netYalms    = 30.0f;
        const bool walks = !bots::meetkeep::meetTripStalled(moving);

        MeetMove early;
        early.minutesOpen = 2;
        early.netYalms    = 0.0f;
        const bool young = !bots::meetkeep::meetTripStalled(early);

        MeetMove stuck;
        stuck.minutesOpen = 3;
        stuck.netYalms    = 29.9f;
        const bool stalled = bots::meetkeep::meetTripStalled(stuck);

        MeetMove fight = stuck;
        fight.held     = true;
        const bool held = !bots::meetkeep::meetTripStalled(fight);

        MeetMove hopped = stuck;
        hopped.hopAdvanced = true;
        const bool hop = !bots::meetkeep::meetTripStalled(hopped);

        MeetMove zoned = stuck;
        zoned.zoneChanged = true;
        const bool zone = !bots::meetkeep::meetTripStalled(zoned);

        MeetMove failed;
        failed.walkFailed  = true;
        failed.minutesOpen = 0;
        failed.netYalms    = 400.0f;
        const bool dead = bots::meetkeep::meetTripStalled(failed);

        MeetMove failedHop = failed;
        failedHop.hopAdvanced = true;
        const bool cleared = !bots::meetkeep::meetTripStalled(failedHop);

        check(walks && young && stalled && held && hop && zone && dead && cleared, "stall",
              "under 30 yalms for 3 minutes stalls; moving, a fight, a hop, a zone, or a failed walk that then hops does not");
    }

    // z37e -> z5c4 is closed. The way back out, and Toraimarai, are not.
    {
        const auto zone = bots::meetwalk::kInnerHorutoto;
        const bool ruins = bots::meetwalk::crossClosed(zone, "z37e", "z5c4");
        const bool back  = bots::meetwalk::crossClosed(zone, "z38a", "z5ca");
        const bool ret   = !bots::meetwalk::crossClosed(zone, "z37e", "z5ca");
        const bool canal = !bots::meetwalk::crossClosed(zone, "z37e", "z5cc");
        const bool other = !bots::meetwalk::crossClosed(115, "z37e", "z5c4");
        const bool none  = !bots::meetwalk::crossClosed(zone, "", "z5c4");
        const int  east  = bots::meetwalk::pairSide(zone, "z5c4");
        const int  west  = bots::meetwalk::pairSide(zone, "z5ca");
        const int  miss  = bots::meetwalk::pairSide(zone, "z5cc");
        const bool far   = bots::meetwalk::farDoorClosed(west, east);
        const bool near  = !bots::meetwalk::farDoorClosed(west, west);
        const bool unk   = !bots::meetwalk::farDoorClosed(0, east);
        check(ruins && back && ret && canal && other && none && east == 2 && west == 1 && miss == 0 && far && near && unk, "closed pair",
              "Inner Horutoto z37e -> z5c4 and the reverse are closed; the return door and Toraimarai stay open");
    }

    // Floor is today's hop minutes. A long far route scales. A ride adds nothing. The trip is the sum.
    {
        const float floor = 30.0f * 60.0f;
        const float speed = 5.0f;
        const float shortHop = bots::meetwalk::scaledHopSeconds(100.0f, speed, floor, false);
        const float longHop  = bots::meetwalk::scaledHopSeconds(100000.0f, speed, floor, false);
        const float ride     = bots::meetwalk::scaledHopSeconds(100000.0f, speed, floor, true);
        const float expectLong = (100000.0f / speed) * bots::meetwalk::kHopSlack;
        const FlatPt pts[] = { { 0.0f, 0.0f }, { 3.0f, 0.0f }, { 3.0f, 4.0f } };
        const float path = bots::meetwalk::flatPathYalms(pts);
        const float hops[] = { shortHop, ride, longHop };
        const float budget = bots::meetwalk::tripBudgetSeconds(hops);
        const float estimate = 100.0f / speed + expectLong / bots::meetwalk::kHopSlack;
        const bool fits = bots::meetwalk::tripFits(estimate, budget);
        const bool over = !bots::meetwalk::tripFits(budget + 1.0f, budget);
        const bool zero = bots::meetwalk::tripFits(0.0f, 0.0f);
        check(shortHop == floor && longHop == expectLong && ride == 0.0f && path == 7.0f && budget == floor + expectLong && fits && over && zero,
              "hop budget", "a short hop stays at 30 min, a long hop is length/speed * 1.5, a ride is free, and the trip is the sum");
    }

    // Waiting at the dock, aboard, or at the meet is held. Held time is not part of the 3 minute window.
    {
        const bool waiting = bots::meetkeep::dockWaitHeld(true, false, false, false);
        const bool aboard  = bots::meetkeep::dockWaitHeld(false, true, false, false);
        const bool boarded = bots::meetkeep::dockWaitHeld(false, false, true, false);
        const bool voyage  = bots::meetkeep::dockWaitHeld(false, false, false, true);
        const bool approach = !bots::meetkeep::dockWaitHeld(false, false, false, false);
        const bool atMeet   = bots::meetkeep::meetPointHeld(true);
        const bool away     = !bots::meetkeep::meetPointHeld(false);
        MeetMove dock;
        dock.held        = waiting;
        dock.minutesOpen = 10;
        dock.netYalms    = 0.0f;
        const bool notStall = !bots::meetkeep::meetTripStalled(dock);
        const int  open     = bots::meetkeep::openSeconds(180, 180);
        const int  after    = bots::meetkeep::openSeconds(200, 180);
        MeetMove later;
        later.minutesOpen = open / 60;
        later.netYalms    = 0.0f;
        const bool still = !bots::meetkeep::meetTripStalled(later);
        check(waiting && aboard && boarded && voyage && approach && atMeet && away && notStall && open == 0 && after == 20 && still, "dock wait",
              "a dock wait, a ride, and standing at the meet are held, and held seconds do not open the stall window");
    }

    // The east mission door is on the east island. A walk that starts inside keeps both doors.
    {
        const int  east      = bots::meetwalk::islandSide(-15.9f, 20.0f);
        const int  west      = bots::meetwalk::islandSide(-200.0f, 60.0f);
        const int  edge      = bots::meetwalk::islandSide(-200.0f, 0.0f);
        const bool startOpen = !bots::meetwalk::pairDoorClosed(true, false, true, east, 1);
        const bool eastOpen  = !bots::meetwalk::pairDoorClosed(false, false, false, east, 2);
        const bool westShut  = bots::meetwalk::pairDoorClosed(false, false, false, east, 1);
        const bool cross     = bots::meetwalk::pairDoorClosed(false, true, true, 0, 0);
        const bool back      = !bots::meetwalk::pairDoorClosed(false, true, false, 0, 0);
        check(east == 2 && west == 1 && edge == 2 && startOpen && eastOpen && westShut && cross && back, "island",
              "(-15.9, 20) is east, the west box is west, a walk that starts inside closes nothing, and a cross does");
    }

    // A re-plan of the same meet keeps the trip sum. The hop clock resets only when the hop changes.
    {
        using bots::meetwalk::replanClock;
        auto clock = replanClock({}, false, 7, 270.0f * 60.0f, 30.0f * 60.0f);
        clock.walkedSec    = 100.0f * 60.0f;
        clock.hopWalkedSec = 20.0f * 60.0f;
        const auto same  = replanClock(clock, true, 7, 10.0f * 60.0f, 5.0f * 60.0f);
        const auto other = replanClock(clock, true, 8, 10.0f * 60.0f, 5.0f * 60.0f);
        const auto fresh = replanClock(clock, false, 1, 40.0f * 60.0f, 30.0f * 60.0f);
        const bool kept = same.open && same.budgetSec == clock.budgetSec && same.walkedSec == clock.walkedSec && same.hopWalkedSec == clock.hopWalkedSec &&
                          same.hopBudgetSec == clock.hopBudgetSec;
        const bool hopReset = other.budgetSec == clock.budgetSec && other.walkedSec == clock.walkedSec && other.hopWalkedSec == 0.0f &&
                              other.hopBudgetSec == 5.0f * 60.0f && other.hopId == 8;
        const bool newMeet = fresh.walkedSec == 0.0f && fresh.hopWalkedSec == 0.0f && fresh.budgetSec == 40.0f * 60.0f;
        auto       spent   = same;
        spent.walkedSec    = spent.budgetSec;
        const bool sum     = bots::meetwalk::tripSumOver(spent) && !bots::meetwalk::tripSumOver(same);
        const bool hop     = !bots::meetwalk::hopClockOver(same);
        const auto markA   = bots::meetwalk::HopMark{ 0, 42, 0, 0 };
        const auto markB   = bots::meetwalk::HopMark{ 0, 43, 0, 0 };
        const bool sameHop = bots::meetwalk::sameHopMark(markA, markA) && !bots::meetwalk::sameHopMark(markA, markB);
        check(kept && hopReset && newMeet && sum && hop && sameHop, "replan",
              "the trip sum stays across a re-plan, and the hop clock stays only for the same hop");
    }

    // The scaled budget is always at least the estimate, so that compare never refuses a plan.
    // MEET_TRIP_MAX_MINUTES does. The three cities' straight-line dunes walks are under 75. Three hours is not.
    {
        const float ceiling   = 75.0f * 60.0f;
        const float speed     = 80.0f / 17.0f;
        const float threeHour = 3.0f * 3600.0f;
        const float scaled    = bots::meetwalk::scaledHopSeconds(threeHour * speed, speed, 30.0f * 60.0f, false);
        const bool  oldRule   = bots::meetwalk::tripFits(threeHour, scaled);
        const bool  refused   = !bots::meetwalk::tripFits(threeHour, ceiling);
        const bool  windurst  = bots::meetwalk::tripFits(12.0f * 60.0f, ceiling);
        const bool  sandoria  = bots::meetwalk::tripFits(14.0f * 60.0f, ceiling);
        const bool  bastok    = bots::meetwalk::tripFits(36.0f * 60.0f, ceiling);
        check(oldRule && refused && windurst && sandoria && bastok && scaled > threeHour, "ceiling",
              "12, 14, and 36 minutes fit in 75; 3 hours does not, even though its scaled hop budget would accept it");
    }

    if (gFailed != 0)
    {
        std::cout << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << gPassed << " passed\n";
    return 0;
}
