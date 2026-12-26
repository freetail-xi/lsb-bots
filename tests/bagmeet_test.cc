// MEET_KEEPS_TRIP. Which plan may replace a party-meet walk, and when the bag errand may start.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/bagmeet_test.cc -o /tmp/bagmeet_test && /tmp/bagmeet_test

#include "bot_meet_keep.h"

#include <iostream>
#include <string>
#include <string_view>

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

auto held(const bool switchOn, const bool live, const std::string_view what) -> bool
{
    return !bots::meetkeep::mayReplaceMeet(switchOn, live, what);
}

int main()
{
    // 1. Switch on, meet walk in progress: each lower errand waits. Switch off: each may replace.
    {
        const std::string_view kinds[] = { "bag", "shop", "bazaar", "farm", "gather", "fish", "craft" };
        bool onHolds = true;
        bool offAllows = true;
        bool idleAllows = true;
        for (const auto kind : kinds)
        {
            if (!held(true, true, kind))
            {
                onHolds = false;
            }
            if (held(false, true, kind))
            {
                offAllows = false;
            }
            if (held(true, false, kind))
            {
                idleAllows = false;
            }
        }
        check(onHolds && offAllows && idleAllows, "1 errand kinds", "on: the seven wait; off, or no meet walk: they may replace");
    }

    // 2. A mission walk, a follow, a join, an order, and the meet itself still replace, switch on.
    {
        const std::string_view kinds[] = { "mission", "subjob", "hourglass", "follow", "pfollow", "party", "recruit", "camp", "home", "order" };
        bool allows = true;
        for (const auto kind : kinds)
        {
            if (held(true, true, kind))
            {
                allows = false;
            }
        }
        const bool auction = !held(true, true, "auction");
        check(allows && auction, "2 other plans", "mission, follow, join, order, and auction may still replace");
    }

    // 3. Bag work (accept, farm, craft, gather, buy) is wider than the Lower Jeuno turn-in.
    // A level 10 on a levelling meet does not work and does not walk to Jeuno.
    // A level 25 missing one piece may work, and does not turn in until it can finish.
    {
        bots::meetkeep::BagWork grown;
        grown.switchOn      = true;
        grown.fameMet       = true;
        grown.level18OrMore = true;
        grown.meetInReach   = true;

        const bool workReady = bots::meetkeep::bagMayWork(grown);
        const bool tripReady = bots::meetkeep::bagMayTurnIn(grown, true);
        const bool tripPoor  = !bots::meetkeep::bagMayTurnIn(grown, false);

        bots::meetkeep::BagWork off;
        off.switchOn = false;
        off.fameMet  = false;
        const bool oldWork = bots::meetkeep::bagMayWork(off);
        const bool oldTrip = bots::meetkeep::bagMayTurnIn(off, false);

        bots::meetkeep::BagWork fame = grown;
        fame.fameMet                 = false;
        const bool fameWork = !bots::meetkeep::bagMayWork(fame);
        const bool fameTrip = !bots::meetkeep::bagMayTurnIn(fame, true);

        bots::meetkeep::BagWork band = grown;
        band.level18OrMore           = false;
        band.meetInReach             = true;
        const bool bandWork = !bots::meetkeep::bagMayWork(band);
        const bool bandTrip = !bots::meetkeep::bagMayTurnIn(band, false);

        bots::meetkeep::BagWork noMeet = band;
        noMeet.meetInReach             = false;
        const bool noMeetWork = bots::meetkeep::bagMayWork(noMeet);
        const bool noMeetTrip = !bots::meetkeep::bagMayTurnIn(noMeet, false);

        check(workReady && tripReady && tripPoor && oldWork && oldTrip && fameWork && fameTrip && bandWork && bandTrip && noMeetWork && noMeetTrip,
              "3 bag gate", "level 25 may seek a missing piece; the Jeuno turn-in needs a finish; a level 10 with a meet does neither");
    }

    // 5. The yield does not depend on the zone. All seven yield while the meet route is held.
    // Switch off, they take the tick. Another trip's walk is not held.
    {
        const std::string_view kinds[] = { "bag", "shop", "bazaar", "farm", "gather", "fish", "craft" };
        bots::meetkeep::ErrandTick live;
        live.switchOn      = true;
        live.partyMeetLive = true;
        live.walkKind      = 1;
        bool yields    = true;
        bool offRuns   = true;
        bool otherRuns = true;
        for (const auto kind : kinds)
        {
            if (bots::meetkeep::errandTakesTick(live, kind))
            {
                yields = false;
            }
            bots::meetkeep::ErrandTick off = live;
            off.switchOn                   = false;
            if (!bots::meetkeep::errandTakesTick(off, kind))
            {
                offRuns = false;
            }
            bots::meetkeep::ErrandTick other = live;
            other.walkKind                   = 2;
            if (!bots::meetkeep::errandTakesTick(other, kind))
            {
                otherRuns = false;
            }
        }
        bots::meetkeep::ErrandTick mission = live;
        mission.missionClears             = true;
        const bool missionRuns = bots::meetkeep::errandTakesTick(mission, "shop");
        check(yields && offRuns && otherRuns && missionRuns, "5 errand tick",
              "the seven yield in this zone or another; off, another walk, or a mission step: they run");
    }

    // 6. A party label with no live meet does not hold. A live meet with no walk yet does,
    // so the first hop can be labelled. A live meet and a party walk does. Another walk does not.
    {
        const bool stale     = !bots::meetkeep::meetRouteHeld(false, 1);
        const bool pending   = bots::meetkeep::meetRouteHeld(true, 0);
        const bool party     = bots::meetkeep::meetRouteHeld(true, 1);
        const bool other     = !bots::meetkeep::meetRouteHeld(true, 2);
        const bool neither   = !bots::meetkeep::meetRouteHeld(false, 0);
        bots::meetkeep::ErrandTick staleTick;
        staleTick.switchOn      = true;
        staleTick.partyMeetLive = false;
        staleTick.walkKind      = 1;
        const bool staleRuns = bots::meetkeep::errandTakesTick(staleTick, "shop");
        check(stale && pending && party && other && neither && staleRuns, "6 meet hold",
              "a stale party label does not hold; a live meet with a free route does");
    }

    // 7. Three minutes with less than 30 yalms of movement lets the errand run.
    // Two minutes, 30 yalms, a hop, or a zone change still yields.
    {
        bots::meetkeep::ErrandTick row;
        row.switchOn         = true;
        row.partyMeetLive    = true;
        row.walkKind         = 1;
        row.move.minutesOpen = 2;
        row.move.netYalms    = 0.0f;
        const bool holds = !bots::meetkeep::errandTakesTick(row, "shop");
        bots::meetkeep::MeetMove early;
        early.minutesOpen = 2;
        const bool notYet = !bots::meetkeep::meetTripStalled(early);
        row.move.minutesOpen = 3;
        row.move.netYalms    = 29.0f;
        const bool resumes = bots::meetkeep::errandTakesTick(row, "farm");
        bots::meetkeep::MeetMove still = row.move;
        const bool stalled = bots::meetkeep::meetTripStalled(still);
        bots::meetkeep::MeetMove moved = still;
        moved.netYalms = 30.0f;
        const bool walking = !bots::meetkeep::meetTripStalled(moved);
        bots::meetkeep::MeetMove hopped = still;
        hopped.hopAdvanced = true;
        const bool hopClear = !bots::meetkeep::meetTripStalled(hopped);
        bots::meetkeep::MeetMove zoned = still;
        zoned.zoneChanged = true;
        const bool zoneClear = !bots::meetkeep::meetTripStalled(zoned);
        row.move.hopAdvanced = true;
        const bool hopHolds = !bots::meetkeep::errandTakesTick(row, "craft");
        check(holds && notYet && resumes && stalled && walking && hopClear && zoneClear && hopHolds, "7 stall",
              "three minutes under 30 yalms lets errands resume; moving, a hop, or a zone change does not");
    }

    // 4. A level goal keeps the meet. A steered goal that is not a level step lets the mission clear it. Switch off always clears.
    {
        const bool leveling = !bots::meetkeep::missionClearsMeet(true, true, true);
        const bool mission  = bots::meetkeep::missionClearsMeet(true, true, false);
        const bool noLadder = !bots::meetkeep::missionClearsMeet(true, false, false);
        const bool off      = bots::meetkeep::missionClearsMeet(false, true, true);
        check(leveling && mission && noLadder && off, "4 mission clear", "a level goal keeps the meet; a mission step before it may clear");
    }

    if (gFailed != 0)
    {
        std::cout << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << gPassed << " passed\n";
    return 0;
}
