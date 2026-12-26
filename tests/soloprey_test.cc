// SOLO_PREY_SAFE: the Buburimu solo avoid list, the refusal rule and the hourly census. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/soloprey_test.cc -o /tmp/soloprey_test && /tmp/soloprey_test

#include "bot_solo_prey.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

namespace
{

int failures = 0;

void check(const bool ok, const std::string& what)
{
    if (!ok)
    {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
}

using bots::soloprey::Census;
using bots::soloprey::familyAvoided;
using bots::soloprey::HourClock;
using bots::soloprey::kBuburimu;
using bots::soloprey::Refuse;
using bots::soloprey::refusal;

void testFamilyList()
{
    // LINKSAFE: only Bogy is left (aggro avoid); the rabbits and dhalmels are the general link rule's now.
    check(familyAvoided(kBuburimu, "Bogy", "Bogy"), "Bogy in Buburimu");
    check(familyAvoided(kBuburimu, "", "Bogy"), "script name alone");
    check(familyAvoided(kBuburimu, "bogy", ""), "packet name alone, any case");
    check(!familyAvoided(kBuburimu, "Mighty Rarab", "Mighty_Rarab"), "Mighty Rarab left the list");
    check(!familyAvoided(kBuburimu, "Bull Dhalmel", "Bull_Dhalmel"), "Bull Dhalmel left the list");
    // Not on the list: other Buburimu prey, and the same names in another zone.
    check(!familyAvoided(kBuburimu, "Goblin Mugger", "Goblin_Mugger"), "goblin stays prey");
    check(!familyAvoided(kBuburimu, "Snipper", "Snipper"), "snipper stays prey");
    check(!familyAvoided(kBuburimu, "Mighty Rarabbit", "Mighty_Rarabbit"), "no prefix match");
    check(!familyAvoided(kBuburimu, "", ""), "blank names");
    check(!familyAvoided(115, "Bogy", "Bogy"), "Bogy elsewhere stays prey");
    check(!familyAvoided(120, "Bull Dhalmel", "Bull_Dhalmel"), "Dhalmel elsewhere stays prey");
}

void testRefusal()
{
    // Switch off: the old behaviour exactly, nothing refused.
    check(refusal(false, false, false, false, kBuburimu, "Mighty Rarab", "Mighty_Rarab") == Refuse::None, "off refuses nothing");
    // On, unpartied, not ordered: the list refuses.
    check(refusal(true, false, false, false, kBuburimu, "Bogy", "Bogy") == Refuse::Family, "on refuses a listed mob");
    check(refusal(true, false, false, false, kBuburimu, "Goblin Mugger", "Goblin_Mugger") == Refuse::None, "on keeps other prey");
    // A party, an attack order and a farm that named this mob are not the solo pick.
    check(refusal(true, true, false, false, kBuburimu, "Mighty Rarab", "Mighty_Rarab") == Refuse::None, "party not refused");
    check(refusal(true, false, true, false, kBuburimu, "Mighty Rarab", "Mighty_Rarab") == Refuse::None, "order not refused");
    check(refusal(true, false, false, true, kBuburimu, "Mighty Rarab", "Mighty_Rarab") == Refuse::None, "named farm not refused");
}

void testCensus()
{
    Census census;
    check(census.line() == "bots: soloprey hour: refused 0 (window 0, rest 0, family 0, link 0), link waits 0, gave up 0, farm grants 0", "empty line");
    // One bot refusing one mob many times in an hour is one refusal.
    census.add(Refuse::Family, 1, 100);
    census.add(Refuse::Family, 1, 100);
    census.add(Refuse::Family, 1, 101);
    census.add(Refuse::Family, 2, 100);
    census.add(Refuse::Window, 3, 100);
    census.add(Refuse::Rest, 3, 102);
    census.add(Refuse::None, 4, 100);
    check(census.line() == "bots: soloprey hour: refused 5 (window 1, rest 1, family 3, link 0), link waits 0, gave up 0, farm grants 0", "counted line: " + census.line());
    census.clear();
    check(census.line() == "bots: soloprey hour: refused 0 (window 0, rest 0, family 0, link 0), link waits 0, gave up 0, farm grants 0", "cleared");
}

void testHourClock()
{
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::time_point{} + std::chrono::hours(5);
    HourClock  hour;
    check(!hour.due(t0), "first call arms the clock");
    check(!hour.due(t0 + std::chrono::minutes(59)), "not yet");
    check(hour.due(t0 + std::chrono::minutes(60)), "an hour later");
    check(!hour.due(t0 + std::chrono::minutes(61)), "re-armed");
    check(hour.due(t0 + std::chrono::minutes(120)), "next hour");
    hour.reset();
    check(!hour.due(t0 + std::chrono::minutes(200)), "reset arms again");
}

} // namespace

int main()
{
    testFamilyList();
    testRefusal();
    testCensus();
    testHourClock();
    if (failures != 0)
    {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "soloprey_test: all passed\n";
    return 0;
}
