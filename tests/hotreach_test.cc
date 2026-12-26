// HOTREACH (CAMP_HOT_WIDER): section 6 of bot_camp_danger.h, checked against the 41.5.97 h2 and h3 Gusgen Mines wipes.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/hotreach_test.cc -o /tmp/hotreach_test && /tmp/hotreach_test

#include "bot_camp_danger.h"
#include "bot_party_deaths.h"

#include <cmath>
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
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::campdanger;
constexpr std::int64_t  kMin    = 60'000;
constexpr std::int64_t  kHour   = 60 * kMin;
constexpr std::uint16_t kGusgen = 196;

constexpr auto at(const int h, const int m, const int s = 0) -> std::int64_t
{
    return 1000 * kHour + h * kHour + m * kMin + s * 1000;
}

// The dead, from the death log. The Pull camps are not in it: solved from the logged yalms of each death.
const std::vector<Ground> kEdwinDead{ { -2, -40, -25 }, { -5, -40, -29 }, { -5, -40, -29 }, { -4, -40, -26 }, { -5, -40, -27 } };
const std::vector<Ground> kKelricDead{ { 8, -42, -54 }, { 19, -40, -54 }, { 15, -40, -52 }, { 19, -40, -56 }, { 15, -40, -52 } };
const std::vector<Ground> kSasabeDead{ { 9, -40, -59 }, { 8, -40, -57 }, { 9, -40, -59 }, { 12, -40, -61 } };
constexpr Ground          kEdwinCamp{ 31.5f, -40, -19 };
constexpr Ground          kKelricCamp{ 11, -40, -46 };
constexpr Ground          kSasabeCamp{ 4, -40, -61 };
constexpr Ground          kKroeiAim{ -20, -40, -7 };     // "Kroei camps at Gusgen Mines -20,-7"
constexpr Ground          kCesaireSpot{ 20, -40, 74 };   // spot 4: deaths 5 yalms from camp at 18,69 and 20,74

auto cellOf(const Ground& g) -> std::uint32_t
{
    return cellId(kGusgen, g.x, g.y, g.z);
}

// A wipe as noteCampDanger books it with the switch on.
auto wipe(Book& book, Wipes& wipes, const std::uint32_t party, const char* who, const Ground& camp, const std::vector<Ground>& dead, const std::int64_t when) -> bool
{
    noteWipe(book, cellOf(camp), kGusgen, when);
    return noteWideWipe(wipes, kGusgen, Wipe{ when, party, cellOf(camp), who, wipeGround(dead, camp) }).fresh;
}

// 1. Slow wipes.
void slowWipes()
{
    const auto marks = [](const std::vector<float>& yalms, const float limit)
    {
        std::vector<bool> near;
        for (const float y : yalms)
        {
            near.push_back(y <= limit);
        }
        return spreadWipeAtCamp(near);
    };
    const std::vector<float> edwin{ 34, 38, 39, 36, 37 };
    const std::vector<float> cesaire{ 5, 46, 47, 46 };
    check(!marks(edwin, kSpreadNearYalms) && !marks(cesaire, kSpreadNearYalms), "30 yalms: neither slow wipe marked its camp (as it was)");
    check(marks(edwin, kSpreadNearWideYalms) && marks(cesaire, kSpreadNearWideYalms), "50 yalms: both do");
    check(!marks({ 5, 80, 90, 70 }, kSpreadNearWideYalms), "dead far down the road: still not the camp's wipe");
    bool fits = true;
    for (const auto& d : kEdwinDead)
    {
        const float away = flatAway(d, kEdwinCamp);
        fits             = fits && away > 33.0f && away < 40.0f;
    }
    check(fits, "Edwin's solved camp agrees with the logged 34-39 yalms");
    // The deaths' places come from the death book.
    bots::partydeath::Book deaths;
    bots::partydeath::noteDeath(deaths, 1, 10, kGusgen, 4, 6, at(14, 25));
    check(!deaths.deaths.back().pos.has_value(), "a death has no place until the switch sets it");
}

