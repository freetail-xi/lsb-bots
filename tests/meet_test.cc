// Party-meet and no-vendor decisions. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/meet_test.cc -o /tmp/meet_test && /tmp/meet_test

#include "bot_meet.h"

#include <iostream>
#include <string>
#include <vector>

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

auto reasonOf(const bots::MeetChoice& choice) -> std::string
{
    return choice.reason != nullptr ? choice.reason : "";
}

int main()
{
    // 1. A route that is inside the cap starts the walk.
    {
        bots::MeetFacts facts;
        facts.meetFix = true;
        facts.route   = bots::MeetRoute::Ok;
        const auto choice = bots::decideMeet(facts);
        check(choice.action == bots::MeetAction::StartWalk && choice.reason == nullptr, "1 route ok", "starts the walk");
    }

    // 2. Over the hop cap, and warps were already in the search, refuses. Warps that have not
    //    been tried yet are still a route.
    {
        bots::MeetFacts over;
        over.meetFix    = true;
        over.route      = bots::MeetRoute::OverCap;
        over.warpsOn    = false;
        over.warpsTried = true;
        const auto bare = bots::decideMeet(over);
        over.warpsOn    = true;
        over.warpsTried = false;
        const auto warp = bots::decideMeet(over);
        over.warpsTried = true;
        const auto tried = bots::decideMeet(over);
        const bool ok    = bare.action == bots::MeetAction::Refuse && reasonOf(bare) == "over the hop cap" &&
                        warp.action == bots::MeetAction::StartWalk &&
                        tried.action == bots::MeetAction::Refuse && reasonOf(tried) == "over the hop cap";
        check(ok, "2 over cap", "refuse unless warps are still unused");
    }

    // 3. No zone line, ship, or warp refuses. The bot does not stand on it.
    {
        bots::MeetFacts facts;
        facts.meetFix = true;
        facts.route   = bots::MeetRoute::NoRoute;
        const auto choice = bots::decideMeet(facts);
        check(choice.action == bots::MeetAction::Refuse && reasonOf(choice) == "no route", "3 no route", "refuses");
    }

    // 4. A closed trip that already failed refuses. It does not sit out the hop window.
    {
        bots::MeetFacts facts;
        facts.meetFix = true;
        facts.route   = bots::MeetRoute::Closed;
        const auto choice = bots::decideMeet(facts);
        check(choice.action == bots::MeetAction::Refuse && reasonOf(choice) == "closed trip", "4 closed trip", "refuses");
    }

    // 5. A search with no hop yet keeps the short wait, then refuses. A hop list is a walk
    //    even when the clock is past that wait. The switch off does not take the new answer.
    {
        bots::MeetFacts facts;
        facts.meetFix  = true;
        facts.route    = bots::MeetRoute::Pending;
        facts.shortSec = bots::kMeetShortWaitSec;
        facts.waitedSec = bots::kMeetShortWaitSec - 1;
        const auto wait = bots::decideMeet(facts);
        facts.waitedSec = bots::kMeetShortWaitSec;
        const auto late = bots::decideMeet(facts);
        facts.stepping  = true;
        const auto step = bots::decideMeet(facts);
        facts.stepping  = false;
        facts.meetFix   = false;
        facts.route     = bots::MeetRoute::OverCap;
        const auto off  = bots::decideMeet(facts);
        const bool ok   = wait.action == bots::MeetAction::StartWalk &&
                        late.action == bots::MeetAction::Refuse && reasonOf(late) == "no route" &&
                        step.action == bots::MeetAction::StartWalk &&
                        off.action == bots::MeetAction::Legacy;
        check(ok, "5 pending", "short wait, then no route; a hop list still walks");
    }

    // 6. The first "no vendor" is not backed off. The next ask inside 6 hours is. The same
    //    item is asked again once that window has passed.
    {
        const auto now = static_cast<std::int64_t>(1'000'000);
        const bool first = !bots::vendorBackedOff(0, now);
        const bool held  = bots::vendorBackedOff(now, now + bots::kNoVendorBackoffSec - 1);
        const bool again = !bots::vendorBackedOff(now, now + bots::kNoVendorBackoffSec);
        const bool skew  = !bots::vendorBackedOff(now + 10, now);
        check(first && held && again && skew, "6 no vendor", "6h backoff, then the want may be asked");
    }

    // 7. The short wait restarts when the walk has hops or a new search starts.
    //    A clock that stays on the first tick refuses a replan, a warp landing, an escape, and a shop.
    {
        bots::MeetClock clock;
        const int begun = bots::advanceMeetClock(clock, 1'000, false, true, 1);
        const int pending = bots::advanceMeetClock(clock, 1'000 + bots::kMeetShortWaitSec - 1, false, true, 1);
        bots::MeetFacts facts;
        facts.meetFix   = true;
        facts.route     = bots::MeetRoute::Pending;
        facts.shortSec  = bots::kMeetShortWaitSec;
        facts.waitedSec = pending;
        const auto still = bots::decideMeet(facts);
        facts.waitedSec  = bots::advanceMeetClock(clock, 1'000 + bots::kMeetShortWaitSec, false, true, 1);
        const auto late  = bots::decideMeet(facts);

        bots::MeetClock walked;
        bots::advanceMeetClock(walked, 1'000, false, true, 1);
        bots::advanceMeetClock(walked, 1'500, true, false, 1);
        const int replanned = bots::advanceMeetClock(walked, 1'000 + bots::kMeetShortWaitSec + 50, false, true, 2);
        const int sameHop   = bots::advanceMeetClock(walked, 9'000, false, true, 1);
        // The stepping call above was gen 1. Rebuild a clock that saw a hop on gen 1 and then kept that search.
        bots::MeetClock held;
        bots::advanceMeetClock(held, 1'000, true, false, 1);
        const int produced = bots::advanceMeetClock(held, 1'000 + bots::kMeetShortWaitSec + 500, false, true, 1);

        bots::MeetClock shop;
        bots::advanceMeetClock(shop, 1'000, false, true, 4);
        bots::advanceMeetClock(shop, 1'100, false, true, 4);
        bots::advanceMeetClock(shop, 1'000 + bots::kMeetShortWaitSec, false, false, 0);
        const int afterShop = bots::advanceMeetClock(shop, 1'000 + bots::kMeetShortWaitSec + 10, false, true, 4);

        const bool ok = begun == 0 && pending == bots::kMeetShortWaitSec - 1 &&
                        still.action == bots::MeetAction::StartWalk &&
                        late.action == bots::MeetAction::Refuse && reasonOf(late) == "no route" &&
                        replanned == 0 && sameHop == 0 && produced == 0 && afterShop == 0;
        check(ok, "7 short clock", "restarts on hops, a new search, and a shop; a hop is not timed");
    }

    // 8. MEET_FIX off does not skip the vendor scan. A rank change clears a skip that was on.
    {
        const auto now   = static_cast<std::int64_t>(1'000'000);
        const bool noted = bots::vendorBackedOff(now, now + 10);
        const bool off   = !bots::vendorSkipOn(false, false, noted);
        const bool on    = bots::vendorSkipOn(true, false, noted);
        const bool craft = bots::vendorRankChanged(3, 1, 4, 1);
        const bool nation = bots::vendorRankChanged(3, 1, 3, 2);
        const bool same  = !bots::vendorRankChanged(3, 1, 3, 1);
        const bool cleared = !bots::vendorSkipOn(true, true, noted);
        const bool fresh   = !bots::vendorSkipOn(true, false, false);
        // Three-way tie, every place reads as third. After the break one nation stays third and Banish is back on another shelf.
        const auto tied  = bots::nationRankWord(3, 3, 3);
        const auto broke = bots::nationRankWord(1, 2, 3);
        const bool banish = bots::vendorRankChanged(5, tied, 5, broke);
        check(off && on && craft && nation && same && cleared && fresh && banish, "8 vendor gate", "skip only while MEET_FIX is on and the rank held");
    }

    // 9. travel() stays the fallback wherever it moved the bot before MEET_FIX.
    {
        bots::MeetTravelFacts noLine;
        noLine.canWalk = false;
        noLine.warpsOn = false;
        const bool zone = bots::meetTravels(noLine);
        noLine.warpsOn = true;
        noLine.searchFailed = true;
        const bool warpMiss = bots::meetTravels(noLine);
        noLine.searchFailed    = false;
        noLine.pendingTimedOut = false;
        const bool pendingLine = bots::meetTravels(noLine);

        bots::MeetTravelFacts mission;
        mission.moveMissions = true;
        mission.canWalk      = true;
        mission.searchFailed = true;
        const bool missions = bots::meetTravels(mission);
        mission.searchFailed = false;
        mission.hopHeld      = true;
        const bool hop = bots::meetTravels(mission);

        bots::MeetTravelFacts pre;
        pre.canWalk = false;
        pre.hopHeld = true;
        const bool preHop = bots::meetTravels(pre);

        bots::MeetTravelFacts party;
        party.moveParty     = true;
        party.canWalk       = true;
        party.searchFailed  = true;
        const bool closed = !bots::meetTravels(party);

        bots::MeetTravelFacts ship;
        ship.shipBlock = true;
        ship.canWalk   = true;
        const bool pass = !bots::meetTravels(ship);

        check(zone && warpMiss && pendingLine && missions && hop && preHop && closed && pass, "9 travel fallback", "no zone line, warps off, missions, and a precheck hop deny still travel");
    }

    // 10. A spent path budget still grants a meet slice. The oldest ask is served, not the first bot in the list.
    {
        const bool budget = bots::meetReserve(false, true);
        const bool full   = bots::meetReserve(true, false);
        const bool open   = !bots::meetReserve(false, false);
        std::vector<bots::MeetCandidate> rows{
            { 1, 500 },
            { 2, 400 },
            { 3, 300 },
            { 4, 200 },
            { 5, 100 },
            { 9, 100 },
        };
        const auto got = bots::chooseMeetSlices(rows, 4);
        const bool oldest = got.size() == 4 && got[0] == 5 && got[1] == 9 && got[2] == 4 && got[3] == 3;
        const auto none = bots::chooseMeetSlices(rows, 0);
        const bool showed = bots::meetShown(100, 100);
        const bool idle   = !bots::meetShown(100, 200);
        const bool first  = !bots::meetShown(100, 0);
        check(budget && full && open && oldest && none.empty() && showed && idle && first, "10 meet slices", "budget-over grants; oldest asked, then lowest id");
    }

    // 11. Over the hop cap holds the deny that is already recorded. The word is failRoute's, not "closed trip".
    {
        bots::MeetFailFacts over;
        over.overCap   = true;
        over.denyUntil = true;
        over.failWhy   = "over the hop cap";
        const auto held = bots::decideMeetFail(over);
        over.failWhy = nullptr;
        const auto bare = bots::decideMeetFail(over);
        bots::MeetFailFacts missed;
        missed.failWhy = "no path";
        const auto path = bots::decideMeetFail(missed);
        missed.failWhy = "no zone line";
        const auto line = bots::decideMeetFail(missed);
        const bool ok = held.hold == bots::MeetHold::DenyUntil && reasonOf({ bots::MeetAction::Refuse, held.reason }) == "over the hop cap" &&
                        bare.hold == bots::MeetHold::DenyUntil && reasonOf({ bots::MeetAction::Refuse, bare.reason }) == "over the hop cap" &&
                        path.hold == bots::MeetHold::FreshWindow && reasonOf({ bots::MeetAction::Refuse, path.reason }) == "no path" &&
                        reasonOf({ bots::MeetAction::Refuse, line.reason }) == "no zone line";
        check(ok, "11 fail reason", "over cap keeps the deny; the route reason is not rewritten");
    }

    // 12. A search that never got a slice is the queue, not "no route".
    {
        const bool word = std::string(bots::kMeetQueueReason) == "meet waiting: search queue";
        check(word, "12 queue reason", "starved searches keep their own reason");
    }

    if (gFailed != 0)
    {
        std::cout << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << gPassed << " passed\n";
    return 0;
}
