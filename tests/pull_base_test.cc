// pullLevelsBase, the short-cap window before the healer cap and the release bound. pull_cap_test.cc calls pullLevels.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/pull_base_test.cc -o /tmp/pull_base_test && /tmp/pull_base_test

#include "bot_pull_cap.h"

#include <iostream>
#include <optional>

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
    using bots::pullcap::pullLevels;
    using bots::pullcap::pullLevelsBase;

    // With no healer top, no release and no con top, pullLevels is the base window.
    {
        const auto base = pullLevelsBase(13, 6, 11, true, 4, 10, false, false);
        const auto full = pullLevels(13, 6, 11, true, 4, 10, false, false);
        check(full.level == base.level && full.toughest == base.toughest && full.uncapped == base.uncapped, "pullLevels matches the base with no later cap");
        check(full.shortCapped == base.shortCapped && full.isShort == base.isShort && full.beforeHealer == base.toughest, "the short flags match, and beforeHealer is the base top");
    }

    // The switch off: the camp band (average + 5), measured from the highest member, and present does not cap it.
    {
        const auto off = pullLevelsBase(13, 6, 11, false, 2, 10, false, false);
        check(off.level == 13 && off.toughest == 3 && off.uncapped == 3 && !off.isShort && !off.shortCapped, "switch off: min(size gap 5, band 16 - 13)");
        const auto under = pullLevelsBase(20, 6, 12, false, 6, 12, false, false);
        check(under.level == 12 && under.toughest == 5, "a member above the band: measure from the average, or the weak side is empty");
    }

    // 3 here, average 10, highest 12, party of 4. The cap is the present average. The uncapped top remembers the
    // pre-cap window so a mob inside it counts as skipped.
    {
        const auto low = pullLevelsBase(12, 4, 12, true, 3, 10, false, false);
        check(low.level == 10 && low.toughest == 0 && low.shortCapped && low.isShort, "3 here: pulls the present average");
        check(low.uncapped == 5 && !low.lowHealerShort, "the skip window is the pre-cap top, and this is not the low-healer notch");
    }

    // 4 here is +1. The notch (one dry step) makes it +2, and never past +3.
    {
        const auto four = pullLevelsBase(12, 4, 12, true, 4, 10, false, false);
        check(four.level == 10 && four.toughest == 1 && four.shortCapped, "4 here: present average + 1");
        const auto notch = pullLevelsBase(12, 4, 12, true, 4, 10, true, false);
        check(notch.toughest == 2 && notch.level == 10, "the notch adds one level");
        const auto five = pullLevelsBase(12, 6, 12, true, 5, 10, false, false);
        const auto fiveNotch = pullLevelsBase(12, 6, 12, true, 5, 10, true, false);
        check(five.toughest == 2 && fiveNotch.toughest == 3, "5 here is +2, and the notch stops at +3");
    }

    // A low healer with a melee tank makes 4 here the average too. 3 here was already the average.
    {
        const auto low = pullLevelsBase(12, 4, 12, true, 4, 10, false, false, std::nullopt, true, true);
        check(low.toughest == 0 && low.lowHealerShort && low.shortCapped, "4 here with only a low healer: the average");
        const auto three = pullLevelsBase(12, 4, 12, true, 3, 10, false, false, std::nullopt, true, true);
        check(three.toughest == 0 && !three.lowHealerShort, "3 here was already the average, so the low-healer flag stays off");
    }

    // A lifted short cap is the pre-R19 window: the size gap under the band, from the highest member, not the present average.
    {
        const auto lifted = pullLevelsBase(12, 4, 12, true, 3, 10, false, true);
        check(lifted.isShort && !lifted.shortCapped && lifted.level == 12 && lifted.toughest == 3 && lifted.uncapped == 3, "lifted: the size gap, not the short cap");
    }

    // No present average: the short cap does not move the measuring level.
    {
        const auto none = pullLevelsBase(10, 3, 10, true, 3, 0, false, false);
        check(!none.isShort && !none.shortCapped && none.level == 10 && none.toughest == 3, "present average 0: not a short party");
    }

    // Present 0 is still "3 or fewer" once an average exists: the cap is that average.
    {
        const auto zero = pullLevelsBase(10, 1, 10, true, 0, 5, false, false);
        check(zero.isShort && zero.shortCapped && zero.level == 5 && zero.toughest == 0, "nobody here, average 5: pull level 5");
    }

    // A con top replaces the band. With the raise, the size gap does not limit. Without it, the band still does.
    {
        const auto raised = pullLevelsBase(12, 6, 12, true, 6, 12, false, false, 30, true);
        check(!raised.isShort && raised.level == 12 && raised.toughest == 18 && raised.uncapped == 18, "con raise: the ceiling is the con top");
        const auto held = pullLevelsBase(12, 6, 12, true, 6, 12, false, false, 30, false);
        check(held.toughest == 5 && held.level == 12, "con top without the raise: still the band of +5");
        const auto below = pullLevelsBase(15, 6, 12, true, 6, 12, false, false, 10, true);
        check(below.level == 12 && below.toughest == 10 - 12, "a con top under the average: measure from the average");
    }

    // A party of 0 uses the smallest size gap.
    {
        const auto empty = pullLevelsBase(10, 0, 10, false, 0, 0, false, false);
        check(empty.level == 10 && empty.toughest == 2, "size 0, switch off: the gap of 2");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
