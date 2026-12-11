// The con curve and the ranking pieces prey_window_test.cc never calls: conOfExp, firstAt, baseOver,
// preyCount, scoreIn, legacyGrow, outgrowPenalty, aggroFresh.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/prey_curve_test.cc -o /tmp/prey_curve_test && /tmp/prey_curve_test

#include "bot_prey_window.h"

#include "tests/base_exp_table.h"

#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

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

} // namespace

int main()
{
    using namespace bots;
    using namespace bots::preywin;

    // The curve is "at or above". Below Easy Prey the camp question does not use Incredibly Easy Prey.
    check(conOfExp(0) == SoloCon::TooWeak && conOfExp(59) == SoloCon::TooWeak, "0 and 59 exp: Too Weak");
    check(conOfExp(60) == SoloCon::EasyPrey && conOfExp(159) == SoloCon::EasyPrey, "60 and 159: Easy Prey");
    check(conOfExp(160) == SoloCon::DecentChallenge && conOfExp(199) == SoloCon::DecentChallenge, "160 and 199: Decent Challenge");
    check(conOfExp(200) == SoloCon::EvenMatch && conOfExp(219) == SoloCon::EvenMatch, "200 and 219: Even Match");
    check(conOfExp(220) == SoloCon::Tough && conOfExp(349) == SoloCon::Tough, "220 and 349: Tough");
    check(conOfExp(350) == SoloCon::VeryTough && conOfExp(399) == SoloCon::VeryTough, "350 and 399: Very Tough");
    check(conOfExp(400) == SoloCon::IncrediblyTough && conOfExp(5000) == SoloCon::IncrediblyTough, "400 and above: Incredibly Tough");
    check(conOf(10, 10, testexp::baseExp) == SoloCon::EvenMatch, "same level checks Even Match");

    // +0 on the base table is 200 at every column, and the row below it stays under 200, so Even Match starts
    // at the party's own level. +1 is at least 220, so Tough starts one level up. A flat 0 table has no such mob.
    {
        bool even = true;
        bool tough = true;
        bool before = true;
        for (int level = 1; level <= 99; ++level)
        {
            even  = even && firstAt(level, SoloCon::EvenMatch, testexp::baseExp) == level;
            tough = tough && firstAt(level, SoloCon::Tough, testexp::baseExp) == level + 1;
            if (level > 1)
            {
                before = before && conOf(level, level - 1, testexp::baseExp) < SoloCon::EvenMatch;
            }
        }
        check(even, "Even Match starts at the party's level, 1 through 99");
        check(tough, "Tough starts one level up, 1 through 99");
        check(before, "one level down is under Even Match");
    }
    {
        const auto none = [](int, int) { return 0; };
        check(firstAt(50, SoloCon::EvenMatch, none) == 66, "no exp in the span: one past the +15 end");
        check(firstAt(1, SoloCon::TooWeak, none) == 1, "Too Weak is every mob, including level 1");
        check(firstAt(5, SoloCon::TooWeak, testexp::baseExp) == 1, "the search starts at level - 10, floored at 1");
    }
    {
        // The first mob at the con checks as that con or tougher, and the one under it does not.
        bool edges = true;
        int  found = 0;
        for (const auto con : { SoloCon::VeryTough, SoloCon::IncrediblyTough })
        {
            for (const int level : { 1, 10, 30, 75, 99 })
            {
                const int mob   = firstAt(level, con, testexp::baseExp);
                const int floor = std::max(1, level - 10);
                // level + 16 is "not in the span". That arm must not count as a hit.
                if (mob < floor || mob > level + 15)
                {
                    edges = false;
                    continue;
                }
                ++found;
                edges = edges && conOf(level, mob, testexp::baseExp) >= con;
                if (mob > floor)
                {
                    edges = edges && conOf(level, mob - 1, testexp::baseExp) < con;
                }
            }
        }
        check(edges && found == 10, "firstAt is the lowest mob at that con");
    }

    // baseOver: the short cap and the composition cap, the tighter of the two. Neither: no cap.
    check(!baseOver(6, std::nullopt).has_value(), "a full party, no composition cap: no over");
    check(baseOver(0, std::nullopt) == 0 && baseOver(3, std::nullopt) == 0, "0 and 3 here: the average");
    check(baseOver(4, std::nullopt) == 1 && baseOver(5, std::nullopt) == 2, "4 here +1, 5 here +2");
    check(baseOver(4, 0) == 0, "a composition cap of 0 beats the short +1");
    check(baseOver(3, 5) == 0, "the short cap of 0 beats a looser composition cap");
    check(baseOver(6, 1) == 1, "no short cap: the composition cap stands alone");

    // preyCount counts families that meet the live window. Packs count only when packsOk. An empty window is 0.
    {
        Fit fit;
        fit.live    = Window{ 10, 14 };
        fit.packsOk = false;
        RowPrey row;
        row.families.push_back(Family{ "lizards", 12, 16, false, 1 });
        row.families.push_back(Family{ "bats", 8, 9, false, 1 });
        row.families.push_back(Family{ "crabs", 14, 18, false, 1 });
        row.families.push_back(Family{ "bees", 10, 12, true, 4 });
        check(preyCount(row, fit) == 2, "two families meet 10-14; the pack does not");
        fit.packsOk = true;
        check(preyCount(row, fit) == 3, "packs count when the tier allows them");
        fit.live = Window{ 14, 10 };
        row.families.push_back(Family{ "straddle", 10, 16, false, 1 });
        check(fit.live.empty() && preyCount(row, fit) == 0, "an empty live window counts nothing, even a family across it");
        fit.live = Window{ 9, 9 };
        fit.packsOk = false;
        row.families = { Family{ "edge", 9, 9, false, 1 } };
        check(preyCount(row, fit) == 1, "a family that only touches the window still counts");
        row.families = { Family{ "under", 8, 8, false, 1 } };
        check(preyCount(row, fit) == 0, "one level under the window does not");
    }

    // scoreIn: distance of the clipped family from the middle of the camp window, in the sum of the two ends.
    // 0 is centred. -1 is none. The smaller score wins. Packs are skipped when they do not count.
    {
        Fit fit;
        fit.win     = Window{ 10, 14 };
        fit.packsOk = false;
        RowPrey row;
        row.families.push_back(Family{ "high", 14, 14, false, 1 });
        row.families.push_back(Family{ "centred", 10, 14, false, 1 });
        check(scoreIn(row, fit, fit.win) == 0, "the smaller score wins when the worse family is listed first");
        row.families = { Family{ "centred", 10, 14, false, 1 }, Family{ "high", 14, 14, false, 1 } };
        check(scoreIn(row, fit, fit.win) == 0, "the smaller score wins when the worse family is listed last");
        row.families = { Family{ "high", 14, 14, false, 1 } };
        check(scoreIn(row, fit, fit.win) == 4, "a family at the top is 4 half-levels off");
        row.families = { Family{ "pack", 10, 14, true, 3 } };
        check(scoreIn(row, fit, fit.win) == -1, "a pack does not rank when packs do not count");
        fit.packsOk = true;
        check(scoreIn(row, fit, fit.win) == 0, "the same pack ranks when packs count");
        row.families.clear();
        check(scoreIn(row, fit, fit.win) == -1, "no families: -1");
        row.families.push_back(Family{ "wide", 1, 99, false, 1 });
        check(scoreIn(row, fit, Window{ 12, 12 }) == 0, "a wide family is clipped to the window it is scored in");
    }

    // Unknown prey: a middle above the level is that many levels; a middle at or under it is 100 plus the gap.
    check(legacyGrow(10, 12, 18) == 5, "middle 15, level 10: 5 above");
    check(legacyGrow(15, 12, 18) == 100, "middle on the level: 100");
    check(legacyGrow(20, 12, 18) == 105, "middle 5 under the level: 105");
    check(legacyGrow(10, 10, 11) == 100, "an odd band's middle is the low end");
    check(legacyGrow(0, 0, 0) == 100, "level 0 on a 0-0 row: 100");

    // A row the party leaves within 3 levels ranks behind one it stays in. 2 half-levels per level short.
    check(outgrowPenalty(10, 13) == 0 && outgrowPenalty(10, 100) == 0, "3 or more levels of room: no penalty");
    check(outgrowPenalty(10, 12) == 2, "2 levels of room: 2");
    check(outgrowPenalty(10, 10) == 6, "the row ends at the level: 6");
    check(outgrowPenalty(10, 9) == 8, "already past the row: 8");
    check(outgrowPenalty(0, 0) == 6, "level 0, row 0: 6");

    // An aggro refusal stays fresh for 60 s, including the last millisecond. A zero stamp is not a refusal.
    check(!aggroFresh(0, 0) && !aggroFresh(0, 1000), "no stamp: not fresh");
    check(aggroFresh(1000, 1000), "the same millisecond is fresh");
    check(aggroFresh(1000, 1000 + kAggroLatchMs), "60 s is still fresh");
    check(!aggroFresh(1000, 1000 + kAggroLatchMs + 1), "60 s and 1 ms is not");
    check(aggroFresh(5000, 1000), "a clock behind the stamp is still inside the window");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
