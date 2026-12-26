// PARTY_CAMP_WALK_FIX (bot_camp_walk.h, bot_camp_reach.h, bot_idle_party.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/campwalk_test.cc -o /tmp/campwalk_test && /tmp/campwalk_test

#include "bot_camp_reach.h"
#include "bot_camp_walk.h"
#include "bot_idle_party.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;

void check(const bool ok, const char* name)
{
    gFailed += ok ? 0 : 1;
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots;

// A camp row as pickTableCampPass meets it: its built spots (true: free), and whether anything keeps it out of the pick
// before its spots are asked (a row at its party limit).
struct Row
{
    std::string       name{};
    campwalk::FarKey  key{};
    std::vector<bool> spots{};
    bool              capped{};
};

struct Got
{
    std::string name{};
    bool        spot{}; // false: the live-mob fallback
};

// One pass, with the picker's own steps: spot pick, leavesOutFull, the live-mob fallback, pickAt.
auto pass(const std::vector<Row>& rows, const bool farPick, const bool skipFull, const std::size_t dice) -> std::optional<Got>
{
    struct Cand
    {
        Got              got{};
        campwalk::FarKey key{};
    };
    std::vector<Cand> cands;
    for (const auto& row : rows)
    {
        if (row.capped)
        {
            continue;
        }
        const bool spot = std::ranges::find(row.spots, true) != row.spots.end();
        if (campwalk::leavesOutFull(skipFull, !row.spots.empty(), spot))
        {
            continue;
        }
        cands.push_back(Cand{ Got{ row.name, spot }, row.key });
    }
    if (cands.empty())
    {
        return std::nullopt;
    }
    return cands[campwalk::pickAt(cands, farPick, [](const Cand& c) { return c.key; }, [&] { return dice; })].got;
}

// pickTableCamp: the wiki rows, then the fallback rows, both inside freeFirst.
auto pick(const std::vector<Row>& wiki, const std::vector<Row>& fallback, const bool farPick, const std::size_t dice = 1) -> std::optional<Got>
{
    return campwalk::freeFirst(true, // the switch, walk limit on or off
                               [&](const bool skipFull)
                               {
                                   auto got = pass(wiki, farPick, skipFull, dice);
                                   return got ? got : pass(fallback, farPick, skipFull, dice);
                               });
}

auto name(const std::optional<Got>& got) -> std::string
{
    return got ? got->name + (got->spot ? "" : " (mobs)") : "none";
}

} // namespace

