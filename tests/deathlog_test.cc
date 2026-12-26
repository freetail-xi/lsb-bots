// CAMPSAFE (DEATH_LOG): bot_death_log.h's lines and counters.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/deathlog_test.cc -o /tmp/deathlog_test && /tmp/deathlog_test

#include "bot_death_log.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::deathlog;
constexpr std::int64_t kMin = 60'000;

void doingNames()
{
    DoingFacts f;
    check(doing(f) == "idle", "nothing known: idle");
    f.fighting = true;
    check(doing(f) == "solo", "a fight with no activity: solo");
    f.other = "gather";
    check(doing(f) == "gather", "the activity's own name");
    f.farm = true;
    check(doing(f) == "farm walk", "a farm in another zone: farm walk");
    f.farmZone = true;
    check(doing(f) == "farm", "farm");
    f.partied = true;
    check(doing(f) == "party other", "partied, no camp, not walking");
    f.heading = true;
    check(doing(f) == "party walk", "party walk");
    f.heading = false;
    f.atCamp  = true;
    check(doing(f) == "party camp", "party camp");
    f.farmParty = true;
    check(doing(f) == "farm party", "farm party");
    f.errand = true;
    check(doing(f) == "mission", "a mission wins");
}

auto nonomo() -> Death
{
    Death d;
    d.bot         = "Nonomo";
    d.level       = 26;
    d.zone        = "Gusgen_Mines";
    d.x           = 131.4f;
    d.y           = -39.6f;
    d.z           = -17.0f;
    d.doing       = "party camp";
    d.leader      = "Dask";
    d.avg         = 26;
    d.size        = 6;
    d.campYalms   = 11.7f;
    d.killer      = "Ore_Eater";
    d.killerLevel = 24;
    d.pulled      = false;
    d.mobs        = 2;
    return d;
}

void lines()
{
    auto d = nonomo();
    check(line(d) == "bots: death: Nonomo lv26 in Gusgen_Mines at 131,-40,-17, doing party camp, party of Dask (6, avg 26), 12 yalms from camp, "
                     "killed by Ore_Eater lv24 (not pulled), link unknown, monsters on it 2",
          "a death at camp");
    d.link = LinkFrom{ "Ore_Eater", 23, PulledBy::Party };
    check(line(d).find("(not pulled), probably linked from Ore_Eater lv23 (this party's pull), monsters on it 2") != std::string::npos, "the killer linked from the party's pull");
    d.link->by = PulledBy::Other;
    check(line(d).find("(another party's pull)") != std::string::npos, "from another party's");
    d.link->by = PulledBy::Nobody;
    check(line(d).find("(nobody's pull)") != std::string::npos, "from one nobody pulled");
    d.pulled = true;
    d.guess  = true;
    check(line(d).find("link") == std::string::npos, "a pulled killer: no link text");
    check(line(d).find("was fighting Ore_Eater lv24 (pulled)") != std::string::npos, "no killing blow: was fighting");
    Death solo;
    solo.bot   = "Vinard";
    solo.level = 12;
    solo.zone  = "Pashhow_Marshlands";
    solo.doing = "farm walk";
    check(line(solo) == "bots: death: Vinard lv12 in Pashhow_Marshlands at 0,0,0, doing farm walk, no party, no camp here, killer unknown, monsters on it 0",
          "alone, killer unknown");
    check(wipeTail("spot 132579", true, "beetle", false) == "; spot 132579, hot yes, killer family beetle, capped no", "wipe tail");
    check(wipeTail("", std::nullopt, "", std::nullopt) == "; no camp spot, hot n/a, killer family unknown, capped n/a", "wipe tail, nothing known");
}

