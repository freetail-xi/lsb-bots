// Floor index, home city, the solo override, and the route checks plan() uses. presence_test.cc calls plan().
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/presence_helpers_test.cc -o /tmp/presence_helpers_test && /tmp/presence_helpers_test

#include "bot_presence.h"

#include <iostream>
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
    using namespace bots::presence;

    check(floorIndex(100) == 0 && floorIndex(126) == static_cast<int>(kFloors.size()) - 1, "West Ronfaure is first, Qufim is last");
    check(floorIndex(0) == -1 && floorIndex(230) == -1 && floorIndex(9999) == -1, "0, a city and an unknown zone are not floors");

    check(homeCity(0) == 230 && homeCity(1) == 235 && homeCity(2) == 241, "San d'Oria, Bastok, Windurst");
    check(homeCity(3) == 245 && homeCity(255) == 245 && homeCity(0) != homeCity(1), "any other nation homes in Lower Jeuno");

    // A lua line changes the solo floor only. A zone that is not in the table is ignored. Party floors stay.
    {
        auto floors = floorTable();
        const auto valkurmParty = floors[static_cast<std::size_t>(floorIndex(103))].party;
        const auto dunesSolo    = floors[static_cast<std::size_t>(floorIndex(103))].solo;
        applySoloOverride(floors, "");
        applySoloOverride(floors, "nope");
        applySoloOverride(floors, "103=");
        applySoloOverride(floors, "99999=4");
        check(floors[static_cast<std::size_t>(floorIndex(103))].solo == dunesSolo, "empty, junk and an unknown zone leave the table");
        applySoloOverride(floors, " 103=9, 104=1 ");
        check(floors[static_cast<std::size_t>(floorIndex(103))].solo == 9, "Valkurm solo becomes 9");
        check(floors[static_cast<std::size_t>(floorIndex(103))].party == valkurmParty, "the party floor is not a lua line's to change");
        check(floors[static_cast<std::size_t>(floorIndex(104))].solo == 1, "Jugner solo becomes 1");
        applySoloOverride(floors, "103=999");
        check(floors[static_cast<std::size_t>(floorIndex(103))].solo == 255, "a solo count past 255 clamps");
        applySoloOverride(floors, "103=0");
        check(floors[static_cast<std::size_t>(floorIndex(103))].solo == 0, "solo 0 is a real override");
        applySoloOverride(floors, "103 =9");
        check(floors[static_cast<std::size_t>(floorIndex(103))].solo == 0, "a space before = is not a pair");
    }

    {
        PlanIn in;
        const auto missing = findHave(in, 103);
        check(!missing.second && missing.first.zone == 103 && missing.first.solo == 0 && !missing.first.remote, "a zone the caller did not count is unknown");
        const ZoneHave rows[] = { ZoneHave{ 103, 2, 1, false, false, false }, ZoneHave{ 104, 0, 0, true, false, false } };
        in.have  = rows;
        in.haveN = 2;
        const auto dunes = findHave(in, 103);
        check(dunes.second && dunes.first.solo == 2 && dunes.first.parties == 1, "a listed zone is known");
        check(!findHave(in, 126).second, "a floor the case does not list stays unknown");
    }

    {
        BotFact bot;
        bot.id   = 7;
        bot.zone = 230;
        PlanIn in;
        const RouteFact routes[] = { RouteFact{ 7, 104, 40, true }, RouteFact{ 8, 104, 3, false } };
        in.routes  = routes;
        in.routeN  = 2;
        const auto quoted = quoteRoute(in, bot, 104);
        check(quoted.first == 40 && quoted.second, "a quoted route wins, including a closed one");
        const auto here = quoteRoute(in, bot, 230);
        check(here.first == 0 && !here.second, "already in the zone: 0 minutes, open");
        const auto walked = quoteRoute(in, bot, 100);
        check(walked.first == 6 && !walked.second, "Southern San d'Oria to West Ronfaure is the 6 minute line");
        bot.zone = 0;
        const auto none = quoteRoute(in, bot, 100);
        check(none.first < 0 && !none.second, "zone 0 has no road");
    }

    // 30 minutes offers a walk of 24 and withholds 25. 0 and a negative hop are 1 minute, which offers 0.
    check(hopOffer(30) == 24 && hopOffer(1) == 0 && hopOffer(0) == 0 && hopOffer(-5) == 0, "the last fifth of the hop is not offered");
    check(routeUsable(0, false, 30) && routeUsable(24, false, 30) && !routeUsable(25, false, 30), "0 and 24 minutes go, 25 does not");
    check(!routeUsable(0, true, 30) && !routeUsable(-1, false, 30), "closed, or no road, is not a send");
    check(routeUsable(0, false, 0) && !routeUsable(1, false, 0), "a hop of 0 offers only a bot already there");

    {
        Floor shared = kFloors[static_cast<std::size_t>(floorIndex(103))];
        Floor sand   = kFloors[static_cast<std::size_t>(floorIndex(100))];
        BotFact bot;
        bot.nation = 0;
        check(sameNation(shared, bot), "a shared floor takes San d'Oria");
        bot.nation = 1;
        check(sameNation(shared, bot), "a shared floor takes Bastok");
        bot.nation = 2;
        check(sameNation(shared, bot), "a shared floor takes Windurst");
        bot.nation = 0;
        check(sameNation(sand, bot), "West Ronfaure takes San d'Oria");
        bot.nation = 1;
        check(!sameNation(sand, bot), "West Ronfaure does not take Bastok");
        Floor none;
        none.nation = 0;
        bot.nation  = 0;
        check(sameNation(none, bot), "nation 0 matches a San d'Oria floor");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