int main()
{
    // 1. The walk estimate.
    check(campreach::fitsHeadOut(2, true) && !campreach::fitsHeadOut(3, true) && campreach::fitsHeadOut(-1, true), "on: a 2-line camp fits, a 3-line one does not");
    check(campreach::walkEstimateMs(2, true) == 24LL * 60 * 1000, "on: 2 lines are 24 min");
    check(!campreach::fitsHeadOut(2) && campreach::walkEstimateMs(2) == 30LL * 60 * 1000, "off: 2 lines are 30 min and do not fit");
    check(campreach::townCoolKeeps(2, true) && !campreach::townCoolKeeps(3, true) && !campreach::townCoolKeeps(2), "the town hold uses the same estimate");

    // 2. The limit-off rank.
    check(!campwalk::limitOff(true, true, true, true) && !campwalk::limitOff(false, false, true, false), "a limit that cut nothing, or is still on: not limit-off");
    check(campwalk::limitOff(false, true, true, false) && campwalk::limitOff(true, false, false, true), "the walk limit or the reach test given up: limit-off");
    {
        const Row far{ "far", { 0, 7, 0, 0 }, { true } };
        const Row near{ "near", { 0, 2, 5, 40 }, { false, true } };
        check(name(pick({ far, near }, {}, true)) == "near", "2 hops beats 7 at equal prey tier, whatever the parties, the score and the dice");
        const Row poor{ "poor", { 1, 1, 0, 0 }, { true } };
        check(name(pick({ poor, far }, {}, true)) == "far", "a better prey tier still comes first");
        const Row quiet{ "quiet", { 0, 2, 1, 90 }, { true } };
        check(name(pick({ near, quiet }, {}, true, 0)) == "quiet" && name(pick({ near, quiet }, {}, true, 1)) == "near", "equal hops: fewer parties first, random top two");
        const Row lost{ "lost", { 0, -1, 0, 0 }, { true } };
        check(name(pick({ lost, far }, {}, true)) == "far", "no known road comes last");

        // C1: the nearest camp's spots are all taken.
        Row full   = near;
        full.spots = { false, false };
        check(name(pick({ full, far }, {}, true)) == "far", "a full nearest camp is passed over for a free one further away");
        check(name(pick({ full }, { far }, true)) == "far", "also when the free one is only a fallback row");
        Row farFull   = far;
        farFull.spots = { false };
        check(name(pick({ full, farFull }, {}, true)) == "near (mobs)", "every row full: the old fallback, nearest first");
        const Row open{ "open", { 0, 3, 0, 0 }, {} };
        check(name(pick({ full, open }, {}, true)) == "open (mobs)", "a row that never had built spots is not full");
        Row capped    = near;
        capped.capped = true;
        check(name(pick({ capped, far }, {}, true)) == "far", "a nearest row at its party limit is passed over");
        check(name(pick({ capped, farFull }, {}, true)) == "far (mobs)" && name(pick({ capped }, {}, true)) == "none", "and the full-row fallback never brings it back");

        // C2: the limit is on.
        const Row one{ "one line", { 0, 1, 1, 50 }, { true } };
        const Row two{ "two lines", { 0, 2, 1, 0 }, { true } };
        check(name(pick({ two, one }, {}, false)) == "one line", "limit on: the nearer camp at equal tier and parties, whatever the score and the dice");
        Row twoQuiet         = two;
        twoQuiet.key.parties = 0;
        check(name(pick({ one, twoQuiet }, {}, false)) == "two lines", "limit on: fewer parties still come before distance");
        Row oneFull   = one;
        oneFull.spots = { false, false };
        check(name(pick({ oneFull, two }, {}, false)) == "two lines", "limit on: equal parties, every spot of the nearer camp claimed: the free one");
        check(name(pick({ oneFull }, { two }, false)) == "two lines", "limit on: also when the free one is only a fallback row");
        Row twoFull   = two;
        twoFull.spots = { false };
        check(name(pick({ twoFull, oneFull }, {}, false)) == "one line (mobs)", "limit on: every row full: still somewhere to go, nearest first");
    }

    // 3. The idle line and the census.
    {
        idleparty::Facts f;
        f.heading  = true;
        f.members  = 6;
        f.here     = 5;
        f.away     = "Bob";
        f.awayZone = 110;
        check(idleparty::classify(f).reason == "no camp yet (heading out / walking)", "off: the old text");
        f.splitWalk = true;
        f.hopsLeft  = 3;
        check(idleparty::classify(f).reason == "on the way, party split over zones (3 hops left)" && idleparty::classify(f).category == "on the way, party split",
              "on, with a camp to go to: on the way, with the hops left");
        f.hopsLeft = 1;
        check(idleparty::classify(f).reason == "on the way, party split over zones (1 hop left)", "one hop");
        f.hopsLeft = -1;
        check(idleparty::classify(f).reason == "on the way, party split over zones (hops unknown)", "no known road");
        f.away.clear();
        check(idleparty::classify(f).reason == "on the way to camp", "the whole party in one zone: unchanged");
        idleparty::Facts none;
        none.recruiting = true;
        none.away       = "Bob";
        check(idleparty::classify(none).category == "no camp yet", "no target: still no camp yet");

        constexpr std::int64_t minute = 60'000;
        check(idleparty::censusMs(0, 50 * minute) == minute && idleparty::censusMs(10 * minute, 50 * minute) == minute, "the first line and a gap count one minute");
        check(idleparty::censusMs(49 * minute, 50 * minute + 5'000) == 65'000, "otherwise the time since the last line");
        check(idleparty::countsText(idleparty::wholeMinutes({ { "a", 90'000 }, { "b", 10 * minute } })) == "b 10, a 2", "whole minutes, largest first");
    }

    // 4. The pick and arrival lines.
    check(campwalk::pickText(3, true, "Pashhow Marshlands", 1, "fresh") == "3 hops, limit off, runner-up Pashhow Marshlands 1 hop (fresh)", "pick text");
    check(campwalk::pickText(-1, false, "", -1, "stored") == "hops unknown, limit on, runner-up none (stored)", "pick text, no runner-up");
    {
        constexpr std::int64_t minute = 60'000;
        constexpr std::int64_t keep   = 45 * minute;
        campwalk::TripBook     book;
        campwalk::Trip         trip;
        book.start(1, 196, 110, 3, false, 0, keep);
        book.start(1, 196, 109, 2, true, 26 * minute, keep);
        check(book.arrive(1, 196, 40 * minute, keep, trip) && campwalk::arriveText(trip, 40 * minute) == "after 40 min, 3 hops, 1 chained walks" && trip.from == 110,
              "a chained walk counts from its first head-out");
        check(!book.arrive(1, 196, 40 * minute, keep, trip), "one arrival line per walk");
        book.start(1, 196, 110, 3, false, 0, keep);
        book.start(1, 109, 110, 1, false, 5 * minute, keep);
        check(!book.arrive(1, 196, 6 * minute, keep, trip), "another camp picked: the old walk is gone");
        book.start(1, 109, 110, 1, false, 0, keep);
        check(!book.arrive(1, 109, 46 * minute, keep, trip), "a dropped walk is not an arrival later");
    }
    std::cout << (gFailed == 0 ? "ALL PASS\n" : "FAILED\n");
    return gFailed == 0 ? 0 : 1;
}