void hour()
{
    Census     c;
    const auto d    = nonomo();
    Death      farm = d;
    farm.doing      = "farm";
    farm.killer.clear();
    check(!note(c, d, 50 * kMin, 10 * kMin) && c.startMs == 10 * kMin, "the first hour counts from the process start");
    note(c, d, 55 * kMin, 10 * kMin);
    note(c, farm, 56 * kMin, 10 * kMin);
    check(c.total == 3 && c.byDoing.at("party camp") == 2, "counted");
    const auto out = note(c, d, 75 * kMin, 10 * kMin);
    check(out && *out == "bots: death hour: 3 deaths in 65 min; doing party camp 2, farm 1; top killers Ore_Eater in Gusgen_Mines 2, unknown in Gusgen_Mines 1"
                          "; wipes 0, with extra monsters 0 (0, worms 0), of those a sleeper there 0, sleep cast 0, landed 0",
          "the first death after the hour writes it");
    check(c.total == 1 && c.startMs == 75 * kMin, "and opens the next");
    Census many;
    for (int i = 0; i < 7; ++i)
    {
        auto k   = d;
        k.killer = "Mob" + std::to_string(i);
        note(many, k, kMin, 0);
    }
    const auto t = text(many, 60 * kMin);
    check(t.find("Mob4 in Gusgen_Mines 1") != std::string::npos && t.find("Mob5") == std::string::npos, "five killers at most");
}

void sleeps()
{
    // Dask's party (id 1): Nonomo dies with three Ore_Eaters on the party, Zuzupiri a minute later with two of them.
    FightBook b;
    noteSleepTry(b, 1, 102, 100 * kMin);
    noteAsleep(b, 102, 100 * kMin + 5'000);
    noteAsleep(b, 102, 100 * kMin + 6'000);
    noteSleepTry(b, 1, 103, 101 * kMin);
    noteSleepTry(b, 1, 103, 101 * kMin + 10'000);
    noteSleepTry(b, 2, 900, 101 * kMin);
    noteAsleep(b, 103, 104 * kMin);
    check(b.hourTries == 4 && b.hourLanded == 1, "one landed, seen twice; one asleep long after its cast is not this cast's");
    noteFight(b, 1, 102 * kMin, 11, 35, { { 102, true }, { 101, true }, { 103, true } }, 101);
    noteFight(b, 1, 103 * kMin, 12, 0, { { 101, true }, { 102, true } }, 101);
    noteFight(b, 1, 103 * kMin, 13, 80, { { 101, true } }, 101);
    auto f = sleepFacts(b, 1, 104 * kMin, 5 * kMin);
    check(f.tries == 3 && f.landed == 1 && f.extra == 2 && f.worms == 2, "the party's own tries; the pulled one is not extra, none counted twice");
    check(sleepFacts(b, 1, 108 * kMin, 5 * kMin).extra == 1, "older deaths fall out of the window");
    check(mpAt(b, 11, 104 * kMin, 100) == 35 && mpAt(b, 14, 104 * kMin, 62) == 62, "MP at death, not after the home point");
    f.sleepers = { { "Borei", "RDM26", 35, true, 40, 81 }, { "Zeni", "BLM22", 0, false, 0, 63 } };
    check(sleepText(f) == "; could sleep: Borei RDM26 MP 35% skill 40/81, Zeni BLM22 MP 0% no scroll; sleeps cast 3, landed 1; extra monsters 2, worms 2", "sleep text");
    check(sleepText({}) == "; could sleep: nobody; sleeps cast 0, landed 0; extra monsters 0, worms 0", "nobody could");

    Census c;
    noteWipe(c, f);
    noteWipe(c, SleepFacts{ {}, 0, 0, 1, 0 });
    Census none;
    noteWipe(none, SleepFacts{ { { "Zeni", "BLM22", 90, false, 0, 63 } }, 0, 0, 1, 0 });
    check(none.wipesCrowd == 1 && none.wipesSleeper == 0, "a mage without the scroll is no sleeper");
    noteWipe(c, SleepFacts{});
    check(text(c, 0).find("; wipes 3, with extra monsters 2 (3, worms 2), of those a sleeper there 1, sleep cast 1, landed 1") != std::string::npos, "hour totals");
    check(sleepRate(b) == "; all sleeps cast 4, landed 1", "all sleeps of the hour");

    FightBook first;
    noteFight(first, 1, kMin, 11, 50, { { 7, false }, { 8, true } }, 0);
    check(sleepFacts(first, 1, kMin, kMin).worms == 1, "no pull on record: all but the first are extra");
    noteFight(first, 1, 20 * kMin, 11, 50, {}, 0);
    check(first.crowds.empty(), "dropped after 15 min");
}

} // namespace

auto main() -> int
{
    doingNames();
    lines();
    hour();
    sleeps();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
