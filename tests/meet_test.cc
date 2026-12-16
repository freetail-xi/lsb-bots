// Party-meet and no-vendor decisions. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/meet_test.cc -o /tmp/meet_test && /tmp/meet_test
//
// Each MEET-R2 case notes what 293e5c8 did. Those cases fail on that logic.

#include "bot_meet.h"

#include <cstdint>
#include <iostream>
#include <map>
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

auto whyOf(const char* why) -> std::string
{
    return why != nullptr ? why : "";
}

// Visit the walk every `every` seconds from `from` to `to` (inclusive) with no progress.
// True if the clock said travel() at any visit before `to`; `last` gets the answer at `to`.
auto waitNoHop(bots::MeetHopClock& clock, const std::int64_t from, const std::int64_t to, const std::int64_t every, bool& last) -> bool
{
    bool early = false;
    for (std::int64_t t = from; t <= to; t += every)
    {
        const bool due = bots::meetNoHopDue(clock, t, false);
        if (t < to && due)
        {
            early = true;
        }
        last = due;
    }
    return early;
}

int main()
{
    // 1. A failed MOVE_PARTY walk keeps 225ec8d's three tries. 293e5c8 refused the meet on the
    //    first failure under MEET_FIX (refuseFailed, because meetTravels was false for MOVE_PARTY).
    //    The third failure travel()s under MEET_FIX and parks with it off. A hop deny holds either way.
    {
        const bool one   = bots::decideMeetFail(true, false, 1) == bots::MeetFail::Retry;
        const bool two   = bots::decideMeetFail(true, false, 2) == bots::MeetFail::Retry;
        const bool three = bots::decideMeetFail(true, false, 3) == bots::MeetFail::Travel;
        const bool off1  = bots::decideMeetFail(false, false, 1) == bots::MeetFail::Retry;
        const bool off3  = bots::decideMeetFail(false, false, 3) == bots::MeetFail::Park;
        const bool deny  = bots::decideMeetFail(true, true, 1) == bots::MeetFail::HoldDeny &&
                          bots::decideMeetFail(false, true, 0) == bots::MeetFail::HoldDeny;
        check(one && two && three && off1 && off3 && deny, "1 fail count", "retry, retry, then travel (on) or park (off); a hop deny holds");
    }

    // 2. A search that has no hop yet is never refused on a clock. 293e5c8 refused it at 180s
    //    ("no route", or "meet waiting: search queue" while still queued). Now it waits, and
    //    travel()s once ten minutes pass with no hop.
    {
        bots::MeetHopClock clock;
        bool       at180 = true;
        const bool early180 = waitNoHop(clock, 1'000, 1'000 + 180, 1, at180);
        bool       at599 = true;
        const bool early599 = waitNoHop(clock, 1'181, 1'000 + bots::kMeetNoHopSec - 1, 1, at599);
        const bool at600    = bots::meetNoHopDue(clock, 1'000 + bots::kMeetNoHopSec, false);
        check(!early180 && !at180 && !early599 && !at599 && at600, "2 no short wait", "no refusal at 180s; travel() at 600s with no hop");
    }

    // 3. A bot that thinks every other tick (AWAY_THINK_EVERY=2, about 0.8s) keeps its wait.
    //    293e5c8 dropped its queue row between thinks, re-joined it as new every think, and
    //    refused the meet at 180s. Now visits a second or two apart are one wait.
    {
        bots::MeetHopClock clock;
        bool       at300 = true;
        const bool early = waitNoHop(clock, 5'000, 5'300, 2, at300);
        bool       at600 = false;
        waitNoHop(clock, 5'302, 5'000 + bots::kMeetNoHopSec, 2, at600);
        check(!early && !at300 && at600, "3 slow thinker", "visits two seconds apart: no refusal, travel() at 600s");
    }

    // 4. A re-search mid-walk is timed from the last hop, and never refused. 293e5c8 cleared
    //    sawHop on a new search generation and refused at 180s after a ferry landing.
    {
        bots::MeetHopClock clock;
        bool       last = false;
        waitNoHop(clock, 1'000, 1'100, 1, last);
        for (std::int64_t t = 1'101; t <= 1'500; ++t)
        {
            (void)bots::meetNoHopDue(clock, t, true); // hops in hand, walking
        }
        bool       at180 = true;
        const bool early = waitNoHop(clock, 1'501, 1'500 + 180, 1, at180);
        bool       before = true;
        waitNoHop(clock, 1'681, 1'500 + bots::kMeetNoHopSec - 1, 1, before);
        const bool due = bots::meetNoHopDue(clock, 1'500 + bots::kMeetNoHopSec, false);
        check(!early && !at180 && !before && due, "4 mid-walk search", "the clock restarts on every hop; a re-search waits, then travel()s");
    }

    // 5. A voyage clears the hop list. The caller passes it as progress, so a long ride never travels.
    {
        bots::MeetHopClock clock;
        bool any = false;
        for (std::int64_t t = 1; t <= 3 * bots::kMeetNoHopSec; ++t)
        {
            any = any || bots::meetNoHopDue(clock, t, true);
        }
        check(!any, "5 voyage", "deck wait is progress");
    }

    // 6. A fight, a shop trip, or a slow think between two visits does not restart the wait.
    //    a2a7dc7 restarted it after a 60 s gap, so a bot visited every 90 s never travelled
    //    (sync41.4: 48 travels from 424 waiting bots in an hour). The clock is wall time since
    //    the assignment, and a bot visited every 90 s travels at ten minutes.
    {
        bots::MeetHopClock clock;
        bots::meetClockStart(clock, 1'000);
        bool       before = true;
        bool       early  = false;
        for (std::int64_t t = 1'090; t < 1'000 + bots::kMeetNoHopSec; t += 90)
        {
            const bool due = bots::meetNoHopDue(clock, t, false);
            early          = early || due;
            before         = due;
        }
        // 1'090 + 6 * 90 = 1'630 is the first visit at or past ten minutes.
        const bool due = bots::meetNoHopDue(clock, 1'630, false);
        // A full gap away (a fight) and back is still the same wait.
        bots::MeetHopClock gap;
        bots::meetClockStart(gap, 2'000);
        (void)bots::meetNoHopDue(gap, 2'010, false);
        const bool afterGap = bots::meetNoHopDue(gap, 2'000 + bots::kMeetNoHopSec, false);
        check(!early && !before && due && afterGap, "6 gap", "visits 90 s apart: travel() at the first visit past 600 s; a gap does not restart");
    }

    // 6b. The clock runs from the assignment, not from the first visit. A bot whose first visit is
    //     already ten minutes after the assignment (a shop trip owned it) travels on that visit.
    {
        bots::MeetHopClock clock;
        bots::meetClockStart(clock, 5'000);
        const bool late = bots::meetNoHopDue(clock, 5'000 + bots::kMeetNoHopSec, false);
        bots::MeetHopClock fresh; // no start (the row a2a7dc7 left at {}): the first visit starts it
        const bool first = !bots::meetNoHopDue(fresh, 9'000, false) && bots::meetNoHopDue(fresh, 9'000 + bots::kMeetNoHopSec, false);
        check(late && first, "6b assignment", "the wait counts from the assignment");
    }

    // 6c. Three minutes with the reason "search queue" travels. Visits 90 s apart still count.
    //     Another reason, or walking, stops the count; a new queue wait starts again.
    {
        bots::MeetHopClock clock;
        bots::meetClockStart(clock, 1'000);
        const bool q0   = !bots::meetQueueDue(clock, 1'000, true);
        const bool q90  = !bots::meetQueueDue(clock, 1'090, true);
        const bool q179 = !bots::meetQueueDue(clock, 1'179, true);
        const bool q180 = bots::meetQueueDue(clock, 1'000 + bots::kMeetQueueSec, true);

        bots::MeetHopClock served;
        (void)bots::meetQueueDue(served, 1'000, true);
        const bool left  = !bots::meetQueueDue(served, 1'100, false); // got a slot: "route search"
        const bool again = !bots::meetQueueDue(served, 1'200, true) && !bots::meetQueueDue(served, 1'379, true) &&
                           bots::meetQueueDue(served, 1'380, true);
        // The queue clock does not move the no-hop clock.
        bots::MeetHopClock both;
        bots::meetClockStart(both, 1'000);
        (void)bots::meetQueueDue(both, 1'000, true);
        (void)bots::meetQueueDue(both, 1'100, false);
        const bool noHopKept = bots::meetNoHopDue(both, 1'000 + bots::kMeetNoHopSec, false);
        check(q0 && q90 && q179 && q180 && left && again && noHopKept, "6c search queue", "three minutes in the queue travel()s; leaving the queue resets only that count");
    }

    // 7. The waiting line says why. 293e5c8 reused "meet waiting: search queue" as a refusal reason;
    //    nothing refuses on it now, and the reasons are the wait itself.
    {
        const bool queue  = whyOf(bots::meetWaitWhy(false, false, false, true, false)) == "search queue";
        const bool search = whyOf(bots::meetWaitWhy(false, false, false, true, true)) == "route search";
        const bool hold   = whyOf(bots::meetWaitWhy(false, false, true, false, false)) == "closed hold";
        const bool walk   = bots::meetWaitWhy(true, false, false, true, true) == nullptr;
        const bool deck   = bots::meetWaitWhy(false, true, false, false, false) == nullptr;
        const bool none   = bots::meetWaitWhy(false, false, false, false, false) == nullptr;
        check(queue && search && hold && walk && deck && none, "7 wait reason", "search queue / route search / closed hold; nothing while walking");
    }

    // 8. The first "no vendor" is not backed off. The next ask inside 6 hours is. The same
    //    item is asked again once that window has passed.
    {
        const auto now   = static_cast<std::int64_t>(1'000'000);
        const bool first = !bots::vendorBackedOff(0, now);
        const bool held  = bots::vendorBackedOff(now, now + bots::kNoVendorBackoffSec - 1);
        const bool again = !bots::vendorBackedOff(now, now + bots::kNoVendorBackoffSec);
        const bool skew  = !bots::vendorBackedOff(now + 10, now);
        check(first && held && again && skew, "8 no vendor", "6h backoff, then the want may be asked");
    }

    // 9. MEET_FIX off does not skip the vendor scan. A rank change clears a skip that was on.
    {
        const auto now     = static_cast<std::int64_t>(1'000'000);
        const bool noted   = bots::vendorBackedOff(now, now + 10);
        const bool off     = !bots::vendorSkipOn(false, false, noted);
        const bool on      = bots::vendorSkipOn(true, false, noted);
        const bool craft   = bots::vendorRankChanged(3, 1, 4, 1);
        const bool nation  = bots::vendorRankChanged(3, 1, 3, 2);
        const bool same    = !bots::vendorRankChanged(3, 1, 3, 1);
        const bool cleared = !bots::vendorSkipOn(true, true, noted);
        const bool fresh   = !bots::vendorSkipOn(true, false, false);
        // Three-way tie, every place reads as third. After the break one nation stays third and Banish is back on another shelf.
        const auto tied   = bots::nationRankWord(3, 3, 3);
        const auto broke  = bots::nationRankWord(1, 2, 3);
        const bool banish = bots::vendorRankChanged(5, tied, 5, broke);
        check(off && on && craft && nation && same && cleared && fresh && banish, "9 vendor gate", "skip only while MEET_FIX is on and the rank held");
    }

    // 10. Over the cap, the oldest notes go, not the whole table. 293e5c8 cleared every row
    //     (the one just written too), so every bot logged "no vendor" again at once.
    {
        constexpr std::size_t cap = 4096;
        const std::int64_t    now = 1'000'000;
        std::map<std::uint64_t, std::int64_t> rows;
        for (std::uint64_t k = 0; k < cap; ++k)
        {
            rows[k + 1] = now - 5'000 + static_cast<std::int64_t>(k); // all inside 6 hours, key 1 oldest
        }
        rows[99'999] = now; // the note just written
        bots::trimVendorRows(rows, cap, now);
        const bool size   = rows.size() == cap;
        const bool newest = rows.contains(99'999);
        const bool oldest = !rows.contains(1);
        const bool kept   = rows.contains(2) && rows.contains(cap);

        // An expired row goes before any live one.
        std::map<std::uint64_t, std::int64_t> mixed;
        for (std::uint64_t k = 0; k < cap; ++k)
        {
            mixed[k + 1] = now - 100 + static_cast<std::int64_t>(k % 50);
        }
        mixed[7] = now - bots::kNoVendorBackoffSec - 5; // expired
        mixed[99'999] = now;
        bots::trimVendorRows(mixed, cap, now);
        const bool expired = mixed.size() == cap && !mixed.contains(7) && mixed.contains(99'999);

        std::map<std::uint64_t, std::int64_t> under{ { 1, now } };
        bots::trimVendorRows(under, cap, now);
        check(size && newest && oldest && kept && expired && under.size() == 1, "10 vendor cap", "evict the oldest down to the cap; keep the newest");
    }

    // A fight returns before meetWatch. Fight time does not count. The wait before it does,
    // and the quiet minute after a five-minute fight still reaches ten.
    {
        bots::MeetHopClock clock;
        bots::meetClockStart(clock, 1'000);
        const bool early = !bots::meetNoHopDue(clock, 1'000 + 9 * 60, false);
        bots::meetHopHold(clock, 1'000 + 9 * 60);
        bots::meetHopHold(clock, 1'000 + 14 * 60);
        const bool held  = !bots::meetNoHopDue(clock, 1'000 + 14 * 60, false);
        const bool later = bots::meetNoHopDue(clock, 1'000 + 15 * 60, false);
        bots::MeetHopClock idle;
        bots::meetHopHold(idle, 1'000);
        const bool stopped = idle.since == 0 && idle.queued == 0 && idle.held == 0;

        bots::MeetHopClock queue;
        bots::meetClockStart(queue, 1'000);
        const bool started = !bots::meetQueueDue(queue, 1'000, true);
        bots::meetHopHold(queue, 1'000 + 2 * 60);
        bots::meetHopHold(queue, 1'000 + 4 * 60);
        const bool queued = !bots::meetQueueDue(queue, 1'000 + 4 * 60, true);
        check(early && held && later && stopped && started && queued, "11 fight holds the clock", "fight time is paused; the queue wait is too");
    }

    if (gFailed != 0)
    {
        std::cout << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << gPassed << " passed\n";
    return 0;
}