// 2. Neighbours.
void neighbours()
{
    Book  book;
    Wipes wipes;
    check(wipe(book, wipes, 1, "Kelric", kKelricCamp, kKelricDead, at(15, 5, 58)), "Kelric's wipe is new");
    const auto then = at(15, 7);
    const Ground curaine{ 14, -40, -72 }; // one of Curaine's lost four, 20 yalms from Kelric's dead
    check(!cellHot(book, kGusgen, curaine.x, curaine.y, curaine.z, then), "by cells alone the south end of the room was cool");
    check(cellHot(book, kGusgen, kSasabeCamp.x, kSasabeCamp.y, kSasabeCamp.z, then), "Sasabe's camp was hot by the cell's 6-yalm edge, but the party stood there already");
    check(pointHotUntil(book, wipes, kGusgen, curaine, then).has_value(), "now the south end is hot too");
    check(pointHotUntil(book, wipes, kGusgen, kSasabeCamp, then) == at(16, 5, 58), "now hot from Kelric's wipe, 60 min");
    check(!pointHotUntil(book, wipes, kGusgen, { 4, -20, -61 }, then) && !pointHotUntil(book, wipes, kGusgen, { 4, -60, -61 }, then), "the floors above and below are not");
    check(!pointHotUntil(book, wipes, kGusgen, kCesaireSpot, then), "nor the camp in the next room");
    check(!pointHotUntil(book, wipes, 195, kSasabeCamp, then), "nor another zone");
    check(!pointHotUntil(book, wipes, kGusgen, kSasabeCamp, at(16, 6)), "cool after 60 min");

    // Sasabe 2:48 later: a second wipe, not the same one again.
    check(wipe(book, wipes, 2, "Sasabe", kSasabeCamp, kSasabeDead, at(15, 8, 46)), "another party within 3 min: a second wipe");
    const auto again = noteWideWipe(wipes, kGusgen, Wipe{ at(15, 8, 47), 2, cellOf(kSasabeCamp), "Sasabe", { kSasabeDead.front() } });
    check(!again.fresh && !again.grew, "the same party again: the same wipe");
    check(pointHotUntil(book, wipes, kGusgen, kKelricCamp, at(15, 9)) == at(21, 8, 46), "two within reach in 8 h: 6 h, for both camps");
    check(pointHotUntil(book, wipes, kGusgen, { 14, -40, -72 }, at(15, 10)).has_value(), "where Curaine's lost four: hot");
    const auto* last = lastWipeNear(wipes, kGusgen, 0, kKelricCamp);
    check(last != nullptr && wipeText(*last, at(15, 22, 6)) == "Sasabe's wipe 13 min ago", "the line names the wipe");
    check(lastWipeNear(wipes, kGusgen, 0, kCesaireSpot) == nullptr, "no wipe near the next room");

    // Built spots.
    Wipes      one;
    Book       spots;
    const Wipe w{ at(15, 5, 58), 1, 12846115, "Kelric", wipeGround(kKelricDead, kKelricCamp) };
    noteWideWipe(one, kGusgen, w);
    check(noteNear(spots, w, kGusgen, 501, kSasabeCamp) && isWipeHot(spots, 501, then) && isBoundHot(spots, 501, then), "a built spot in reach is hot");
    check(!noteNear(spots, w, kGusgen, 502, kCesaireSpot) && !isWipeHot(spots, 502, then), "one in the next room is not");
    check(noteNear(spots, w, kGusgen, 12846115, { 175, -60, -103 }), "the spot it was booked to is, wherever the dead lay");
    noteWipe(spots, 501, kGusgen, at(15, 5, 59));
    check(wipeHotUntil(spots[501]) == at(16, 5, 58), "in its own log and near it: one wipe");
    noteNear(spots, Wipe{ at(15, 8, 46), 2, 0, "Sasabe", kSasabeDead }, kGusgen, 501, kSasabeCamp);
    check(wipeHotUntil(spots[501]) == at(21, 8, 46), "a second one near it: 6 h");
    prune(spots, at(20, 0));
    check(isWipeHot(spots, 501, at(20, 0)), "the hourly prune keeps it");
    dropWider(spots, one);
    check(one.empty() && wipeHotUntil(spots[501]) == at(16, 5, 59), "switch off: only its own wipe is left");
    pruneWipes(wipes, at(15, 8, 46) + kWipeLogMs + kMin);
    check(wipes.empty(), "places are dropped after 14 h");

    // Places.
    check(wipeGround(kKelricDead, kKelricCamp).size() == 2, "dead beside each other are one place");
    check(wipeGround({ { 200, -40, 100 } }, kKelricCamp).empty(), "dead on the way back mark nothing");
    // Another floor: 15 yalms off flat, 20 up. It counts neither for the camp nor for the floor it lies on.
    const Ground upstairs{ 20, -20, -34 };
    check(!diedNearCamp(upstairs, kKelricCamp) && wipeGround({ upstairs }, kKelricCamp).empty(), "dead on another floor mark nothing");
    check(diedNearCamp({ 11, -50, -46 }, kKelricCamp) && !diedNearCamp({ 11, -51, -46 }, kKelricCamp), "10 yalms up or down is the same floor");
    check(diedNearCamp({ 11, -40, 4 }, kKelricCamp) && !diedNearCamp({ 11, -40, 5 }, kKelricCamp), "50 yalms flat, not 51");

    // Half a wipe first, the rest later: the spots near the rest are marked too, and none twice.
    Wipes      half;
    Book       later;
    const auto place = [&](const Ground& g) { return noteWideWipe(half, kGusgen, Wipe{ at(15, 5, 58), 1, 0, "Kelric", { g } }); };
    const auto one1  = place({ -20, -40, -54 });
    noteNear(later, one1.wipe, kGusgen, 601, { -50, -40, -54 });
    check(one1.fresh && !noteNear(later, one1.wipe, kGusgen, 602, { 45, -40, -54 }), "the first place does not reach the second spot");
    const auto two = place({ 19, -40, -54 });
    check(!two.fresh && two.grew && noteNear(later, two.wipe, kGusgen, 602, { 45, -40, -54 }), "the wipe grew: the second spot is marked");
    check(!noteNear(later, two.wipe, kGusgen, 601, { -50, -40, -54 }) && wipeHotUntil(later[601]) == at(16, 5, 58), "the first one not twice: still 60 min");
    const auto same = place({ 19, -40, -54 });
    check(!same.fresh && !same.grew, "read again every minute: nothing new");
}

