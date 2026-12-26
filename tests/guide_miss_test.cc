// GUIDE_MISS_SHARED: Survival Guide misses counted per bot (bot_travel_plan.h GuideMisses).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/guide_miss_test.cc -o /tmp/guide_miss_test && /tmp/guide_miss_test

#include "bot_travel_plan.h"

#include <iostream>
#include <string>

namespace
{
int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    (ok ? gPassed : gFailed) += 1;
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using bots::travelplan::GuideMiss;
using bots::travelplan::GuideMisses;
using bots::travelplan::kGuideMissBots;
using bots::travelplan::kGuideMissMs;

constexpr std::uint16_t kKonschtat = 108;
constexpr std::uint16_t kOther     = 109;
constexpr std::int64_t  kMin       = 60 * 1000;
} // namespace

int main()
{
    check(kGuideMissBots == 3 && kGuideMissMs == 10 * kMin, "three bots inside ten minutes");

    // One miss leaves the guide open for the others.
    {
        GuideMisses rows;
        const std::int64_t t0 = 1000;
        check(!rows.skips(kKonschtat, 1, t0), "no miss: nobody skips");
        check(rows.note(kKonschtat, 1, t0) == GuideMiss::Counted, "first miss is counted");
        check(!rows.closed(kKonschtat, t0), "one miss does not close the guide");
        check(rows.skips(kKonschtat, 1, t0 + kMin), "the bot that missed skips it");
        check(!rows.skips(kKonschtat, 2, t0 + kMin), "another bot still tries it");
        check(!rows.skips(kOther, 1, t0 + kMin), "another zone's guide is not touched");
        check(rows.note(kKonschtat, 1, t0 + kMin) == GuideMiss::Known, "the same bot's second miss is not counted again");
        check(rows.fresh(kKonschtat, t0 + kMin) == 1, "one fresh miss");
        check(!rows.skips(kKonschtat, 1, t0 + kGuideMissMs), "the bot's own skip ends with the window");
        check(rows.fresh(kKonschtat, t0 + kGuideMissMs) == 0, "no fresh miss after the window");
    }

    // Two bots are not enough.
    {
        GuideMisses rows;
        check(rows.note(kKonschtat, 1, 0) == GuideMiss::Counted, "bot 1 counted");
        check(rows.note(kKonschtat, 2, kMin) == GuideMiss::Counted, "bot 2 counted");
        check(!rows.closed(kKonschtat, 2 * kMin), "two misses leave it open");
        check(!rows.skips(kKonschtat, 3, 2 * kMin), "a third bot still tries it");
    }

    // Three different bots inside the window close it, and it reopens after the window.
    {
        GuideMisses rows;
        const std::int64_t t0 = 5 * kMin;
        check(rows.note(kKonschtat, 1, t0) == GuideMiss::Counted, "miss 1");
        check(rows.note(kKonschtat, 2, t0 + 2 * kMin) == GuideMiss::Counted, "miss 2");
        check(rows.note(kKonschtat, 3, t0 + 4 * kMin) == GuideMiss::Closed, "miss 3 closes the guide");
        const auto closedAt = t0 + 4 * kMin;
        check(rows.closed(kKonschtat, closedAt), "closed at once");
        check(rows.skips(kKonschtat, 9, closedAt + kMin), "a bot that never missed skips a closed guide");
        check(rows.note(kKonschtat, 9, closedAt + kMin) == GuideMiss::Known, "a miss while closed is not counted");
        check(rows.closed(kKonschtat, closedAt + kGuideMissMs - 1), "still closed just inside the window");
        check(!rows.closed(kKonschtat, closedAt + kGuideMissMs), "reopens after the window");
        check(!rows.skips(kKonschtat, 9, closedAt + kGuideMissMs), "others try it again");
        check(!rows.skips(kKonschtat, 3, closedAt + kGuideMissMs), "the third bot tries it again too");
        check(!rows.closed(kOther, closedAt), "the other zone never closed");
        // After reopening the count starts over: one new miss does not close it.
        check(rows.note(kKonschtat, 4, closedAt + kGuideMissMs) == GuideMiss::Counted, "a miss after reopening is the first again");
        check(!rows.closed(kKonschtat, closedAt + kGuideMissMs + kMin), "and does not close it");
    }

    // Three misses that do not fit one window never close it.
    {
        GuideMisses rows;
        check(rows.note(kKonschtat, 1, 0) == GuideMiss::Counted, "spread miss 1");
        check(rows.note(kKonschtat, 2, 6 * kMin) == GuideMiss::Counted, "spread miss 2");
        check(rows.note(kKonschtat, 3, 11 * kMin) == GuideMiss::Counted, "spread miss 3 (the first is older than the window)");
        check(!rows.closed(kKonschtat, 11 * kMin), "spread misses leave it open");
        check(rows.note(kKonschtat, 4, 12 * kMin) == GuideMiss::Closed, "a third miss inside the window closes it");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
