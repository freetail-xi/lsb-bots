// KAZHAM_RIDE (bot_kazham_ride.h). Not part of the xi_map build. From the repo root:
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/kazham_ride_test.cc -o /tmp/kazham_ride_test && /tmp/kazham_ride_test

#include "bot_kazham_ride.h"
#include "tests/base_exp_table.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace kr = bots::kazhamride;
using kr::Stage;

namespace
{

int gFailed = 0;

void check(const bool ok, const std::string& name)
{
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
    gFailed += ok ? 0 : 1;
}

auto readFile(const std::string& path) -> std::string
{
    std::ifstream      in(path);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// The text of one function: from its opening line to the first line that is a lone closing brace.
auto body(const std::string& text, const std::string& opening) -> std::string
{
    const auto from = text.find(opening);
    if (from == std::string::npos || text.find(opening, from + 1) != std::string::npos)
    {
        return {}; // not there, or not the only one
    }
    return text.substr(from, text.find("\n}\n", from) - from);
}

auto count(const std::string& text, const std::string& what) -> int
{
    int n = 0;
    for (auto at = text.find(what); at != std::string::npos; at = text.find(what, at + 1))
    {
        ++n;
    }
    return n;
}

// guard stands in the text, and before every one of these.
auto guardFirst(const std::string& text, const std::string& guard, const std::vector<std::string>& effects) -> bool
{
    const auto at = text.find(guard);
    if (at == std::string::npos)
    {
        return false;
    }
    for (const auto& effect : effects)
    {
        const auto first = text.find(effect);
        if (first == std::string::npos || first < at)
        {
            return false;
        }
    }
    return true;
}

auto look(kr::Trip trip, const std::uint16_t zone, const std::int64_t minute, const bool atCamp = false, const bool on = true) -> kr::Trip
{
    return kr::step(trip, kr::Facts{ zone, atCamp, on, minute * kr::kMinute });
}

} // namespace

int main()
{
    // 1. The rule, over every pair of zones and every travel() label.
    const std::vector<std::string> labels{ "follow", "camp",    "party",  "recruit", "mission", "subjob", "hourglass", "bag",     "shop",    "bazaar", "fish",
                                           "craft",  "auction", "prey",   "roam",    "solo",    "home",   "starter",   "balance", "filler",  "subhelp", "harem",
                                           "bst",    "crafter", "farm",   "dynamis", "login",   "travel", "route",     "kazham",  "seeking", "gather",  "" };
    bool markedShut = true;
    bool landOpen   = true;
    bool offOpen    = true;
    bool passShut   = true;
    bool freeOpen   = true;
    for (std::uint16_t from = 0; from < 300; ++from)
    {
        for (std::uint16_t to = 0; to < 300; ++to)
        {
            const bool sea = kr::seaCrossing(from, to);
            for (const auto& label : labels)
            {
                for (const bool on : { false, true })
                {
                    markedShut = markedShut && kr::refuses(from, to, true, true, on, label) == sea;
                    landOpen   = landOpen && (sea || !kr::refuses(from, to, false, true, on, label));
                    offOpen    = offOpen && !kr::refuses(from, to, false, on, false, label);
                }
                passShut = passShut && (kr::passFree(label) || kr::refuses(from, to, false, true, true, label) == sea);
                freeOpen = freeOpen && !kr::refuses(from, to, false, false, true, label);
            }
        }
    }
    check(markedShut, "marked: every sea pair refused for every label, switch on or off, and no land pair");
    check(offOpen, "off: a bot without the mark is never refused, pass or not");
    check(passShut, "on: an unmarked holder is refused on the moves the pass causes");
    check(landOpen && freeOpen, "land moves and bots without the pass are never refused");
    check(kr::seaCrossing(246, 250) && kr::seaCrossing(123, 246) && kr::seaCrossing(226, 246) && kr::seaCrossing(226, 250) && !kr::seaCrossing(250, 123) &&
              !kr::seaCrossing(246, 245) && !kr::seaCrossing(220, 249),
          "sides: the airship is neither shore; Elshimo and the mainland are whole; the Selbina ferry is not touched");

    // 2. The source: every way this module moves a character to another zone asks the rule before it does anything.
    const auto ai     = readFile("bot_ai.cpp");
    const auto route  = readFile("bot_route.cpp");
    const auto world  = readFile("bot_world.cpp");
    const auto travel = body(ai, "\nauto travel(CCharEntity* PChar, const xi::ZoneId zone, const position_t& pos, const char* source) -> TravelResult\n{");
    check(guardFirst(travel, "seaJumpStopped(PChar, dest,", { "bazaarHoldZone(", "noteMoveSwap(", "queueHandoff(", "PChar->loc.p ", "requestedZoneChange = true" }),
          "travel(): the guard is before every effect");
    const auto handoff = body(route, "\nauto handoffCampGoal(Walk& walk, CCharEntity* PChar, const position_t& prefer) -> RouteMove\n{");
    check(guardFirst(handoff, "seaJumpStopped(PChar, dest,", { "bazaarHoldZone(", "noteMoveSwap(", "queueHandoff(" }), "the dock handoff: the guard is before every effect");
    check(guardFirst(body(world, "\nvoid placeAt(const uint32 charId, const Place& place)\n{"), "seaPlaceStopped(charId,", { "UPDATE chars SET pos_zone" }) &&
              guardFirst(body(world, "\nvoid placeAtHome(const uint32 charId)\n{"), "seaPlaceStopped(charId,", { "UPDATE chars SET pos_zone" }),
          "login placement: the guard is before the write");
    int zoneChange = 0;
    int handoffs   = 0;
    int placements = 0;
    for (const auto& file : std::filesystem::directory_iterator("."))
    {
        if (file.path().extension() == ".cpp")
        {
            const auto text = readFile(file.path().string());
            zoneChange += count(text, "requestedZoneChange = true");
            handoffs += count(text, "queueHandoff(PChar->id");
            placements += count(text, "UPDATE chars SET pos_zone");
        }
    }
    // Zone change: travel(), a walked zone line, a deferred logout. Placement: the two above, a handoff's own save, a
    // logout's own save. A new one has to ask the guard and be counted here.
    check(zoneChange == 3 && handoffs == 2 && placements == 4, "no other instant zone move in the module (" + std::to_string(zoneChange) + ", " +
                                                                   std::to_string(handoffs) + ", " + std::to_string(placements) + ")");

    // Review K1: the trip's tick asks for the scroll before it looks for a fight, clears a leftover target before it walks,
    // and never asks underAttack. think() leaves with it, so no walk or activity below runs.
    const auto tick = body(ai, "\nvoid kazhamRideTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)\n{");
    check(guardFirst(tick, "kazhamRideScroll(", { "snapshotHot(", "kazhamRideFights(", "fight(bot,", "kazhamRideDrive(" }) &&
              guardFirst(tick, "setBattleTarget(std::nullopt)", { "kazhamRideDrive(" }) && guardFirst(tick, "disengage(", { "kazhamRideDrive(" }) &&
              tick.find("underAttack") == std::string::npos,
          "the trip's tick: scroll, then a real fight, then leftovers cleared, then the walk");
    check(count(ai, "        kazhamRideTick(bot, packets, PChar, tick);\n        return;\n    }\n    const auto skipWalk") == 1, "think() ends with the trip's tick");

    // Review K2: whoever offers a bot to a real player, or books it, asks whether it is on the trip.
    const auto asks = [](const std::string& file, const std::string& opening)
    {
        return body(readFile(file), opening).find("kazhamRideBusy(") != std::string::npos;
    };
    check(asks("bot_hunthelp.cpp", "\nauto freeHelper(") && asks("bot_combat.cpp", "\nauto noteRaiseShout(") && asks("bot_ai.cpp", "\nauto jpOpenSlots(const Bot& bot, const bool skipEvent) -> int\n{") &&
              asks("bot_eg.cpp", "\nauto free75(") && asks("bot_subhelp.cpp", "\nauto subhelpTaken(const uint32 charId) -> bool\n{"),
          "hunt help, raise calls, the JP invite, the event farm and the shared taken test ask");
    check(body(readFile("bot_hunthelp.cpp"), "\nauto sageFree(").find("subhelpTaken(") != std::string::npos &&
              count(readFile("bot_filler.cpp"), "!kazhamRideBusy(id)") == 1 && count(readFile("bot_subhelp.cpp"), "!kazhamRideBusy(id)") == 1 &&
              count(readFile("bot_crafter.cpp"), "!kazhamRideBusy(bot.charId)") == 1,
          "Sages, fillers, subjob helpers and crafters ask");

    // Review 3 to 5 in the source: the scroll before the mark and the pass, the offline look before a pick, and a marked
    // bot's way home does not depend on MOVE_SHIPS.
    const auto ride     = readFile("bot_kazham_ride.cpp");
    const auto schedule = body(ride, "\nvoid kazhamRideSchedule(");
    check(guardFirst(schedule, "ensureScroll(*best", { "setCharVar(kr::kMark", "addKeyItem(" }) && guardFirst(schedule, "offlineOverSea(online", { "freeForRide(", "addKeyItem(" }),
          "a trip starts with the scroll in the bag and nobody over the sea");
    check(guardFirst(schedule, "setCharVar(kr::kMark", { "addKeyItem(" }), "the mark is stored before the pass");
    const auto owns = body(ride, "\nauto kazhamRideOwns(");
    check(owns.find("!(marked(PChar) || (kazhamRideOn() && !bot.citizen && canShip(PChar)))") != std::string::npos && owns.find("moveShipsOn()") == std::string::npos,
          "a marked bot over the sea gets its way home with MOVE_SHIPS off");

    // Round 2, R1: the bag purge (module loop, not think) keeps the scroll during a trip. R2: a promised raise comes first.
    check(kr::keepsScroll(4181, true) && !kr::keepsScroll(4181, false) && !kr::keepsScroll(4182, true), "the scroll is kept during the trip only, and nothing else is");
    check(guardFirst(body(readFile("bot_gear.cpp"), "\nvoid restock("), "!kazhamride::keepsScroll(PItem->getID(), kazhamRideBusy(bot.charId))", { "p:delItemAt(" }),
          "the bag purge asks before it deletes");
    check(body(ride, "\nauto freeForRide(").find("raiseCallPending(bot)") != std::string::npos, "a bot that promised a raise is not picked");

    // Dock checks (test server, Dec 22). The boxes are the boarding cuboids of scripts/zones/{Port_Jeuno,Kazham}/Zone.lua.
    const auto inBox = [](const kr::Spot& s, const float slack, const float x0, const float y0, const float z0, const float x1, const float y1, const float z1)
    {
        return s.x - slack >= x0 && s.x + slack <= x1 && s.y >= y0 && s.y <= y1 && s.z - slack >= z0 && s.z + slack <= z1;
    };
    const auto jeuno  = kr::berthOf(kr::kPortJeuno);
    const auto kazham = kr::berthOf(kr::kKazham);
    check(inBox(jeuno.board, kr::kStandSlack, -20.1f, 7.1f, 113.1f, 12.1f, 12.9f, 141.2f) &&
              inBox(kazham.board, kr::kStandSlack, -7.9f, -6.8f, 16.0f, 20.2f, -1.0f, 48.3f),
          "both deck points are inside the boarding box, with the route's 4 yalms to spare");
    check(!inBox(jeuno.wait, 0.0f, -20.1f, 7.1f, 113.1f, 12.1f, 12.9f, 141.2f) && !inBox(kazham.wait, 0.0f, -7.9f, -6.8f, 16.0f, 20.2f, -1.0f, 48.3f),
          "both waits are on the pier, outside the box");
    check(kazham.board.z <= 28.0f && kazham.board.z >= 16.0f, "the Kazham deck point is on the meshed part (z 14 to 28), not in the hole at 30 to 32");
    check(route.find("constexpr float kLineStand = 4.0f;") != std::string::npos, "kStandSlack is still the route's stand distance");
    check(kr::kGateStand.z < kr::kGateZ && kr::gatePays(kr::kGateInside.z) && !kr::gatePays(kr::kGateStand.z) &&
              kr::pastGate(kr::kGateInside.x, kr::kGateInside.y, kr::kGateInside.z) && kr::pastGate(jeuno.wait.x, jeuno.wait.y, jeuno.wait.z) &&
              !kr::pastGate(kr::kGateStand.x, kr::kGateStand.y, kr::kGateStand.z) && !kr::pastGate(-39.6f, 4.0f, 83.8f) && !kr::pastGate(-87.0f, 12.0f, 116.0f),
          "the paid door: the script charges on the far side, and the lower floor and the next pier are not past it");
    check(guardFirst(schedule, "roadsMissing()", { "freeForRide(", "ensureScroll(*best", "addKeyItem(" }) && guardFirst(schedule, "gilHeld(PChar) < kr::kGateGil", { "addKeyItem(" }),
          "no walk to a berth, or no 200 gil: nobody is picked and nothing is given");
    bool both = true;
    for (const auto zone : { kr::kPortJeuno, kr::kKazham })
    {
        const auto berth = kr::berthOf(zone);
        both = both && std::any_of(kr::kLegs.begin(), kr::kLegs.end(), [&](const kr::Leg& leg)
                                   { return leg.zone == zone && leg.from.x == berth.wait.x && leg.to.x == berth.board.x && leg.to.z == berth.board.z; });
    }
    check(both, "the walk onto each deck is one of the checked walks");

    // Round 3, D1: on the deck through the departure second and five more (Jeuno 45 to 166, Kazham 40 to 175).
    bool stays = true;
    for (const auto& [dock, depart] : { std::pair{ 45u, 166u }, std::pair{ 40u, 175u } })
    {
        stays = stays && !kr::deckTime(dock - 1, dock, depart) && kr::deckTime(dock, dock, depart) && kr::deckTime(depart, dock, depart) &&
                kr::deckTime(depart + 4, dock, depart) && !kr::deckTime(depart + 5, dock, depart);
    }
    check(stays && route.find("onDeck ? !onDeckNow(*ride)") != std::string::npos, "the rider does not turn back on the departure second");

    // 3. The trip.
    kr::Trip trip;
    std::vector<Stage> seen;
    const auto go = [&](const std::uint16_t zone, const std::int64_t minute, const bool camp = false)
    {
        trip = look(trip, zone, minute, camp);
        if (seen.empty() || seen.back() != trip.stage)
        {
            seen.push_back(trip.stage);
        }
    };
    go(245, 0);
    go(246, 5);
    go(246, 15);
    go(226, 18);
    go(250, 23);
    go(123, 27);
    go(123, 30, true);
    go(123, 32, true);
    go(123, 33, true);
    go(250, 37);
    go(250, 45);
    go(226, 48);
    go(246, 53);
    check(seen == std::vector<Stage>{ Stage::ToDock, Stage::Board, Stage::VoyageOut, Stage::ToCamp, Stage::Stay, Stage::HomeWalk, Stage::HomeBoard,
                                      Stage::VoyageHome, Stage::Done } &&
              trip.failed == nullptr,
          "a clean round trip passes every stage once");

    trip = look({}, 245, 40);
    check(trip.stage == Stage::Done && trip.failed != nullptr, "late to Port Jeuno: the trip ends on the mainland");
    trip = look(look({}, 246, 0), 246, 35);
    check(trip.stage == Stage::Done && trip.failed != nullptr, "no boarding in two sailings: the trip ends on the mainland");
    check(kr::limitMs(Stage::Board) > 2 * 864 * 1000, "the berth limit covers two sailings");
    const auto landed = look(look(look({}, 246, 0), 226, 1), 250, 6);
    trip              = look(landed, 123, 31);
    check(landed.stage == Stage::ToCamp && trip.stage == Stage::HomeWalk && trip.failed != nullptr && trip.homeMs > 0, "late to G-6: it goes home");
    check(look(landed, 246, 9).stage == Stage::Done, "a homepoint after a death ends the trip");
    check(look(landed, 123, 9, false, false).stage == Stage::HomeWalk && look(look({}, 246, 0), 246, 1, false, false).stage == Stage::Done,
          "switched off: home from over the sea, free on the mainland");

    // Nobody is left over the sea: from any stage, no limit ends a trip there, and the scroll opens after an hour.
    bool never = true;
    for (int s = 0; s < static_cast<int>(Stage::Done); ++s)
    {
        for (const std::uint16_t zone : { std::uint16_t{ 123 }, std::uint16_t{ 250 }, std::uint16_t{ 226 } })
        {
            for (const bool on : { false, true })
            {
                kr::Trip lost;
                lost.stage = static_cast<Stage>(s);
                for (int minute = 1; minute <= 300; ++minute)
                {
                    lost  = look(lost, zone, minute, false, on);
                    never = never && lost.stage != Stage::Done;
                }
                never = never && (zone == 226 || kr::scrollDue(lost, zone, 300 * kr::kMinute, true));
            }
        }
    }
    check(never, "no trip ends over the sea, and the last resort always opens");
    const auto found = kr::homeTrip(123, 1000);
    check(found.stage == Stage::HomeWalk && !kr::scrollDue(found, 123, 1000 + 59 * kr::kMinute, true) &&
              kr::scrollDue(found, 123, 1000 + 60 * kr::kMinute, true) && !kr::scrollDue(found, 226, 1000 + 90 * kr::kMinute, true) &&
              kr::homeTrip(226, 0).stage == Stage::VoyageHome,
          "found over the sea: home at once, the scroll after an hour, never aboard");
    check(kr::scrollDue(found, 123, 1000, false) && !kr::scrollDue(found, 226, 1000, false) && !kr::scrollDue(kr::Trip{}, 123, 1000, false),
          "no ship can take it (MOVE_SHIPS off, no pass): the scroll at once, on land and only on the way home");

    // Review K1: no fight, real or not, holds the trip for good, and a real one is fought.
    kr::FightGate gate;
    int           fought  = 0;
    int           longest = 0;
    int           row     = 0;
    for (std::int64_t ms = 1000; ms <= 60 * kr::kMinute; ms += 1000)
    {
        const auto one = kr::stepGate(gate, ms % 5000 != 0, ms); // on the bot for an hour, with a gap every five seconds
        gate           = one.gate;
        fought += one.fights ? 1 : 0;
        row     = one.fights || ms % 5000 == 0 ? row + 1 : 0;
        longest = std::max(longest, row);
    }
    check(fought > 1800 && longest <= 181, "an endless fight is fought, and the trip still walks one minute in four");
    const auto first = kr::stepGate({}, true, 5000);
    check(first.fights && !kr::stepGate(first.gate, false, 6000).fights && !kr::stepGate({}, false, 6000).fights, "no mob on the bot: the trip drives on that tick");
    const auto again = kr::stepGate(kr::stepGate(first.gate, false, 5000 + kr::kFightCalmMs).gate, true, 5000 + 4 * kr::kMinute);
    check(again.fights, "a new fight after the old one ended has its own three minutes");

    // Review 3 and 5: what has to be true before a trip starts.
    check(kr::startBlocked(0, 0, 0, true) == nullptr && kr::startBlocked(1, 0, 0, true) != nullptr && kr::startBlocked(0, 1, 0, true) != nullptr &&
              kr::startBlocked(0, 0, 3, true) != nullptr && kr::startBlocked(0, 0, 0, false) != nullptr,
          "a trip needs: nobody on one, none saved over the sea, under three failures, the scroll in the bag");

    // 4. The bot: no mob up to the Smithies' top level starts a fight with it.
    bool quiet = true;
    for (int level = kr::kMinLevel; level <= 75; ++level)
    {
        for (int mob = 1; mob <= kr::kSmithyTop; ++mob)
        {
            quiet = quiet && testexp::baseExp(level, mob) == 0;
        }
    }
    check(quiet && testexp::baseExp(kr::kMinLevel - 1, kr::kSmithyTop) > 0, "level 53 is the first that Smithies leave alone");
    check(kr::kCampX > -320.0f && kr::kCampX < -160.0f && kr::kCampZ > 320.0f && kr::kCampZ < 480.0f, "the stay is in square G-6");

    std::cout << (gFailed == 0 ? "ALL OK\n" : "FAILED\n");
    return gFailed == 0 ? 0 : 1;
}
