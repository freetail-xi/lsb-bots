// JOB TRAVEL: outpostFromNode, keepRideOnGoalChange, the ride ledger and the edge census (bot_travel_plan.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/travel_plan_test.cc -o /tmp/travel_plan_test && /tmp/travel_plan_test

#include "bot_travel_plan.h"

#include <iostream>
#include <string>
#include <vector>

namespace
{
int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    (ok ? gPassed : gFailed) += 1;
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

auto has(const std::string& text, const std::string& part) -> bool
{
    return text.find(part) != std::string::npos;
}

using bots::travelplan::EdgeCensus;
using bots::travelplan::EdgeKind;
using bots::travelplan::RideKeep;
using bots::travelplan::RideLedger;
using bots::travelplan::RideStage;
using bots::travelplan::blocksThirdPaid;
using bots::travelplan::edgeBit;
using bots::travelplan::keepRideOnGoalChange;
using bots::travelplan::kNoRide;
using bots::travelplan::kRidePendMs;
using bots::travelplan::kRideStaleMs;
using bots::travelplan::outpostFromNode;
using bots::travelplan::meetWalkOnVoyage;
using bots::travelplan::rideShouldLand;
using bots::travelplan::rideWalkGoneBoarded;

constexpr std::uint8_t kMhaura  = 1; // kRides index of the Mhaura -> Selbina ferry
constexpr std::uint8_t kSelbina = 0;
constexpr std::int64_t kSec     = 1000;
} // namespace