// 3. Kroei's party, and asking again.
void onTheWay()
{
    // As it was: the camp it walked to was not in a hot cell, so no rule and no line spoke of it.
    Book book;
    noteWipe(book, cellOf(kKelricCamp), kGusgen, at(15, 5, 58));
    check(!cellHot(book, kGusgen, kKroeiAim.x, kKroeiAim.y, kKroeiAim.z, at(15, 8, 4)) && cellOf(kKroeiAim) != cellOf(kKelricCamp), "Kroei's -20,-7: not hot by the cells");
    Wipes wipes;
    wipe(book, wipes, 1, "Kelric", kKelricCamp, kKelricDead, at(15, 5, 58));
    check(!pointHotUntil(book, wipes, kGusgen, kKroeiAim, at(15, 8, 4)), "nor within 40 yalms of Kelric's dead alone");
    // With 1 the slow wipe of 14:25:55 counts, and it alone closes the room to all of them.
    Book  slow;
    Wipes edwin;
    wipe(slow, edwin, 3, "Edwin", kEdwinCamp, kEdwinDead, at(14, 25, 55));
    const auto now = at(15, 8, 4);
    check(pointHotUntil(slow, edwin, kGusgen, kKroeiAim, now).has_value() && pointHotUntil(slow, edwin, kGusgen, kKelricCamp, now).has_value() &&
              pointHotUntil(slow, edwin, kGusgen, kSasabeCamp, now).has_value(),
          "Edwin's dead close Kroei's, Kelric's and Sasabe's camps until 15:25:55");

    const auto     key   = cellOf(kKroeiAim);
    const auto     until = pointHotUntil(slow, edwin, kGusgen, kKroeiAim, now);
    const HotAsked never{};
    check(hotStep(never, key, false, std::nullopt, false, true) == HotStep::None, "a cool camp: nothing asked");
    check(hotStep(never, key, false, until, false, false) == HotStep::Ask, "walking to a hot one: asks, rested or not");
    check(hotStep(never, key, false, until, true, true) == HotStep::Wait, "not in a fight");
    const HotAsked walked{ key, false, *until };
    check(hotStep(walked, key, false, until, false, true) == HotStep::None, "once");
    check(hotStep(walked, key, true, until, false, true) == HotStep::Ask, "and once when it stands there");
    check(hotStep(walked, key, true, until, false, false) == HotStep::Wait && hotStep(walked, key, true, until, true, true) == HotStep::Wait, "at camp: after the fight and the rest");
    const HotAsked stood{ key, true, *until };
    check(hotStep(stood, key, true, until, false, true) == HotStep::None && hotStep(stood, key, true, *until + 2000, false, true) == HotStep::None, "not again for the same wipe");
    check(hotStep(stood, key, true, *until + 40 * kMin, false, true) == HotStep::Ask, "a newer wipe there: asks again");
    check(hotStep(stood, cellOf(kSasabeCamp), true, until, false, true) == HotStep::Ask, "another hot camp: asks");
}

