// QUEST_TRUSTS: a trust walk arms only inside the hop-cap budget, and route failures
// are not talks. g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/trustfar_test.cc -o /tmp/trustfar_test && /tmp/trustfar_test

#include "bot_trust_walk.h"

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

namespace tw = bots::trustwalk;

auto main() -> int
{
    const float cap = static_cast<float>(tw::kBudgetMin) * 60.0f;

    check(tw::trustArmFromPrice(true, tw::priceOverSec(31.0f * 60.0f, cap)) == tw::Arm::TooFar, "31 min does not arm");
    check(tw::trustArmFromPrice(true, tw::priceOverSec(cap, cap)) == tw::Arm::Walk, "30 min arms");
    check(tw::trustArmFromPrice(true, tw::priceOverSec(0.0f, cap)) == tw::Arm::Walk, "already in the registrar zone arms");
    check(tw::trustArmFromPrice(true, tw::priceOverSec(1801.0f, 1800.0f)) == tw::Arm::TooFar, "one second over the cap does not arm");
    check(tw::priceMinutes(1801.0f) == 30, "one second over the cap logs 30 min");
    check(tw::priceMinutes(0.0f) == 0, "the same zone is 0 min");
    check(tw::trustArmFromPrice(false, true) == tw::Arm::Skip, "no price yet does not arm and does not log");

    check(tw::trustMayFill(-1, false), "the first price is asked even far from home");
    check(tw::trustMayFill(9 * 60, true), "near the nation the price is asked even inside 10 minutes");
    check(!tw::trustMayFill(9 * 60, false), "nine minutes far away is not asked again");
    check(tw::trustMayFill(tw::kPriceGapSec, true), "at 10 minutes, near the nation, the price is asked again");
    check(!tw::trustMayFill(tw::kPriceGapSec, false), "at 10 minutes, still far, the price is not asked");
    check(!tw::trustMayFill(30 * 60, false), "a later check far from home does not ask");

    check(tw::nearNation(2, 241), "Windurst Woods is home");
    check(tw::nearNation(2, 116), "East Sarutabaruta is beside Windurst");
    check(!tw::nearNation(2, 140), "Ghelsba is not beside Windurst");
    check(tw::nearNation(0, 140), "Ghelsba is beside San d'Oria");
    check(tw::nearNation(0, 230), "Southern San d'Oria is home");
    check(!tw::nearNation(0, 245), "Lower Jeuno is not beside San d'Oria");
    check(tw::nearNation(1, 236), "Port Bastok is home");
    check(tw::nearNation(1, 172), "zone 172 counts as near Bastok");
    check(!tw::nearNation(3, 230), "an unknown nation is not near");

    check(tw::trustLogTooFar(0xFFFF, 140), "the first too-far line is logged");
    check(!tw::trustLogTooFar(140, 140), "the same zone does not log the price again");
    check(tw::trustLogTooFar(140, 115), "a different zone logs its own price");

    check(tw::trustStuck(8, 0) == tw::Stuck::Grant, "eight talks grant");
    check(tw::trustStuck(7, 0) == tw::Stuck::None, "seven talks keep walking");
    check(tw::trustStuck(0, 1) == tw::Stuck::None, "one route failure is not a talk");
    check(tw::trustStuck(0, 2) == tw::Stuck::None, "two route failures keep walking");
    check(tw::trustStuck(0, 3) == tw::Stuck::RouteGiveUp, "three route failures give up");
    check(tw::trustStuck(0, 8) == tw::Stuck::RouteGiveUp, "eight route failures do not grant");
    check(tw::trustStuck(8, 3) == tw::Stuck::RouteGiveUp, "route failures win over the talk grant");
    check(tw::trustStuck(7, 2) == tw::Stuck::None, "seven talks and two route failures keep walking");

    check(!tw::questExpired(29, 29), "under 30 min never expires");
    check(!tw::questExpired(35, 5), "past 30 min, a zone entered 5 min ago keeps walking");
    check(tw::questExpired(35, 15), "past 30 min, 15 min in one zone gives up");
    check(tw::questExpired(60, 0), "60 min gives up even while moving");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