int main()
{
    // ---- OUTPOST_AFTER_HOME ----
    check(outpostFromNode(0, false, false, false), "layer 0 offers the teleporter with the switch off (old rule)");
    check(outpostFromNode(0, false, false, true), "layer 0 offers it with the switch on");
    check(outpostFromNode(0, true, true, false), "layer 0 does not read the chain");
    check(!outpostFromNode(1, true, false, false), "layer 1 never offers it with the switch off");
    check(outpostFromNode(1, true, false, true), "layer 1 after one home point warp into the porter zone");
    check(!outpostFromNode(1, false, false, true), "layer 1 after a guide or Warp: no");
    check(!outpostFromNode(1, true, true, true), "layer 1 with another paid hop on the way: no");
    check(!outpostFromNode(1, false, true, true), "layer 1 with only other paid hops: no");
    check(!outpostFromNode(2, true, false, true), "an unknown layer: no");
    check(!blocksThirdPaid(false, true, true, true), "switch off: a chocobo or ferry after the pair stays (old path)");
    check(!blocksThirdPaid(true, false, true, true), "layer 0: the outpost itself is not a third hop");
    check(!blocksThirdPaid(true, true, true, false), "home point only: the outpost is still the second hop");
    check(!blocksThirdPaid(true, true, false, true), "outpost without a home point: not the pair");
    check(blocksThirdPaid(true, true, true, true), "home point then outpost: no chocobo or ferry after them");

    // ---- RIDE_KEEP ----
    {
        RideKeep f;
        f.on          = true;
        f.rideCurrent = true;
        f.inDeparture = true;
        f.landsInGoal = true;
        check(keepRideOnGoalChange(f), "keep: the ferry lands in the new goal");
        f.landsInGoal = false;
        f.fromLanding = 1;
        f.fromHere    = -1;
        check(keepRideOnGoalChange(f), "keep: the goal is one line past the landing and has no road from the dock");
        f.fromHere = 7;
        check(keepRideOnGoalChange(f), "keep: the landing is nearer the goal than the dock");
        f.fromHere = 1;
        check(!keepRideOnGoalChange(f), "replace: the dock is as near the goal as the landing");
        f.fromLanding = 6;
        f.fromHere    = 3;
        check(!keepRideOnGoalChange(f), "replace: the new goal is on this side");
        f.fromLanding = -1;
        f.fromHere    = -1;
        check(!keepRideOnGoalChange(f), "replace: no road from the landing");

        RideKeep keep;
        keep.on          = true;
        keep.rideCurrent = true;
        keep.inDeparture = true;
        keep.landsInGoal = true;
        auto off = keep;
        off.on   = false;
        check(!keepRideOnGoalChange(off), "switch off: always replace");
        auto ahead        = keep;
        ahead.rideCurrent = false;
        check(!keepRideOnGoalChange(ahead), "replace: the ride hop is not current yet");
        auto away        = keep;
        away.inDeparture = false;
        check(!keepRideOnGoalChange(away), "replace: not in the departure zone");
        auto aboard    = keep;
        aboard.boarded = true;
        check(!keepRideOnGoalChange(aboard), "replace: already aboard (the deck wait handles it)");
    }

    // A boarded trip lands once the bot is ashore. Still on the ship, the row waits for the unloading.
    check(!rideShouldLand(false, true), "ashore with no boarded trip: nothing to land");
    check(!rideShouldLand(true, false), "still aboard: wait for the unloading");
    check(rideShouldLand(true, true), "ashore and boarded: land, including the walk's goal zone");

    // ---- The ride ledger ----
    // A trip that goes all the way.
    {
        RideLedger led;
        check(!led.plan(1, "Aa", true, kMhaura, "meet toward Selbina", 0).has_value(), "a first plan drops nothing");
        check(led.hour.planned == 1, "planned once");
        check(led.unboarded(1), "the trip is open");
        led.stage(1, "Aa", kMhaura, RideStage::Departure, false, 10 * kSec);
        led.stage(1, "Aa", kMhaura, RideStage::Departure, false, 11 * kSec);
        check(led.hour.departure == 1, "the departure zone is counted once");
        led.stage(1, "Aa", kMhaura, RideStage::Ticket, true, 20 * kSec);
        led.stage(1, "Aa", kMhaura, RideStage::Ticket, true, 21 * kSec);
        check(led.hour.ticket == 1 && led.hour.bought == 1, "ticket in hand, bought once");
        led.stage(1, "Aa", kMhaura, RideStage::Waiting, false, 30 * kSec);
        check(led.hour.waiting == 1, "waiting at the dock");
        check(led.board(1, "Aa", kMhaura, 40 * kSec), "boards");
        check(!led.board(1, "Aa", kMhaura, 41 * kSec), "boards once");
        check(!led.deck(1, "Aa", 42 * kSec), "a deck wait after the boarding is not a second boarding");
        check(led.hour.boarded == 1 && led.hour.deck == 0, "boarded 1, none by deck");
        led.walkEnded(1, "plan replaced: x", 43 * kSec);
        check(!led.plan(1, "Aa", false, kNoRide, "fish toward Selbina", 44 * kSec).has_value(), "a plan while aboard is not a drop");
        check(led.land(1), "lands");
        check(!led.land(1), "lands once");
        check(led.hour.landed == 1 && led.hour.dropped == 0 && led.trips.empty(), "landed, nothing dropped, ledger empty");
    }

    // The walk is replaced and the next plan takes the same ferry: not a drop, not planned again.
    {
        RideLedger led;
        led.plan(2, "Bb", true, kMhaura, "camp toward Valkurm Dunes", 0);
        led.walkEnded(2, "plan replaced: camp Valkurm Dunes -> meet Selbina", 5 * kSec);
        led.walkEnded(2, "walk ended", 6 * kSec);
        check(!led.unboarded(2), "pending while no plan holds it");
        check(led.sweep(60 * kSec).empty(), "the sweep waits for the next plan");
        check(!led.plan(2, "Bb", true, kMhaura, "meet toward Selbina", 30 * kSec).has_value(), "the same ferry in the next plan: no drop");
        check(led.hour.planned == 1 && led.hour.kept == 1 && led.hour.dropped == 0, "planned stays 1, kept 1");
        check(led.unboarded(2), "the trip goes on");
        led.stage(2, "Bb", kMhaura, RideStage::Departure, false, 600 * kSec);
        check(led.hour.departure == 1 && led.hour.planned == 1, "its stages still count on the one trip");
    }

    // The walk is replaced and the next plan has no ferry: one drop line, with the first reason.
    {
        RideLedger led;
        led.plan(3, "Cc", true, kMhaura, "meet toward Selbina", 0);
        led.walkEnded(3, "plan replaced: meet Selbina -> fish East Sarutabaruta", 10 * kSec);
        led.walkEnded(3, "route failed: no path", 11 * kSec);
        const auto drop = led.plan(3, "Cc", false, kNoRide, "fish toward East Sarutabaruta", 22 * kSec);
        check(drop.has_value(), "a plan without the ferry drops the trip");
        check(drop && drop->ride == kMhaura && drop->name == "Cc", "the drop names the ride and the bot");
        check(drop && has(drop->text, "plan replaced: meet Selbina -> fish East Sarutabaruta"), "the first reason is kept");
        check(drop && has(drop->text, "trip meet toward Selbina"), "the trip label and goal");
        check(drop && has(drop->text, "reached: on the way to the departure zone"), "the ride phase");
        check(drop && has(drop->text, "12 s ago") && has(drop->text, "next plan: fish toward East Sarutabaruta"), "how long ago and what took over");
        check(led.hour.dropped == 1 && led.trips.empty(), "dropped 1, ledger empty");
    }

    // A plan that changes to another ride drops the first and plans the second.
    {
        RideLedger led;
        led.plan(4, "Dd", true, kMhaura, "meet toward Selbina", 0);
        led.stage(4, "Dd", kMhaura, RideStage::Waiting, false, 5 * kSec);
        const auto drop = led.plan(4, "Dd", true, kSelbina, "meet toward Mhaura", 9 * kSec);
        check(drop && has(drop->text, "plan changed") && has(drop->text, "reached: waiting at the dock"), "a changed plan says so, with the phase");
        check(drop && !has(drop->text, "s ago"), "no age when the walk had not ended");
        check(led.hour.planned == 2 && led.hour.dropped == 1 && led.unboarded(4), "the second ride is a new trip");
    }

    // No plan follows: the sweep drops it after the wait.
    {
        RideLedger led;
        led.plan(5, "Ee", true, kMhaura, "meet toward Selbina", 0);
        led.stage(5, "Ee", kMhaura, RideStage::Ticket, false, 5 * kSec);
        led.walkEnded(5, "walk ended by its caller", 10 * kSec);
        check(led.sweep(10 * kSec + kRidePendMs - 1).empty(), "not yet");
        const auto drops = led.sweep(10 * kSec + kRidePendMs);
        check(drops.size() == 1 && drops[0].name == "Ee", "one drop after the wait");
        check(!drops.empty() && has(drops[0].text, "walk ended by its caller") && has(drops[0].text, "reached: ticket in hand, walking to the dock") &&
                  has(drops[0].text, "no plan with it for 300 s"),
              "the sweep's line");
        check(led.hour.dropped == 1 && led.hour.bought == 0 && led.hour.ticket == 1, "a held ticket is in hand, not bought");
        check(led.trips.empty(), "gone");
    }

    // An open trip whose walk is alive is never swept as a drop; a row nothing touched is forgotten quietly.
    {
        RideLedger led;
        led.plan(6, "Ff", true, kMhaura, "meet toward Selbina", 0);
        check(led.sweep(kRidePendMs * 3).empty() && led.unboarded(6), "a live trip is not dropped by the sweep");
        check(led.sweep(kRideStaleMs).empty() && led.trips.empty() && led.hour.dropped == 0, "a stale row is forgotten without a line");
    }

    // A deck crossing: with a pending trip it is that trip's boarding; with none it is boarded but not planned.
    {
        RideLedger led;
        led.plan(7, "Gg", true, kMhaura, "pfollow toward Selbina", 0);
        led.stage(7, "Gg", kMhaura, RideStage::Waiting, false, 5 * kSec);
        led.walkEnded(7, "plan replaced: pfollow Selbina -> pfollow Valkurm Dunes", 6 * kSec);
        check(led.deck(7, "Gg", 8 * kSec), "the crossing made while re-planning is counted");
        check(!led.deck(7, "Gg", 9 * kSec), "once");
        check(led.hour.boarded == 1 && led.hour.deck == 1 && led.hour.planned == 1, "boarded 1 (1 by deck)");
        check(led.sweep(kRidePendMs + 10 * kSec).empty() && led.hour.dropped == 0, "a boarded trip is not a drop");
        check(led.land(7) && led.hour.landed == 1, "and it lands");

        check(led.deck(8, "Hh", 0), "a deck crossing with no trip is counted too");
        check(led.hour.boarded == 2 && led.hour.deck == 2 && led.hour.planned == 1, "boarded without being planned");
        check(led.land(8) && led.hour.landed == 2, "lands");
    }

    // A stage seen with no trip in the ledger starts one, so the funnel never shows a stage above planned.
    {
        RideLedger led;
        led.stage(9, "Ii", kSelbina, RideStage::Waiting, false, 0);
        check(led.hour.planned == 1 && led.hour.departure == 1 && led.hour.ticket == 1 && led.hour.waiting == 1, "the passed stages are counted");
        const auto hour = led.takeHour();
        check(hour.planned == 1 && led.hour.planned == 0, "takeHour hands the counts over and clears them");
        check(led.unboarded(9), "the trip itself stays open across the hour");
    }

    // A plan while boarded does not replace the trip, and the name is never "?".
    {
        RideLedger led;
        led.plan(10, "Jj", true, kMhaura, "meet toward Selbina", 0);
        check(led.board(10, "Jj", kMhaura, 5 * kSec), "boards before the next plan");
        check(!led.plan(10, "Jj", true, kSelbina, "meet toward Mhaura", 6 * kSec).has_value(), "a different ride while aboard is not a new trip");
        check(led.hour.planned == 1 && led.hour.dropped == 0 && led.aboard(10), "the boarded trip stays open");
        check(led.trips[10].ride == kMhaura && led.trips[10].name == "Jj", "the character name is kept, not ?");
        check(led.land(10) && led.hour.landed == 1 && led.trips.empty(), "it lands once, and the row is gone");
        led.plan(11, "", true, kMhaura, "meet toward Selbina", 0);
        check(led.trips.contains(11) && led.trips.at(11).name.empty(), "an empty name is stored empty, not as ?");
        check(led.deck(12, "", 0) && led.trips.at(12).name.empty(), "a deck crossing with no name is not ?");
    }

    // Logout or a handoff. Before boarding it is that, and the next plan does not keep or drop it.
    {
        RideLedger led;
        led.plan(13, "Kk", true, kMhaura, "meet toward Selbina", 0);
        led.stage(13, "Kk", kMhaura, RideStage::Ticket, false, 5 * kSec);
        led.walkEnded(13, "walk ended by its caller", 8 * kSec);
        const auto drop = led.leave(13, "walk ended by its caller (bot not on this map: logout or handoff)");
        check(drop.has_value() && drop->name == "Kk", "a logout before boarding is one line");
        check(drop && has(drop->text, "bot not on this map: logout or handoff") && !has(drop->text, "next plan"), "counted as the logout, not as the next plan");
        check(drop && has(drop->text, "trip meet toward Selbina") && has(drop->text, "reached: ticket in hand, walking to the dock"), "the trip and the phase");
        check(led.hour.dropped == 1 && led.hour.kept == 0 && led.trips.empty(), "dropped as the logout, row gone");
        check(!led.plan(13, "Kk", true, kMhaura, "meet toward Selbina", 30 * kSec).has_value(), "the next session's same ferry is not a kept trip");
        check(led.hour.planned == 2 && led.hour.kept == 0, "it is a new trip, not the old one continued");
    }

    // A logout with no pending reason, a boarded logout, a death, and a missing row.
    {
        RideLedger led;
        led.plan(14, "Ll", true, kMhaura, "pfollow toward Selbina", 0);
        const auto drop = led.leave(14, "walk ended by its caller (bot not on this map: logout or handoff)");
        check(drop && has(drop->text, "logout or handoff") && !has(drop->text, "walk ended by its caller;"), "a live trip is closed as the logout");
        check(!led.leave(14, "logout or handoff").has_value() && led.trips.empty(), "a second logout finds nothing");

        led.plan(15, "Mm", true, kMhaura, "meet toward Selbina", 0);
        check(led.board(15, "Mm", kMhaura, kSec), "aboard at logout");
        check(!led.leave(15, "walk ended by its caller (bot not on this map: logout or handoff)").has_value(), "a boarded logout is not a landing and not a drop line");
        check(led.hour.landed == 0 && led.hour.dropped == 1 && !led.aboard(15) && led.trips.empty(), "the boarded row is cleared");

        led.plan(16, "Nn", true, kSelbina, "meet toward Mhaura", 0);
        check(led.board(16, "Nn", kSelbina, kSec), "aboard at a death homepoint");
        led.discardAboard(16);
        check(led.hour.landed == 0 && !led.aboard(16), "a death does not count as landed");
        led.plan(17, "Oo", true, kMhaura, "meet toward Selbina", 0);
        led.discardAboard(17);
        check(led.unboarded(17), "discard leaves a trip that has not boarded");
    }

    // ---- FERRY_RIDE_FIX: the ship-zone change (41.5.76 Kowikiwo, Mhaura -> Ship bound for Selbina, zone 220) ----
    // Replay: plan with the ride, ticket, dock wait, then the zone change into the voyage zone. The ship zone has no
    // zone line, so the party meet's partyWalkOk is false there (partyRoutes = false).
    {
        constexpr bool kShipHasZoneLine = false;
        const auto replay = [](const bool fixOn, RideLedger& led) -> std::vector<bots::travelplan::RideDrop>
        {
            led.plan(30, "Kowikiwo", true, kMhaura, "party toward Selbina", 0);
            led.stage(30, "Kowikiwo", kMhaura, RideStage::Ticket, false, kSec);
            led.stage(30, "Kowikiwo", kMhaura, RideStage::Waiting, false, 2 * kSec);
            // Zone change into the voyage zone. The meet caller decides whether routeToZone still runs.
            const bool canWalk = kShipHasZoneLine || meetWalkOnVoyage(fixOn, true);
            if (canWalk)
            {
                // routeToZone -> runService: the ride hop is current and the bot is on the voyage: it boards.
                led.board(30, "Kowikiwo", kMhaura, 3 * kSec);
            }
            else
            {
                // dropPartyRoute -> endRoute -> eraseWalk -> noteRideWalkGone, still on the ship.
                if (rideWalkGoneBoarded(fixOn, led.unboarded(30), true))
                {
                    led.deck(30, "Kowikiwo", 3 * kSec);
                }
                else
                {
                    led.walkEnded(30, "walk ended by its caller", 3 * kSec);
                }
            }
            auto drops = led.sweep(3 * kSec + kRidePendMs + 27 * kSec);
            // The ship unloads at Selbina: ashore.
            if (rideShouldLand(led.aboard(30), true))
            {
                led.land(30);
            }
            return drops;
        };
        RideLedger off;
        const auto offDrops = replay(false, off);
        check(off.hour.boarded == 0 && off.hour.landed == 0, "switch off: the ship-zone change is not a boarding (41.5.76 funnel)");
        check(offDrops.size() == 1 && has(offDrops[0].text, "reached: waiting at the dock; no plan with it for 327 s"), "switch off: the 41.5.76 drop line");
        RideLedger on;
        const auto onDrops = replay(true, on);
        check(on.hour.waiting == 1 && on.hour.boarded == 1 && on.hour.landed == 1, "switch on: waiting -> boarded -> landed");
        check(onDrops.empty() && on.hour.dropped == 0, "switch on: no drop for the bot on the ship");
        check(!meetWalkOnVoyage(false, true), "switch off: the meet keeps its old partyWalkOk on a ship");
        check(!meetWalkOnVoyage(true, false), "on land the meet keeps partyWalkOk");
        check(!rideWalkGoneBoarded(true, false, true), "no unboarded trip: nothing to board");
        check(!rideWalkGoneBoarded(true, true, false), "a walk that ends on land before boarding stays pending");

        // A caller that still ends the walk on the ship (any other path): with the switch on that is a boarding.
        RideLedger other;
        other.plan(31, "Pp", true, kMhaura, "party toward Selbina", 0);
        other.stage(31, "Pp", kMhaura, RideStage::Waiting, false, kSec);
        if (rideWalkGoneBoarded(true, other.unboarded(31), true))
        {
            other.deck(31, "Pp", 2 * kSec);
        }
        check(other.aboard(31) && other.hour.boarded == 1 && other.hour.planned == 1, "ended on the ship: boarded once, not planned again");
        check(other.sweep(2 * kSec + kRidePendMs).empty(), "ended on the ship: no drop after five minutes");
        check(other.land(31) && other.hour.landed == 1, "ended on the ship: lands ashore");
    }

    // ---- The edge census ----
    {
        EdgeCensus census;
        census.offer(EdgeKind::Home);
        census.offer(EdgeKind::Home);
        census.offer(EdgeKind::Outpost);
        census.offer(EdgeKind::Count);
        census.plan(static_cast<std::uint8_t>(edgeBit(EdgeKind::Home) | edgeBit(EdgeKind::Outpost)), edgeBit(EdgeKind::Home));
        census.plan(0, 0);
        check(census.plans == 2, "two plans");
        check(census.edges[0] == 2 && census.offered[0] == 1 && census.won[0] == 1, "home point 2/1/1");
        check(census.edges[3] == 1 && census.offered[3] == 1 && census.won[3] == 0, "outpost 1/1/0");
        const auto line = census.take();
        check(has(line, "2 plans; home point 2/1/1, survival guide 0/0/0, warp spell 0/0/0, outpost 1/1/0, chocobo 0/0/0, ferry/airship 0/0/0"),
              "the hourly line");
        check(census.plans == 0 && census.edges[0] == 0, "take clears the hour");
        check(edgeBit(EdgeKind::Count) == 0, "no bit past the last kind");
    }

    // FERRY_RIDE_FIX (SMALLFIX): 41.5.79 Wemmiwammu boarded the Mhaura ferry at 15:45:39, "session is over" 15:47:32.
    {
        using namespace bots::travelplan;
        constexpr std::int64_t kMin = 60'000;
        constexpr std::uint16_t kShip = 220, kSelbina = 248;
        ShipTrack t;
        t = stepShipTrack(t, true, kShip, 0, 0, 0, 1 * kMin);
        check(shipEndHeld(true, t, true, kShip, 0, 0, 0, 1 * kMin, 1 * kMin), "on the ship: the session end waits");
        check(!shipEndHeld(false, t, true, kShip, 0, 0, 0, 1 * kMin, 1 * kMin), "switch off: ends on the ship as before");
        check(!shipEndHeld(true, t, true, kShip, 0, 0, 0, 30 * kMin, 30 * kMin), "30 min past the planned end: ends anyway");
        t = stepShipTrack(t, false, kSelbina, 10, 0, 10, 12 * kMin);
        check(t.landedMs == 12 * kMin && t.landZone == kSelbina, "the landing is stamped once");
        check(shipEndHeld(true, t, false, kSelbina, 10, 0, 10, 12 * kMin, 12 * kMin), "landed, still on the dock: waits");
        t = stepShipTrack(t, false, kSelbina, 15, 0, 15, 13 * kMin);
        check(t.landedMs == 12 * kMin && t.x == 10, "a later look keeps the landing spot");
        check(shipEndHeld(true, t, false, kSelbina, 15, 0, 15, 13 * kMin, 13 * kMin), "a few yalms off: still the dock");
        check(!shipEndHeld(true, t, false, kSelbina, 40, 0, 10, 13 * kMin, 13 * kMin), "walked off the dock: ends");
        check(!shipEndHeld(true, t, false, kSelbina, 10, 0, 10, 15 * kMin, 15 * kMin), "3 min on the dock: ends");
        check(!shipEndHeld(true, t, false, 249, 10, 0, 10, 13 * kMin, 13 * kMin), "zoned on from the dock: ends");
        check(!shipEndHeld(true, ShipTrack{}, false, kSelbina, 0, 0, 0, 1 * kMin, 1 * kMin), "never aboard: ends as before");
    }

    // SHIPHOLD: 41.5.80 Kowikiwo landed Selbina at the origin, moved to 17.0,-1.8,-51.2, "session is over" 8 s later.
    {
        using namespace bots::travelplan;
        constexpr std::int64_t  kMin = 60'000;
        constexpr std::uint16_t kShip = 220, kSelbina = 248, kValkurm = 103;
        check(!settledLook(false, 0, 0), "the zone origin is not a settled look");
        check(!settledLook(true, 17.0F, -51.2F), "a mid-zone look is not settled");
        check(settledLook(false, 17.0F, -51.2F), "the snapped spot is settled");
        ShipTrack t;
        t = stepShipTrack(t, true, kShip, 0, 0, 0, 1 * kMin, true);
        // Mid-zone (loc.zone null): no landing, still held.
        t = stepShipTrack(t, false, kSelbina, 0, 0, 0, 16 * kMin, settledLook(true, 0, 0));
        check(t.rode && t.landedMs == 0, "a mid-zone look does not start the landing");
        check(shipEndHeld(true, t, false, kSelbina, 0, 0, 0, 16 * kMin, 16 * kMin), "mid-zone after the ride: held");
        // The origin look before the snap.
        t = stepShipTrack(t, false, kSelbina, 0, 0, 0, 16 * kMin, settledLook(false, 0, 0));
        check(t.landedMs == 0, "an origin look does not start the landing");
        check(shipEndHeld(true, t, false, kSelbina, 0, 0, 0, 16 * kMin, 16 * kMin), "at the origin: held");
        // The snap to 17.0,-1.8,-51.2 (54 y from the origin): the first settled look is the landing.
        const std::int64_t land = 16 * kMin + 1000;
        t = stepShipTrack(t, false, kSelbina, 17.0F, -1.8F, -51.2F, land, settledLook(false, 17.0F, -51.2F));
        check(t.landedMs == land && t.x == 17.0F && t.z == -51.2F, "the landing spot is the first settled look");
        check(shipEndHeld(true, t, false, kSelbina, 17.0F, -1.8F, -51.2F, land, land), "origin then the snap: still held");
        check(shipEndHeld(true, t, false, kSelbina, 17.0F, -1.8F, -51.2F, land + 8000, land + 8000), "8 s on the snap spot: held");
        check(!shipEndHeld(true, t, false, kSelbina, 42.0F, -1.8F, -51.2F, land + 20'000, land + 20'000), "25 y from the landing: released");
        check(!shipEndHeld(true, t, false, kSelbina, 17.0F, -1.8F, -51.2F, land + 3 * kMin, land + 3 * kMin), "3 min on the dock: released");
        check(!shipEndHeld(true, t, false, kValkurm, 0, 0, 0, land + 20'000, land + 20'000), "zone change after the landing: released");
        check(!shipEndHeld(true, t, false, kSelbina, 17.0F, -1.8F, -51.2F, 30 * kMin, land + 1000), "the 30-min cap still ends it");
        // A later mid-zone look keeps the landing.
        const auto kept = stepShipTrack(t, false, kValkurm, 0, 0, 0, land + 30'000, false);
        check(kept.landedMs == land && kept.landZone == kSelbina, "an unsettled look keeps the landing");
        ShipTrack never;
        never = stepShipTrack(never, false, kSelbina, 0, 0, 0, 1 * kMin, false);
        check(!shipEndHeld(true, never, false, kSelbina, 0, 0, 0, 1 * kMin, 1 * kMin), "never aboard, at the origin: ends as before");
    }

    // SHIPHOLD fix round: a jump inside the settle window moves the landing spot; the 3-min clock does not restart.
    {
        using namespace bots::travelplan;
        constexpr std::int64_t  kMin = 60'000;
        constexpr std::uint16_t kShip = 220, kSelbina = 248, kValkurm = 103;
        ShipTrack t;
        t = stepShipTrack(t, true, kShip, 1, 0, 1, 1 * kMin);
        const std::int64_t land = 10 * kMin;
        t = stepShipTrack(t, false, kSelbina, 17.0F, -1.8F, -51.2F, land); // A
        // +2 s: the server moves it 54 y (to the dock side); read before the step it would look like a walk.
        check(!shipEndHeld(true, t, false, kSelbina, 32.5F, -2.5F, 0.0F, land, land + 2000), "54 y jump before the restamp reads off the dock");
        t = stepShipTrack(t, false, kSelbina, 32.5F, -2.5F, 0.0F, land + 2000);
        check(t.landedMs == land && t.x == 32.5F && t.z == 0.0F, "the settle window restamps the spot, not the clock");
        check(shipEndHeld(true, t, false, kSelbina, 32.5F, -2.5F, 0.0F, land, land + 2000), "landing at A, jump 54 y at +2 s: held");
        // +20 s: past the window, a walk no longer moves the spot.
        t = stepShipTrack(t, false, kSelbina, 57.5F, -2.5F, 0.0F, land + 20'000);
        check(t.x == 32.5F, "after 15 s the spot stays");
        check(!shipEndHeld(true, t, false, kSelbina, 57.5F, -2.5F, 0.0F, land, land + 20'000), "walk 25 y from the new spot at +20 s: released");
        check(shipReleaseWhy(t, kSelbina, land, land + 20'000) == ShipRelease::OffDock, "reason: off the dock");
        check(shipReleaseText(ShipRelease::OffDock, 25.0F, 20'000) == "off the dock 25 y (20 s after landing)", "off-dock text");
        check(shipEndHeld(true, t, false, kSelbina, 32.5F, -2.5F, 0.0F, land, land + 2 * kMin), "2 min on the dock: held");
        check(!shipEndHeld(true, t, false, kSelbina, 32.5F, -2.5F, 0.0F, land, land + 3 * kMin), "3 min from the first stamp: released");
        check(shipReleaseWhy(t, kSelbina, land, land + 3 * kMin) == ShipRelease::DockTime, "reason: 3 min on the dock");
        check(shipReleaseText(ShipRelease::DockTime, 0, 3 * kMin) == "3 min on the dock (180 s after landing)", "dock-time text");
        check(shipReleaseWhy(t, kValkurm, land, land + 30'000) == ShipRelease::ZoneChange, "reason: zone change");
        check(shipReleaseText(ShipRelease::ZoneChange, 0, 30'000) == "zone change (30 s after landing)", "zone-change text");
        check(shipReleaseWhy(t, kSelbina, 30 * kMin, land + 1000) == ShipRelease::Cap, "reason: cap");
        check(shipReleaseText(ShipRelease::Cap, 0, -1) == "cap (not landed)", "cap text, never landed");
    }

    // SHIPHOLD2: 41.5.83 Popolato landed Selbina 06:06:10 (snapped to 21.4,0.9,-70.8); the end came due at +41 s.
    {
        using namespace bots::travelplan;
        constexpr std::int64_t  kMin = 60'000;
        constexpr std::uint16_t kSelbina = 248;
        const std::int64_t      land = (6 * 60 + 6) * kMin + 10'000;
        const LandStamp         stamp{ land, kSelbina, 21.4F, 0.9F, -70.8F };
        const std::int64_t      due  = land + 41'000;
        ShipTrack t = seedShipTrack(ShipTrack{}, stamp, due);
        check(t.rode && t.landedMs == land && t.landZone == kSelbina && t.x == 21.4F, "a landing 41 s before the due end seeds the track");
        t = stepShipTrack(t, false, kSelbina, 21.4F, 0.9F, -70.8F, due, true);
        check(t.landedMs == land && t.x == 21.4F, "past the settle window the step keeps the spot");
        check(shipEndHeld(true, t, false, kSelbina, 21.4F, 0.9F, -70.8F, 0, due), "Popolato standing still at +41 s: held");
        check(!shipEndHeld(true, t, false, kSelbina, 46.4F, 0.9F, -70.8F, 5000, due + 5000), "walks 25 y: released");
        check(shipReleaseWhy(t, kSelbina, 5000, due + 5000) == ShipRelease::OffDock, "reason: off the dock");
        check(!shipEndHeld(true, t, false, kSelbina, 21.4F, 0.9F, -70.8F, 3 * kMin - 41'000, land + 3 * kMin), "3 min after the landing: released");
        check(shipReleaseWhy(t, kSelbina, 3 * kMin - 41'000, land + 3 * kMin) == ShipRelease::DockTime, "reason: 3 min on the dock");
        const auto stale = seedShipTrack(ShipTrack{}, stamp, land + 3 * kMin);
        check(!stale.rode && !shipEndHeld(true, stale, false, kSelbina, 21.4F, 0.9F, -70.8F, 0, land + 3 * kMin), "a landing 3 min old: ends as before");
        check(!seedShipTrack(ShipTrack{}, LandStamp{}, due).rode, "no landing: no seed");
        ShipTrack rode;
        rode.rode = true;
        check(seedShipTrack(rode, stamp, due).landedMs == 0, "a track that saw the ride is not reseeded");
        const auto origin = seedShipTrack(ShipTrack{}, LandStamp{ land, kSelbina, 0, 0, 0 }, due);
        check(origin.rode && origin.landedMs == 0, "an origin stamp seeds the ride, not the landing");
    }

    // SHIPHOLD3: 41.5.84 Ranelin landed Selbina 08:39:45; first look after that once free was 08:52:41 (775 s) on the
    // zone change into Konschtat. The hold never held past 3 min: the looks stopped (not free), the line misnamed it.
    {
        using namespace bots::travelplan;
        constexpr std::int64_t  kMin = 60'000;
        constexpr std::uint16_t kShip = 220, kSelbina = 248, kKonschtat = 108;
        const std::int64_t      land = (8 * 60 + 39) * kMin + 45'000;
        ShipTrack t;
        t = stepShipTrack(t, true, kShip, 1, 0, 1, land - 7 * kMin);
        t = stepShipTrack(t, false, kSelbina, 21.4F, 0.9F, -70.8F, land);
        check(shipEndHeld(true, t, false, kSelbina, 21.4F, 0.9F, -70.8F, 8 * kMin, land + 3 * kMin - 1000), "2:59 on the dock: held");
        check(!shipEndHeld(true, t, false, kSelbina, 21.4F, 0.9F, -70.8F, 8 * kMin, land + 3 * kMin), "3:00 on the dock: released");
        check(!shipEndHeld(true, t, false, kSelbina, 21.4F, 0.9F, -70.8F, 20 * kMin, land + 775'000), "775 s in Selbina: not held");
        check(!shipEndHeld(true, t, false, kKonschtat, 100, 0, 100, 20 * kMin, land + 775'000), "775 s in Konschtat: not held");
        const auto why = shipReleaseWhy(t, kKonschtat, 20 * kMin, land + 775'000);
        check(why == ShipRelease::DockTime, "3 min ashore is named ahead of the zone change");
        check(shipReleaseText(why, 0, 775'000, 771'000) == "3 min on the dock (775 s after landing, last look 771 s before)", "the gap is in the line");
        check(shipReleaseText(ShipRelease::OffDock, 25.0F, 20'000, 500) == "off the dock 25 y (20 s after landing)", "a tick gap is not shown");
        check(shipReleaseWhy(t, kKonschtat, 20 * kMin, land + 30'000) == ShipRelease::ZoneChange, "a zone change inside 3 min is still a zone change");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