// A row whose built spots are taken or wiped, and its two live clusters (R1).
void clusters()
{
    Book  book;
    Wipes wipes;
    wipe(book, wipes, 3, "Edwin", kEdwinCamp, kEdwinDead, at(14, 25, 55));
    const auto                now = at(15, 7, 16);
    const std::vector<Ground> both{ kKroeiAim, { -110, -40, 90 } }; // the denser one first
    const auto pick = [&](const std::vector<Ground>& live, const HotFall heat)
    {
        return coolestCluster(heat,
                              [&](const HotFall fall) -> std::optional<Ground>
                              {
                                  for (const auto& g : live)
                                  {
                                      if (fall == HotFall::Any || !pointHotUntil(book, wipes, kGusgen, g, now))
                                      {
                                          return g;
                                      }
                                  }
                                  return std::nullopt;
                              });
    };
    for (const auto heat : { HotFall::CoolOnly, HotFall::NotWiped, HotFall::Any })
    {
        const auto got = pick(both, heat);
        check(got && got->x == -110.0f, "Kroei's -20,-7 is not picked while the other cluster is free");
    }
    check(!pick({ kKroeiAim }, HotFall::NotWiped), "only the wiped ground left: not before the last pass");
    check(pick({ kKroeiAim }, HotFall::Any).has_value(), "the last pass takes it, never no camp");
}

