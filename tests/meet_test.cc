// Party-meet and no-vendor decisions. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/meet_test.cc -o /tmp/meet_test && /tmp/meet_test

#include "bot_meet.h"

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

    if (gFailed != 0)
    {
        std::cout << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << gPassed << " passed\n";
    return 0;
}
