// S415 R51d: gather intent, farm route hold, unblock grant ledger and quantities (bot_unblock.h). Not part of the xi_map build.
// S415 R51e: intent arm limit, holds per origin zone, gap recipe, kit bait choice and quantity.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/r51d_test.cc -o /tmp/r51d_test && /tmp/r51d_test

#include "bot_unblock.h"

#include <chrono>
#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = {})
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace ub = bots::unblock;

int main()
{
    const Clock::time_point t0{ 1h };

    // 1. GATHER_INTENT steps.
    check(ub::intentStep(false, true, false, true) == ub::IntentStep::None, "switch off: the roll runs");
    check(ub::intentStep(true, false, false, false) == ub::IntentStep::None, "no intent: the roll runs");
    check(ub::intentStep(true, true, true, true) == ub::IntentStep::Expired, "expired beats a queued tool");
    check(ub::intentStep(true, true, false, true) == ub::IntentStep::Wait, "free tool still queued: wait");
    check(ub::intentStep(true, true, false, false) == ub::IntentStep::Gather, "tool landed: gather first");
    check(ub::kGatherIntentRecheck < 3min, "recheck is shorter than the 3-min activity gap");
    check(ub::kGatherIntentFor >= 15min, "intent outlives a short vendor trip");

    // 2. Farm stop text and route holds.
    check(std::string(ub::farmWalkStopText(true)) == "no path", "loaded zone, failed road: no path");
    check(std::string(ub::farmWalkStopText(false)) == "zone unloaded", "unloaded zone keeps its text");
    ub::FarmRouteHolds<Clock::time_point> holds;
    holds.hold(7, 230, 100, t0 + ub::kFarmRouteHold);
    check(holds.held(7, 230, 100, t0), "held zone");
    check(!holds.held(7, 230, 101, t0), "other zone not held");
    check(!holds.held(8, 230, 100, t0), "other bot not held");
    check(!holds.held(7, 231, 100, t0), "R51e: from another zone the hold does not apply");
    check(holds.held(7, 230, 100, t0 + 29min), "still held at 29 min");
    check(!holds.held(7, 230, 100, t0 + 30min), "released at 30 min");
    check(holds.size() == 0, "release erases the row");
    holds.hold(1, 1, 1, t0 + 1min);
    holds.hold(2, 2, 2, t0 + 10min);
    holds.prune(t0 + 5min);
    check(holds.size() == 1, "prune drops the expired row only");
    holds.hold(0xFFFFFFFFu, 0xFFFF, 0xFFFF, t0 + 1min);
    check(holds.held(0xFFFFFFFFu, 0xFFFF, 0xFFFF, t0) && !holds.held(0xFFFFFFFFu, 0xFFFF, 0xFFFE, t0) &&
              !holds.held(0xFFFFFFFFu, 0xFFFE, 0xFFFF, t0) && !holds.held(0xFFFFFFFEu, 0xFFFF, 0xFFFF, t0),
          "key keeps charId, origin and zone apart at the edges");
    holds.hold(3, 0, 5, t0 + 1min);
    check(!holds.held(3, 5, 0, t0), "R51e: origin and zone are not swapped");

    // 2b. R51e: intent arming. A vendor trip arms once per 30 min; a new free tool always.
    const Clock::time_point never{};
    check(ub::intentMayArm(false, never, t0), "first vendor trip arms");
    check(!ub::intentMayArm(false, t0, t0 + 5min), "a failed trip's re-pick does not re-arm (no tool-trip loop)");
    check(!ub::intentMayArm(false, t0, t0 + 29min), "not before 30 min");
    check(ub::intentMayArm(false, t0, t0 + 30min), "re-arms after 30 min");
    check(ub::intentMayArm(true, t0, t0 + 1min), "a newly queued free tool always arms (gFreeTools caps it at 6 h)");

    // 3. Grant ledger.
    ub::GrantLedger<Clock::time_point> ledger;
    check(ledger.due(5, ub::GrantKind::CraftMaterial, t0), "first craft grant due");
    ledger.stamp(5, ub::GrantKind::CraftMaterial, t0);
    check(!ledger.due(5, ub::GrantKind::CraftMaterial, t0 + 29min), "craft grant waits 30 min");
    check(ledger.due(5, ub::GrantKind::CraftMaterial, t0 + 30min), "craft grant due again at 30 min");
    check(ledger.due(5, ub::GrantKind::FishingKit, t0), "kinds are separate");
    ledger.stamp(5, ub::GrantKind::FishingKit, t0);
    check(!ledger.due(5, ub::GrantKind::FishingKit, t0 + 5h), "kit waits 6 h");
    check(ledger.due(5, ub::GrantKind::FishingKit, t0 + 6h), "kit due at 6 h");
    check(ledger.due(6, ub::GrantKind::FishingKit, t0), "per charId");
    check(ledger.due(5, ub::GrantKind::Artifact, t0), "artifact grant is its own kind");
    ledger.stamp(5, ub::GrantKind::Artifact, t0);
    check(!ledger.due(5, ub::GrantKind::Artifact, t0 + 29min), "artifact grant waits 30 min");
    check(ledger.due(5, ub::GrantKind::Artifact, t0 + 30min), "artifact grant due at 30 min");
    check(ledger.due(5, ub::GrantKind::CraftMaterial, t0 + 30min), "an artifact stamp does not hold the craft grant");

    // 4. Quantities.
    check(ub::craftGrantQty(2, 0) == 2, "recipe uses 2, holds 0: 2");
    check(ub::craftGrantQty(3, 1) == 2, "uses 3, holds 1: 2");
    check(ub::craftGrantQty(0, 0) == 1, "unknown use: 1");
    check(ub::craftGrantQty(1, 4) == 1, "already holds enough: still 1 (the pick saw a gap)");
    const auto both = ub::fishingKitNeed(false, 0);
    check(both.rod && both.bait, "no rod, no bait: both");
    const auto rodOnly = ub::fishingKitNeed(false, 30);
    check(rodOnly.rod && !rodOnly.bait, "bait held: rod only");
    const auto baitOnly = ub::fishingKitNeed(true, 0);
    check(!baitOnly.rod && baitOnly.bait, "rod held: bait only");
    const auto none = ub::fishingKitNeed(true, 1);
    check(!none.rod && !none.bait, "both held: nothing");
    check(ub::kKitBait == 12, "one bait stack, kBaitStock");

    // 5. R51e: kit bait quantity and choice, gap recipe.
    check(ub::kitBaitQty(1) == 1, "a lure (stack 1): 1, logged as x1");
    check(ub::kitBaitQty(12) == 12 && ub::kitBaitQty(99) == 12, "stackable bait: 12");
    check(ub::kitBaitQty(0) == 1, "unknown stack: 1");
    check(ub::kitBait(17000, true, 17002) == 17000, "guide bait usable: that bait");
    check(ub::kitBait(17000, false, 17002) == 0, "guide bait unusable: no substitute (the guide would reject it)");
    check(ub::kitBait(0, false, 17002) == 17002, "no named bait: the fallback");
    struct R
    {
        unsigned id{};
    };
    const R none0{}, cook{ 11 }, gen{ 22 };
    check(ub::gapRecipeOf(gen, none0) == &gen, "generic branch: the gap's recipe, not the empty pick recipe");
    check(ub::gapRecipeOf(gen, cook) == &gen, "cook pick + second-craft gap: the gap's recipe");
    check(ub::gapRecipeOf(none0, cook) == &cook, "no gap recipe: the pick's recipe");
    check(ub::gapRecipeOf(none0, none0) == nullptr, "neither: null");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