// A camped party's move that waits.
void leaving()
{
    check(leaveStep(true, true, false, true) == LeaveStep::Go, "calm and rested: goes");
    check(leaveStep(true, true, true, true) == LeaveStep::Wait, "a mob on somebody or the puller out: waits");
    check(leaveStep(true, true, false, false) == LeaveStep::Wait, "a fight while it waited: rests first");
    check(leaveStep(false, true, false, true) == LeaveStep::Cancel && leaveStep(false, true, true, false) == LeaveStep::Cancel, "too late: off");
    check(leaveStep(true, false, false, true) == LeaveStep::Cancel, "the lead passed on: off");

    // Looked at again as it begins: Qufim 27-29 and Delkfutt 26-26 as targets.
    check(leaveStillGood(true, true, true, 27, 27, 29) && leaveStillGood(true, true, true, 26, 26, 26), "still free, cool, allowed, in its levels: goes");
    check(!leaveStillGood(false, true, true, 27, 27, 29) && !leaveStillGood(true, false, true, 27, 27, 29), "taken, or hot by now: stays");
    check(!leaveStillGood(true, true, false, 27, 27, 29), "a real player there, the limit full, or a guard: stays");
    check(!leaveStillGood(true, true, true, 27, 26, 26) && !leaveStillGood(true, true, true, 26, 27, 29), "the party's level left the row: stays");
    check(leaveStillGood(true, true, true, 40, 0, 0), "a camp with no table row has no level band");

    check(sameParty({ 1, 2, 3 }, { 1, 3, 9 }, 1) && sameParty({ 1 }, { 1, 7 }, 1), "a member of the party that asked is still here: its request");
    check(!sameParty({ 1, 2, 3 }, { 1, 8, 9 }, 1), "the leader with all new members: the old request is dropped");

    check(lookAgainSec(HotStep::Wait) < 3 && lookAgainSec(HotStep::Ask) == 10 && lookAgainSec(HotStep::None) == 10, "held by a pull: looks again soon");
}

// 4. The last fallback.
void fallback()
{
    // The table pick over camps: hot from a wipe or not, zone lines away. 2 lines fit the head-out.
    struct Camp
    {
        int  name{};
        bool wiped{};
        bool free{};
        int  hops{};
    };
    const auto pickOf = [](const std::vector<Camp>& camps, const HeatAsk ask, const bool wider) -> std::optional<int>
    {
        const auto look = [&](const HotFall fall, const bool skipFull, const int from, const int to) -> std::optional<int>
        {
            for (const auto& c : camps)
            {
                if (c.hops >= from && c.hops <= to && (c.free || !skipFull) && (!c.wiped || fall == HotFall::Any))
                {
                    return c.name;
                }
            }
            return std::nullopt;
        };
        const auto pick = [&](const HotFall fall, const bool skipFull) { return look(fall, skipFull, 0, 2); };
        if (!wider)
        {
            return heatRuns(ask, pick);
        }
        return heatRuns(ask, pick, [&] { return look(HotFall::CoolOnly, true, 0, kFarCoolLines); });
    };
    const Camp wiped{ 1, true, true, 0 };
    const Camp full{ 2, false, false, 1 };
    const Camp far3{ 3, false, true, 3 };
    const Camp far6{ 4, false, true, 6 };
    check(pickOf({ wiped, far3 }, HeatAsk::HeadOut, false) == 1, "off: the wiped camp beats a cool one beyond the walk limit");
    check(pickOf({ wiped, far3 }, HeatAsk::HeadOut, true) == 3, "on: the cool one first");
    check(pickOf({ wiped, full, far3 }, HeatAsk::HeadOut, true) == 2, "a crowded one in reach still comes before it");
    check(pickOf({ wiped, far6 }, HeatAsk::HeadOut, true) == 1, "not a cool one 6 lines off: the wiped one, never no camp");
    check(!pickOf({ wiped, far3 }, HeatAsk::Chain, true), "a chained walk asks only its own camp");
    check(!pickOf({ wiped, far3 }, HeatAsk::Leave, true), "a camped party does not leave for a far one");
    check(farCoolFits(0) && farCoolFits(4) && !farCoolFits(5) && !farCoolFits(-1), "4 zone lines at most, and only by a known road");
}

void hourly()
{
    Census c;
    c.turnedAway = { 1, 2 };
    c.moved      = { 3 };
    check(widerText(c) == "bots: hot camps hour: parties turned away from a camp that wiped a party 2, moved off or away from one 1, still took one 0", "hourly line");
    censusReset(c, at(16, 0));
    check(c.turnedAway.empty() && c.moved.empty() && c.tookWiped.empty(), "the hour starts over");
}

} // namespace

auto main() -> int
{
    slowWipes();
    neighbours();
    onTheWay();
    clusters();
    leaving();
    fallback();
    hourly();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
