// JOBQUEST_NOPATH_FIX: g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/job_nopath_test.cc -o <file> && <file>
#include "bot_job_nopath.h"

#include <cstdint>
#include <cstdio>

namespace
{
int failed = 0;
int passed = 0;

void check(const bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++passed : ++failed;
}

constexpr std::int64_t kSec = 1000;
constexpr std::int64_t kMin = 60 * kSec;
constexpr std::int64_t kHour = 60 * kMin;
} // namespace

int main()
{
    using namespace bots::jobnopath;

    // Yseult: SAM "forge accept" is job fact 1000 + its row; any fixed number stands for it here.
    constexpr std::uint32_t yseult = 21001;
    constexpr std::uint16_t forge  = 1180;
    constexpr std::uint8_t  sam    = 12;

    {
        Book book;
        check(stopWaitMs(book, yseult, forge) == 30 * kSec, "1st no-path stop: 30 s (as before)");
        check(stopWaitMs(book, yseult, forge) == 5 * kMin, "2nd: 5 min");
        check(stopWaitMs(book, yseult, forge) == 20 * kMin, "3rd: 20 min");
        check(stopWaitMs(book, yseult, forge) == 1 * kHour, "4th: 1 h");
        check(stopWaitMs(book, yseult, forge) == 6 * kHour, "5th: 6 h");
        check(stopWaitMs(book, yseult, forge) == 6 * kHour, "6th and on: 6 h stays");

        // Evidence rate: 118 stops an hour at 30 s. On the ladder the first 24 h hold 5 + (24 h - 1 h 25.5 min) / 6 h stops.
        Book day;
        std::int64_t t     = 0;
        int          stops = 0;
        while (t < 24 * kHour)
        {
            t += stopWaitMs(day, yseult, forge);
            ++stops;
        }
        check(stops <= 9, "a day of no-path stops on one step: at most 9 tries, not ~2800");

        // Another bot and another step have their own ladders.
        check(stopWaitMs(book, 21002, forge) == 30 * kSec, "another bot starts at 30 s");
        check(stopWaitMs(book, yseult, 1181) == 30 * kSec, "another step of the same bot starts at 30 s");
        check(stopWaitMs(book, yseult, forge) == 6 * kHour, "the first step keeps its rung");

        // Success (the step's zone was reached) resets that step only.
        succeeded(book, yseult, forge);
        check(stopWaitMs(book, yseult, forge) == 30 * kSec, "after success: 30 s again");
        check(stopWaitMs(book, yseult, 1181) == 5 * kMin, "the other step is untouched by that success");
        succeeded(book, 99999, forge);
        check(book.bots.count(99999) == 0, "success for a bot with no row adds no row");

        // Logout resets the ladder.
        forget(book, yseult);
        check(stopWaitMs(book, yseult, 1181) == 30 * kSec, "after logout: 30 s again");
        forget(book, 21002);
        check(book.bots.count(21002) == 0, "logout with no park drops the whole row");
    }

    {
        // Bounded: a bot walking many steps keeps kSlots of them.
        Book book;
        for (std::uint16_t s = 0; s < 50; ++s)
        {
            stopWaitMs(book, yseult, s);
        }
        check(book.bots.size() == 1 && book.bots[yseult].slots.size() == kSlots, "fifty steps: one row, four slots");
        check(stopWaitMs(book, yseult, 49) == 5 * kMin, "the newest step is still remembered");
    }

    {
        // The park.
        check(missingFrom("needs kazham airship pass") == "kazham airship pass", "missing pass read from the route reason");
        check(missingFrom("needs boarding permit") == "boarding permit", "boarding permit");
        check(missingFrom("no path").empty(), "plain no path parks nothing");
        check(missingFrom("needs ").empty(), "an empty need parks nothing");
        check(missingFrom("").empty(), "no reason parks nothing");

        Book               book;
        const std::int64_t now = 1000 * kHour;
        check(parkedUntilMs(book, yseult, sam, now) == 0, "not parked before any stop");
        check(park(book, yseult, sam, "kazham airship pass", now), "first park is new (logged once)");
        check(!park(book, yseult, sam, "kazham airship pass", now + 30 * kSec), "a second stop inside 6 h does not log again");
        check(parkedUntilMs(book, yseult, sam, now + 30 * kSec) == now + 6 * kHour, "the second stop does not move the clock");
        check(parkedUntilMs(book, yseult, sam, now + 6 * kHour - 1) == now + 6 * kHour, "parked until 6 h");
        check(parkedUntilMs(book, yseult, sam, now + 6 * kHour) == 0, "free at 6 h");
        check(parkedUntilMs(book, yseult, 13, now) == 0, "another unlock (NIN) is not parked");
        check(parkedUntilMs(book, 21002, sam, now) == 0, "another bot is not parked");
        check(!park(book, yseult, 0, "kazham airship pass", now), "job 0 (the licence walk) parks nothing");
        check(!park(book, yseult, sam, "", now), "no missing thing parks nothing");
        check(park(book, yseult, sam, "kazham airship pass", now + 6 * kHour), "after 6 h a new stop parks again (one line)");

        // Logout keeps the park but resets the ladder.
        stopWaitMs(book, yseult, forge);
        forget(book, yseult);
        check(parkedUntilMs(book, yseult, sam, now + 7 * kHour) == now + 12 * kHour, "logout keeps the 6 h park");
        check(stopWaitMs(book, yseult, forge) == 30 * kSec, "logout reset the ladder of a parked bot");
    }

    {
        // FAMCAP item 2: Yajhi at Morjean, "crest accepted" expects 65; the first talk plays the default 601.
        check(defaultGreetingRetalk(kNorthernSandoria, kMorjean, 601, 65, 0), "Morjean 601 for cs 65: re-talk");
        check(defaultGreetingRetalk(kNorthernSandoria, kMorjean, 601, 62, 0), "Morjean 601 for cs 62 (egg): re-talk");
        check(!defaultGreetingRetalk(kNorthernSandoria, kMorjean, 601, 65, 1), "a second 601 on the same step: stop as before");
        check(!defaultGreetingRetalk(kNorthernSandoria, kMorjean, 600, 65, 0), "another cutscene: as before");
        check(!defaultGreetingRetalk(kNorthernSandoria, 17723420, 601, 65, 0), "another NPC: as before");
        check(!defaultGreetingRetalk(230, kMorjean, 601, 65, 0), "another zone: as before");
        check(!defaultGreetingRetalk(kNorthernSandoria, kMorjean, 601, 601, 0), "a step that expects 601: as before");

        check(cutsceneStop("cutscene 601 unknown"), "cutscene stop read");
        check(cutsceneStop("cutscene 7 unknown"), "cutscene stop, one digit");
        check(!cutsceneStop("no path"), "no path is not a cutscene stop");
        check(!cutsceneStop("cutscene unknown"), "no number: not a cutscene stop");
        check(!cutsceneStop("cutscene 60x unknown"), "not a number: not a cutscene stop");

        // The ladder: 30 s, 5 min, 20 min, ... on its own key, which reaching the step's zone does not reset.
        constexpr std::uint32_t yajhi = 21077;
        constexpr std::uint16_t crest = 1210;
        Book                    book;
        check(cutsceneKey(crest) != crest && cutsceneKey(crest) != kNoStep, "cutscene key differs from the step");
        check(stopWaitMs(book, yajhi, cutsceneKey(crest)) == 30 * kSec, "1st cutscene stop: 30 s (as before)");
        succeeded(book, yajhi, crest);
        check(stopWaitMs(book, yajhi, cutsceneKey(crest)) == 5 * kMin, "2nd after reaching the zone: 5 min");
        check(stopWaitMs(book, yajhi, cutsceneKey(crest)) == 20 * kMin, "3rd: 20 min");
        check(stopWaitMs(book, yajhi, crest) == 30 * kSec, "a no-path stop of the same step keeps its own ladder");
        forget(book, yajhi);
        check(stopWaitMs(book, yajhi, cutsceneKey(crest)) == 30 * kSec, "logout resets the cutscene ladder");
    }

    {
        // TURNIN2: the licence walk's stops. Its runner reads only its own hold; every other unlock reads jobNext.
        constexpr std::uint32_t goldeth = 21100;
        constexpr std::uint16_t feed    = 1001;
        Book                    book;
        std::int64_t            now        = 0;
        std::int64_t            jobNext    = 0;
        std::int64_t            hold       = 0;
        std::int64_t            worst      = 0;
        int                     tries      = 0;
        for (; now < 24 * kHour; now += kSec)
        {
            if (now < hold)
            {
                continue;
            }
            ++tries;
            const auto w = stopWaits(book, goldeth, feed, true, "", 30 * kSec);
            jobNext      = std::max(jobNext, now + w.jobMs);
            hold         = std::max(hold, now + w.licenceMs);
            worst        = std::max(worst, jobNext - now);
        }
        check(worst == 30 * kSec, "a day of licence stops never holds the job unlocks past the 30 s gap");
        check(tries <= 9, "the failing licence walk itself slows down: at most 9 tries a day");
        check(jobNext < hold, "the ladder is on the licence hold");
        const auto job = stopWaits(book, goldeth, forge, false, "", 30 * kSec);
        check(job.jobMs == 30 * kSec && job.licenceMs == 0, "a job unlock's own stop starts its own ladder on jobNext");
        check(stopWaits(book, goldeth, forge, false, "", 30 * kSec).jobMs == 5 * kMin, "and climbs there");
    }

    {
        // TURNIN2: under 100 gil for the ferry is an hour, a pass or permit 6 h.
        Book               book;
        const std::int64_t now = 1000 * kHour;
        check(park(book, yseult, 16, "ferry ticket", now), "ferry ticket parks");
        check(parkedUntilMs(book, yseult, 16, now) == now + kHour, "for 1 h");
        check(park(book, yseult, 16, "boarding permit", now + kHour), "boarding permit parks");
        check(parkedUntilMs(book, yseult, 16, now + kHour) == now + 7 * kHour, "for 6 h");
        std::int64_t longest = 0;
        for (int i = 0; i < 8; ++i)
        {
            longest = std::max(longest, stopWaits(book, yseult, forge, false, "ferry ticket", 30 * kSec).jobMs);
        }
        check(longest == kHour, "the ladder does not outlast the ferry hour");
        check(stopWaits(book, yseult, forge, false, "", 30 * kSec).jobMs == 6 * kHour, "a plain no path still reaches 6 h");
    }

    std::printf("%d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
