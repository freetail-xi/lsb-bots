// CAMPDANGER (CAMP_DANGER): the pure rules in bot_camp_danger.h, checked against the 41.5.74 / 41.5.76 wipes.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/campdanger_test.cc -o /tmp/campdanger_test && /tmp/campdanger_test

#include "bot_camp_danger.h"

#include <cstdint>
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

using namespace bots;
constexpr std::int64_t kMin = 60'000;

void pullCap()
{
    // Logged long pulls that linked: Vinard Diving_Beetle 57, Huvra Grave_Bat 67, .74 Genevieve beetle 51.
    check(campdanger::pullCapRefuses(true, 57.0f, true, false), "Vinard: linking Diving_Beetle from 57 yalms refused");
    check(campdanger::pullCapRefuses(true, 67.0f, true, false), "Huvra: linking Grave_Bat from 67 yalms refused");
    check(campdanger::pullCapRefuses(true, 51.0f, true, false), "Genevieve: linking beetle from 51 yalms refused");
    // The .76 h2 opening drops at 45-93 yalms: 93 refused, 45 is inside.
    check(campdanger::pullCapRefuses(true, 93.0f, true, false), "93 yalms linking refused");
    check(!campdanger::pullCapRefuses(true, 45.0f, true, false), "45 yalms is within the cap");
    check(!campdanger::pullCapRefuses(true, 44.0f, true, true), "inside the cap: never refused");
    check(campdanger::pullCapRefuses(true, 60.0f, false, true), "non-linking family with an aggressive mob beside it at 60: refused");
    check(!campdanger::pullCapRefuses(true, 90.0f, false, false), "non-linking, no aggressive neighbour: today's reach (90)");
    check(!campdanger::pullCapRefuses(false, 90.0f, true, true), "switch off: never refused");
}

