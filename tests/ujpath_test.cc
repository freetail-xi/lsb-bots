// UJPATH: the town-walk failure counter, the per-town far-camp cooldown, and the in-range no-stand walk
// (bot_camp_reach.h, bot_stall.h). Jugner z2w2 is a walk edge. Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/ujpath_test.cc -o /tmp/ujpath_test && /tmp/ujpath_test

#include "bot_camp_reach.h"
#include "bot_party_local.h"
#include "bot_stall.h"

#include <cstdint>
#include <iostream>
#include <string_view>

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

using bots::campreach::TownHeadRow;
using bots::campreach::TownWalk;
using bots::campreach::TownWalkChoice;
using bots::partylocal::kBatalliaDowns;
using bots::partylocal::kDeadLineWhy;
using bots::partylocal::kJugnerForest;
using bots::partylocal::kKonschtatHighlands;

constexpr std::int64_t kMin = 60'000;

} // namespace

int main()
{
    const std::int64_t t0 = 1'000'000;
    {
        TownWalk row;
        check(!bots::campreach::noteTownWalkFail(row, 0, t0), "town 0 does not count");
        check(row.fails == 0, "town 0 leaves an empty row");
        check(!bots::campreach::noteTownWalkFail(row, 245, t0), "first failure from a town does not stop");
        check(row.fails == 1 && row.town == 245, "first failure is recorded");
        check(!bots::campreach::noteTownWalkFail(row, 0, t0 + kMin), "town 0 does not trip a stored row");
        check(row.fails == 1 && row.town == 245, "town 0 does not clear the town");
        check(bots::campreach::noteTownWalkFail(row, 245, t0 + 2 * kMin), "second failure from the same town stops");
        check(row.fails == 2, "the stop is the second failure");
        check(bots::campreach::noteTownWalkFail(row, 245, t0 + 3 * kMin), "a later failure in the window still stops");
    }
    {
        TownWalk row;
        check(!bots::campreach::noteTownWalkFail(row, 245, t0), "lower jeuno first");
        check(!bots::campreach::noteTownWalkFail(row, 244, t0 + kMin), "upper jeuno is a different town");
        check(row.town == 244 && row.fails == 1, "a different town starts again at 1");
        check(bots::campreach::noteTownWalkFail(row, 244, t0 + 2 * kMin), "the second from upper jeuno stops");
    }
    {
        TownWalk row;
        check(!bots::campreach::noteTownWalkFail(row, 244, t0), "window: first");
        check(bots::campreach::noteTownWalkFail(row, 244, t0 + bots::campreach::kTownWalkWindowMs), "30 min still counts");
        TownWalk later;
        check(!bots::campreach::noteTownWalkFail(later, 244, t0), "expired: first");
        check(!bots::campreach::noteTownWalkFail(later, 244, t0 + bots::campreach::kTownWalkWindowMs + 1), "past 30 min starts over");
        check(later.fails == 1, "past 30 min is one failure again");
    }
    {
        check(bots::campreach::townWalkChoice(false, true) == TownWalkChoice::Keep, "no stop keeps the far pick");
        check(bots::campreach::townWalkChoice(false, false) == TownWalkChoice::Keep, "no stop with nothing near still keeps");
        check(bots::campreach::townWalkChoice(true, true) == TownWalkChoice::Near, "a stop with a near camp takes it");
        check(bots::campreach::townWalkChoice(true, false) == TownWalkChoice::Disband, "a stop with no near camp disbands");
        check(bots::campreach::townWalkDownLevel(20, 18) == 17, "one band down from 18-25 is 17");
        check(bots::campreach::townWalkDownLevel(20, 1) == 0, "a band that starts at 1 has no band below");
        check(bots::campreach::townWalkDownLevel(20, 0) == 0, "no covering band has no band below");
        check(bots::campreach::townWalkDownLevel(20, 21) == 0, "a lo above the level is not this band");
    }
    {
        check(!bots::partylocal::deadLine(kJugnerForest, "z2w2", 846672506u), "jugner z2w2 is not a dead line");
        check(!bots::partylocal::deadLine(kBatalliaDowns, "z2x0"), "batallia z2x0 stays open");
        check(!bots::partylocal::deadBack(kBatalliaDowns, kJugnerForest), "the way out of jugner stays open");
        check(!bots::partylocal::deadBack(kJugnerForest, kBatalliaDowns), "the way into jugner stays open");
        check(bots::partylocal::deadLine(kKonschtatHighlands, "z304", 875574138u), "konschtat z304 stays a dead line");
        check(bots::partylocal::deadLineWhy(kKonschtatHighlands, "z304") == kDeadLineWhy, "konschtat still uses its own reason");
        check(!bots::partylocal::deadLineWarps(true, kJugnerForest, "z2w2"), "grants do not warp z2w2");
    }
    {
        TownHeadRow row;
        row.start       = 244;
        row.startedMs   = t0;
        row.walk.town   = 244;
        row.walk.fails  = 2;
        row.walk.lastMs = t0;
        bots::campreach::clearTownHead(row);
        check(row.start == 0 && row.walk.fails == 0 && row.startedMs == 0, "a disband clears the start and the counter");
        row.start      = 244;
        row.startedMs  = t0;
        row.walk.fails = 1;
        bots::campreach::clearTownHeadStart(row);
        check(row.start == 0 && row.walk.fails == 1, "an explicit clear drops the start and keeps the counter");
        row.start = 244;
        bots::campreach::resetTownHeadOnArrive(row);
        check(row.start == 0 && row.walk.fails == 0, "an arrival resets the counter");
    }
    {
        check(!bots::campreach::townFailInWindow(false, 244, t0, t0 + kMin, bots::campreach::kHeadOutCapMs), "an in-zone walk does not count");
        check(bots::campreach::townFailInWindow(true, 244, t0, t0 + kMin, bots::campreach::kHeadOutCapMs), "a head-out walk inside the cap counts");
        check(!bots::campreach::townFailInWindow(true, 244, t0, t0 + bots::campreach::kHeadOutCapMs + 1, bots::campreach::kHeadOutCapMs),
              "past the head-out cap does not count");
        check(!bots::campreach::townFailInWindow(true, 0, t0, t0 + kMin, bots::campreach::kHeadOutCapMs), "a cleared start does not count");
    }
    {
        bots::campreach::TownFarTable table;
        table.arm(244, t0 + bots::campreach::kTownWalkWindowMs);
        check(table.cooling(244, t0 + kMin), "upper jeuno holds far camps");
        check(!table.cooling(245, t0 + kMin), "lower jeuno is a different town");
        check(!table.cooling(244, t0 + bots::campreach::kTownWalkWindowMs), "30 min ends the hold");
        check(bots::campreach::townCoolPick(false, true, false) == bots::campreach::TownCoolPick::Far, "switch off keeps the far pick");
        check(bots::campreach::townCoolPick(true, false, false) == bots::campreach::TownCoolPick::Far, "no hold keeps the far pick");
        check(bots::campreach::townCoolPick(true, true, true) == bots::campreach::TownCoolPick::Near, "a hold with a near camp takes it");
        check(bots::campreach::townCoolPick(true, true, false) == bots::campreach::TownCoolPick::Wait, "a hold with nothing near waits");
        check(bots::campreach::townCoolKeeps(1), "one hop is inside the head-out");
        check(!bots::campreach::townCoolKeeps(-1), "no road is not a near camp");
        check(!bots::campreach::townCoolKeeps(3), "three hops are past the 25-minute head-out");
    }
    {
        check(bots::noStandInRange(true, 23.0f, 40.0f) == bots::NoStandStep::Walk, "within 40 and no stand walks");
        check(bots::noStandInRange(false, 23.0f, 40.0f) == bots::NoStandStep::Fail, "switch off fails at once inside 40");
        check(bots::noStandInRange(false, 266.0f, 40.0f) == bots::NoStandStep::Walk, "switch off still walks farther than 40");
        const float originY = -15.3f;
        const float botY    = -38.5f;
        check(!bots::lineStandKept(false, originY, botY, originY, 8.0f, bots::kJugnerLineGap), "switch off drops a stand 23 below the bot");
        check(bots::lineStandKept(true, originY, botY, originY, 8.0f, bots::kJugnerLineGap), "z2w2 keeps the line floor from the ravine");
        check(bots::lineStandKept(true, botY, botY, originY, 8.0f, bots::kJugnerLineGap), "a point on the bot's floor is still a stand");
        check(!bots::lineStandKept(true, originY + 40.0f, botY, originY, 8.0f, bots::kJugnerLineGap), "a floor beyond the wide gap is not a stand");
    }
    {
        // Lower Jeuno, then Upper, then Upper. The failed end runs before each note. The second Upper trips.
        // An arrival still drops the row, so a party that reached camp is not counted.
        constexpr float kStand = 4.0f;
        constexpr float kCross = 40.0f;
        constexpr float kCrystalToDoor = 23.5f;
        TownHeadRow head;
        head.start     = 245;
        head.startedMs = t0;
        bots::campreach::endTownHeadFailed(head);
        check(head.start == 245 && head.startedMs == t0, "a failed end before the note keeps the start");
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + kMin, bots::campreach::kHeadOutCapMs), "lower jeuno after the end does not stop");
        check(head.walk.town == 245 && head.walk.fails == 1 && head.start == 245, "the lower failure is kept with its town");
        head.start     = 244;
        head.startedMs = t0 + 2 * kMin;
        bots::campreach::endTownHeadFailed(head);
        check(head.start == 244, "the upper start survives the end");
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + 3 * kMin, bots::campreach::kHeadOutCapMs), "the first upper failure does not stop");
        check(head.walk.town == 244 && head.walk.fails == 1, "upper replaces lower at one failure");
        head.start     = 244;
        head.startedMs = t0 + 4 * kMin;
        bots::campreach::endTownHeadFailed(head);
        check(bots::campreach::noteTownHeadFail(head, true, t0 + 5 * kMin, bots::campreach::kHeadOutCapMs), "the second upper failure stops");
        check(head.start == 244, "a stop still leaves the town for the hold");
        TownHeadRow arrived;
        arrived.start      = 244;
        arrived.startedMs  = t0;
        arrived.walk.town  = 244;
        arrived.walk.fails = 1;
        bots::campreach::resetTownHeadOnArrive(arrived);
        check(!bots::campreach::noteTownHeadFail(arrived, true, t0 + kMin, bots::campreach::kHeadOutCapMs), "an arrival is not counted");
        check(bots::noStandInRange(true, kCrystalToDoor, kCross) == bots::NoStandStep::Walk, "crystal to z6s0, flat 23.5, no stand, walks");
        check(bots::noStandStepWithin(kCrystalToDoor, kCross, kStand) == kStand, "23.5 stops at the stand, not the cross");
        check(kCrystalToDoor > bots::noStandStepWithin(kCrystalToDoor, kCross, kStand), "23.5 is still short of the door");
        check(bots::noStandStepWithin(266.0f, kCross, kStand) == kCross, "past the cross, the stop stays 40");
        check(bots::noStandSkipCross(true, false, kCrystalToDoor, kCross, kStand), "no stand at 23.5 does not zone from the crystal");
        check(!bots::noStandSkipCross(true, false, kStand, kCross, kStand), "no stand at the door still crosses");
        check(!bots::noStandSkipCross(true, true, kCrystalToDoor, kCross, kStand), "a stand at 23.5 still crosses");
        check(!bots::noStandSkipCross(false, false, kCrystalToDoor, kCross, kStand), "switch off still crosses inside 40");
    }
    {
        // Fail, then a cap that runs out in Batallia, then a fail. The cap is not an arrival, so the second fail trips.
        check(bots::campreach::headOutCapArrived(false, true), "reached the camp with no failure is an arrival");
        check(!bots::campreach::headOutCapArrived(true, true), "a failed walk is not an arrival");
        check(!bots::campreach::headOutCapArrived(false, false), "short of the camp is not an arrival");
        check(!bots::campreach::headOutCapArrived(true, false), "a cap on the road is not an arrival");
        TownHeadRow head;
        head.start     = 244;
        head.startedMs = t0;
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + kMin, bots::campreach::kHeadOutCapMs), "upper fail before a batallia cap");
        if (bots::campreach::headOutCapArrived(true, false))
        {
            bots::campreach::resetTownHeadOnArrive(head);
        }
        else
        {
            bots::campreach::endTownHeadFailed(head);
        }
        check(head.start == 244 && head.walk.fails == 1, "the batallia cap keeps the upper failure");
        head.startedMs = t0 + 2 * kMin;
        check(bots::campreach::noteTownHeadFail(head, true, t0 + 3 * kMin, bots::campreach::kHeadOutCapMs), "the second fail after a batallia cap stops");
    }
    {
        // An Upper Jeuno failure, then a head-out from Batallia that fails. The field walk is not the city's second.
        TownHeadRow head;
        head.start     = 244;
        head.startedMs = t0;
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + kMin, bots::campreach::kHeadOutCapMs), "upper fail before a field head-out");
        bots::campreach::clearTownHeadStart(head);
        check(head.start == 0 && head.startedMs == 0 && head.walk.fails == 1, "a batallia head-out drops the town and keeps the count");
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + 2 * kMin, bots::campreach::kHeadOutCapMs), "a batallia failure does not trip");
        check(head.walk.fails == 1 && head.walk.town == 244, "the field failure is not counted");
        head.start     = 244;
        head.startedMs = t0 + 3 * kMin;
        check(bots::campreach::noteTownHeadFail(head, true, t0 + 4 * kMin, bots::campreach::kHeadOutCapMs), "the next upper failure is the second and stops");
    }
    {
        // A failed end leaves the row. A later disband erases it even though the head-out has already ended.
        TownHeadRow head;
        head.start     = 244;
        head.startedMs = t0;
        bots::campreach::endTownHeadFailed(head);
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + kMin, bots::campreach::kHeadOutCapMs), "a failed end still counts once");
        bots::campreach::clearTownHead(head);
        check(head.start == 0 && head.walk.fails == 0 && head.startedMs == 0, "a later disband erases the failed row");
        head.start     = 244;
        head.startedMs = t0 + 2 * kMin;
        check(!bots::campreach::noteTownHeadFail(head, true, t0 + 3 * kMin, bots::campreach::kHeadOutCapMs), "after a disband the next failure is the first");
    }
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
