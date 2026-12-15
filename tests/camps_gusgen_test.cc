// Gusgen and Valkurm outpost camps. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camps_gusgen_test.cc -o /tmp/camps_gusgen_test && /tmp/camps_gusgen_test

#include "bot_camps_list.h"

#include <iostream>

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

namespace camps = bots::camps;

auto listed(const int level, const bool on, const uint16_t zone, const uint8_t lo) -> bool
{
    for (const auto& row : camps::kCamps)
    {
        if (row.zone == zone && row.lo == lo && camps::campCovers(row, level, on))
        {
            return true;
        }
    }
    return false;
}

int main()
{
    check(camps::kCamps.size() == 68, "three rows appended, old indices stay");

    int optional = 0;
    bool gusgenCapOptional = false;
    bool beachOptional     = false;
    for (const auto& row : camps::kCamps)
    {
        if (camps::optionalRow(row))
        {
            ++optional;
        }
        if (row.zone == 196 && row.lo == 80)
        {
            gusgenCapOptional = camps::optionalRow(row);
        }
        if (row.zone == 103 && row.lo == 10)
        {
            beachOptional = camps::optionalRow(row);
        }
    }
    check(optional == 3, "only the three new rows are optional");
    check(!gusgenCapOptional, "Gusgen 80-86 stays a normal levelcap row");
    check(!beachOptional, "Valkurm beach 10-18 stays a normal row");

    // Switch off: a party at 18, 24 or 30 does not see the new rows.
    check(!listed(18, false, 196, 15), "off lv 18: no Gusgen 15");
    check(!listed(18, false, 103, 18), "off lv 18: no outpost");
    check(!listed(24, false, 196, 20), "off lv 24: no Gusgen 20");
    check(!listed(24, false, 103, 18), "off lv 24: no outpost");
    check(!listed(30, false, 196, 20), "off lv 30: no Gusgen 20");
    check(!listed(30, false, 103, 18), "off lv 30: no outpost");
    check(!listed(26, false, 103, 18), "off lv 26: no outpost");
    check(listed(12, false, 103, 10), "off lv 12: the beach row is still a camp");

    // Switch on.
    check(listed(18, true, 196, 15), "on lv 18: Gusgen skeletons and mushrooms");
    check(listed(18, true, 103, 18), "on lv 18: the outpost row");
    check(!listed(24, true, 196, 15), "on lv 24: Gusgen 15-22 has ended");
    check(listed(24, true, 196, 20), "on lv 24: Gusgen 20-30");
    check(listed(24, true, 103, 18), "on lv 24: the outpost row");
    check(listed(26, true, 103, 18), "on lv 26: the outpost row");
    check(!listed(27, true, 103, 18), "on lv 27: the outpost ends at 26");
    check(!listed(30, true, 196, 15), "on lv 30: Gusgen 15-22 has ended");
    check(listed(30, true, 196, 20), "on lv 30: Gusgen 20-30");
    check(!listed(30, true, 103, 18), "on lv 30: the outpost ends at 26");
    check(!listed(12, true, 196, 15), "on lv 12: Gusgen starts at 15");
    check(!listed(12, true, 103, 18), "on lv 12: the outpost starts at 18");
    check(listed(85, true, 196, 80), "on lv 85: the old Gusgen row is still there");
    check(!listed(85, true, 196, 15), "on lv 85: the low Gusgen rows do not cover it");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
