// S415 R51d: gather intent, farm route hold, unblock grant ledger and quantities (bot_unblock.h). Not part of the xi_map build.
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
    holds.hold(7, 100, t0 + ub::kFarmRouteHold);
    check(holds.held(7, 100, t0), "held zone");
    check(!holds.held(7, 101, t0), "other zone not held");
    check(!holds.held(8, 100, t0), "other bot not held");
    check(holds.held(7, 100, t0 + 29min), "still held at 29 min");
    check(!holds.held(7, 100, t0 + 30min), "released at 30 min");
    check(holds.size() == 0, "release erases the row");
    holds.hold(1, 1, t0 + 1min);
    holds.hold(2, 2, t0 + 10min);
    holds.prune(t0 + 5min);
    check(holds.size() == 1, "prune drops the expired row only");
    holds.hold(0xFFFFFFFFu, 0xFFFF, t0 + 1min);
    check(holds.held(0xFFFFFFFFu, 0xFFFF, t0) && !holds.held(0xFFFFFFFFu, 0xFFFE, t0), "key keeps charId and zone apart at the edges");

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

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