void spotMemory()
{
    campdanger::Book book;
    const std::uint32_t spot = 0x1234;
    const std::int64_t  t0   = 100 * kMin;
    auto n = campdanger::note(book, spot, 184, false, t0);
    check(!n.turnedHot && n.events == 1 && !campdanger::isHot(book, spot, t0), "one link: not hot");
    n = campdanger::note(book, spot, 184, false, t0 + 10 * kMin);
    check(n.turnedHot && n.events == 2 && campdanger::isHot(book, spot, t0 + 10 * kMin), "second link in 30 min: hot");
    check(campdanger::hotText("Lower_Delkfutts_Tower", spot, n) == "bots: camp spot Lower_Delkfutts_Tower 4660 hot (2 links/adds, 0 wipes in 30 min)",
          "hot line text");
    n = campdanger::note(book, spot, 184, false, t0 + 11 * kMin);
    check(!n.turnedHot && n.events == 3, "already hot: not said again");
    check(campdanger::isHot(book, spot, t0 + 11 * kMin + 59 * kMin), "hot for 60 min after the last event");
    check(!campdanger::isHot(book, spot, t0 + 11 * kMin + 61 * kMin), "cool after 60 min");

    // Two events more than 30 min apart: never hot.
    campdanger::Book apart;
    campdanger::note(apart, 7, 120, false, t0);
    n = campdanger::note(apart, 7, 120, false, t0 + 31 * kMin);
    check(!n.turnedHot && n.events == 1 && !campdanger::isHot(apart, 7, t0 + 31 * kMin), "links 31 min apart: rolling window, not hot");

    // One wipe (Totojiko at Lower Delkfutts Tower spot 4): hot; the spread mark of the same wipe 30 s later is one wipe.
    campdanger::Book wipe;
    n = campdanger::note(wipe, 9, 184, true, t0);
    check(n.turnedHot && n.wipes == 1 && campdanger::isHot(wipe, 9, t0), "one wipe: hot");
    n = campdanger::note(wipe, 9, 184, true, t0 + 30'000);
    check(!n.turnedHot && n.wipes == 1, "second mark of one wipe counted once");

    // Bounded: an entry with nothing for 60 min and no hot time left is pruned; spot 0 is never stored.
    campdanger::Book bound;
    campdanger::note(bound, 11, 1, false, t0);
    campdanger::note(bound, 12, 1, true, t0);
    campdanger::prune(bound, t0 + 59 * kMin);
    check(bound.size() == 2, "kept inside 60 min");
    campdanger::prune(bound, t0 + 61 * kMin);
    check(bound.empty(), "pruned after 60 min");
    campdanger::note(bound, 0, 1, true, t0);
    check(bound.empty(), "no spot id: nothing stored");

    // Fix round item 2: the pick runs after every other filter on the spots that are not hot, then on all of them.
    // Row {A, B, C}: B is current (except), C was left dry (tried), A is hot -> A (today's result), not outgrown.
    campdanger::Book pick;
    campdanger::note(pick, 1, 1, true, t0); // A = 1 hot
    const std::vector<std::uint32_t> row{ 1, 2, 3 };
    const auto pickOf = [](const std::vector<std::uint32_t>& spots) -> std::uint32_t
    {
        for (const auto s : spots)
        {
            if (s != 2 && s != 3) // B current, C tried
            {
                return s;
            }
        }
        return 0;
    };
    const auto idOf  = [](const std::uint32_t s) { return s; };
    const auto found = [](const std::uint32_t s) { return s != 0; };
    check(campdanger::pickCoolFirst(row, true, pick, t0, idOf, pickOf, found) == 1, "{B current, A hot, C tried}: A, not outgrown");
    // A cool spot left after the filters wins over a hot one.
    const auto firstOf = [](const std::vector<std::uint32_t>& spots) -> std::uint32_t { return spots.empty() ? 0 : spots.front(); };
    check(campdanger::pickCoolFirst(row, true, pick, t0, idOf, firstOf, found) == 2, "hot A skipped: B");
    check(campdanger::pickCoolFirst(row, false, pick, t0, idOf, firstOf, found) == 1, "switch off: today's pick (A)");
    std::vector<std::uint32_t> allHot{ 1 };
    check(campdanger::pickCoolFirst(allHot, true, pick, t0, idOf, firstOf, found) == 1, "every spot hot: today's pick");
}

void atCamp()
{
    // Links / adds at camp (41.5.76 h2): Vinard Diving_Beetle + a linked Diving_Beetle; Thogdun Giant_Sentry + Gigass_Bat add.
    check(campdanger::newDangerAtCamp({ 101, 102 }, { 101 }, {}) == std::vector<std::uint32_t>{ 102 }, "a link (second not pulled) counts");
    check(campdanger::newDangerAtCamp({ 201, 202 }, {}, {}).size() == 2, "an add at camp with no pull counts (Grak's Bogy, Huvra's Ambushers)");
    check(campdanger::newDangerAtCamp({ 301, 302 }, { 301, 302 }, {}).empty(), "the puller's own chain pull (second) is not one");
    check(campdanger::newDangerAtCamp({ 401 }, {}, {}).empty(), "one monster: not one");

    // Fix round item 1: pull A, link L comes -> 1 event; A dies; chain pull B with L still up -> no second event.
    std::vector<std::uint32_t> counted;
    std::vector<std::uint32_t> pulled{ 1 }; // A
    int events = 0;
    const auto look = [&](const std::vector<std::uint32_t>& atCamp)
    {
        const auto fresh = campdanger::newDangerAtCamp(atCamp, pulled, counted);
        if (!fresh.empty())
        {
            ++events;
            counted.insert(counted.end(), fresh.begin(), fresh.end());
        }
    };
    look({ 1, 50 }); // A + L
    look({ 50 });    // A died
    pulled.push_back(2);
    look({ 50, 2 }); // L + B
    check(events == 1, "link L, A dies, chain pull B: 1 event, not 2");
    look({ 50, 2, 60 }); // a new add
    check(events == 2, "a new add later is a new event");
}

void spreadWipe()
{
    check(campdanger::spreadWipeAtCamp({ true, true, false }), "2 of 3 dead near camp: the spot's wipe");
    check(campdanger::spreadWipeAtCamp({ true, false }), "half near: the spot's wipe");
    check(!campdanger::spreadWipeAtCamp({ true, false, false }), "1 of 3 near: not the spot's");
    check(!campdanger::spreadWipeAtCamp({}), "no deaths recorded: not the spot's");
}

void fighters()
{
    // Grak WAR75 with Amaine RDM18, Natsune RDM19, Popoliru WAR18, Tobwin WAR21, Zeni WHM18: "6 here, avg 28".
    const std::vector<int> grak{ 18, 19, 18, 21, 75, 18 };
    const auto             g = campdanger::fighterAvg(grak);
    check(g.capped && g.avg == 20, "Grak: (18 18 19 21 18 + 24)/6 = 20, not 28");
    // Vinard's roster (WHM75 filler Borei with RDM21 WHM19 RDM21 WAR23 WAR21 WAR19 WAR20): 75 vs 23, capped at 26.
    const auto v = campdanger::fighterAvg({ 75, 21, 19, 21, 23, 21 });
    check(v.capped && v.avg == 22, "Vinard (filler WHM75): 75 counts as 26");
    // 9 above the next: not an outlier.
    const auto close = campdanger::fighterAvg({ 30, 21, 20, 20, 20, 20 });
    check(!close.capped && close.avg == 22, "9 above the next-highest: own level");
    // Two high members: the top one is not 10+ above the next.
    const auto two = campdanger::fighterAvg({ 75, 75, 18, 18, 18, 18 });
    check(!two.capped && two.avg == 37, "two lv75s: not capped");
    check(campdanger::fighterAvg({}).avg == 0 && !campdanger::fighterAvg({ 40 }).capped, "empty / one member");
}

void censusLine()
{
    campdanger::Census c;
    campdanger::censusSwitch(c, true, 5 * kMin);
    check(!campdanger::censusDue(c, 30 * kMin), "census: not due inside the hour");
    c.capRefused.insert(1);
    c.capRefused.insert(1);
    c.hotSpots.insert(9);
    c.movesOff = 2;
    c.outliers.insert(77);
    check(campdanger::censusText(c) ==
              "bots: campdanger hour: pulls refused by the distance cap 1, hot spots 1, moves off hot spots 2, outlier-capped windows 1",
          "census text");
    check(campdanger::censusDue(c, 66 * kMin), "census: due after the hour");
    campdanger::censusReset(c, 66 * kMin);
    check(c.capRefused.empty() && c.movesOff == 0 && c.on, "census reset keeps the switch");
}

} // namespace

auto main() -> int
{
    pullCap();
    spotMemory();
    atCamp();
    spreadWipe();
    fighters();
    censusLine();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
