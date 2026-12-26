// NO_JUGNER_PARTY_CAMPS (bot_no_jugner.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/nojugner_test.cc -o /tmp/nojugner_test && /tmp/nojugner_test

#include "bot_camps_wiki.h"
#include "bot_no_jugner.h"
#include "bot_presence.h"

#include <cstdint>
#include <iostream>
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

namespace camps    = bots::camps;
namespace nojugner = bots::nojugner;

// partyCampZone's refusals: the starter fields and the three solo plateaus.
auto partyZone(const uint16_t zone) -> bool
{
    switch (zone)
    {
        case 100: case 101: case 106: case 107: case 115: case 116: case 102: case 108: case 117: return false;
        default: return true;
    }
}

// The pickers' row test, reduced to what has no server types: band, visible (no levelcap, no optional row), party
// zone, then the NO_JUGNER skip.
auto pickZones(const int level, const bool on) -> std::vector<uint16_t>
{
    std::vector<uint16_t> out;
    for (const auto& row : camps::kAllCamps)
    {
        if (camps::levelcapRow(row) || camps::optionalRow(row) || !camps::campCovers(row, level, false) || !partyZone(row.zone) ||
            nojugner::skipsPartyCamp(on, row.zone))
        {
            continue;
        }
        out.push_back(row.zone);
    }
    return out;
}

auto has(const std::vector<uint16_t>& zones, const uint16_t zone) -> bool
{
    for (const auto z : zones)
    {
        if (z == zone)
        {
            return true;
        }
    }
    return false;
}

} // namespace

int main()
{
    check(!nojugner::skipsPartyCamp(false, 104), "off: Jugner is not skipped");
    check(nojugner::skipsPartyCamp(true, 104), "on: Jugner is skipped");
    check(!nojugner::skipsPartyCamp(true, 109), "on: Pashhow is not skipped");
    // NOJUGNER2: a camp where the party stands (autoCamp, a Pull whose player left).
    check(nojugner::refusesBotCamp(true, 104, false, false), "on: a bot-only party may not camp in Jugner");
    check(!nojugner::refusesBotCamp(true, 104, true, false), "on: a party with a real player may camp in Jugner");
    check(!nojugner::refusesBotCamp(true, 104, false, true), "on: a farm or mission stop in Jugner is kept");
    check(!nojugner::refusesBotCamp(true, 109, false, false), "on: another zone is not refused");
    check(!nojugner::refusesBotCamp(false, 104, false, false), "off: nothing is refused");

    // The rows are kept (other uses read them).
    bool jugnerRow = false;
    for (const auto& row : camps::kCamps)
    {
        jugnerRow = jugnerRow || row.zone == nojugner::kJugnerForest;
    }
    check(jugnerRow, "the Jugner kCamps row stays in the list");

    // Every level of a band that had a Jugner camp: off keeps 104, on drops it and another party camp remains.
    bool offKeeps = true;
    bool onSkips  = true;
    bool remains  = true;
    for (const auto& row : camps::kAllCamps)
    {
        if (row.zone != nojugner::kJugnerForest || camps::levelcapRow(row))
        {
            continue;
        }
        for (int level = row.lo; level <= row.hi; ++level)
        {
            const auto off = pickZones(level, false);
            const auto on  = pickZones(level, true);
            offKeeps       = offKeeps && has(off, 104);
            onSkips        = onSkips && !has(on, 104);
            remains        = remains && !on.empty();
            std::cout << "      level " << level << " camps with the switch on:";
            for (const auto z : on)
            {
                std::cout << " " << z;
            }
            std::cout << "\n";
        }
    }
    check(offKeeps, "off: the pick keeps Jugner at every Jugner level");
    check(onSkips, "on: the pick skips Jugner at every Jugner level");
    check(remains, "on: every Jugner level keeps at least one other party camp");

    // Presence: the party floor goes, the solo floor stays. Off: as before.
    const auto floorOf = [](const std::vector<bots::presence::Floor>& floors, const uint16_t zone) -> const bots::presence::Floor*
    {
        for (const auto& floor : floors)
        {
            if (floor.zone == zone)
            {
                return &floor;
            }
        }
        return nullptr;
    };
    const auto offFloors = bots::presence::floorTable();
    const auto onFloors  = bots::presence::floorTable({}, true);
    const auto* offJ     = floorOf(offFloors, 104);
    const auto* onJ      = floorOf(onFloors, 104);
    check(offJ != nullptr && offJ->party == 1, "presence off: Jugner party floor 1");
    check(onJ != nullptr && onJ->party == 0, "presence on: Jugner party floor 0");
    check(offJ != nullptr && onJ != nullptr && offJ->solo == onJ->solo, "presence on: Jugner solo floor kept");
    const auto* offP = floorOf(offFloors, 109);
    const auto* onP  = floorOf(onFloors, 109);
    check(offP != nullptr && onP != nullptr && offP->party == onP->party, "presence on: Pashhow party floor kept");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
