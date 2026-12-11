// The claim decisions camp_claims_test.cc does not call by name.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/claims_decide_test.cc -o /tmp/claims_decide_test && /tmp/claims_decide_test

#include "bot_camp_claims.h"

#include <iostream>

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
    using namespace bots;

    // The store key is the one the caller already chose. A second lookup is not a key.
    check(partyClaimOwner(42, 99) == 42 && partyClaimOwner(0, 99) == 0, "the party claim stays on the caller's key");

    // 0 keeps the hold. A failed claim releases the store key.
    check(commitReleaseKey(42, true) == 0 && commitReleaseKey(42, false) == 42, "claimed keeps the hold, a miss releases the store key");
    check(commitReleaseKey(0, false) == 0, "a store key of 0 releases nothing");

    // A stay with no spot wipes. Any other confirmed spot is reclaimed. A match stays.
    check(stoodFix(0, 0) == StoodFix::Wipe && stoodFix(7, 0) == StoodFix::Wipe, "a stay with no spot wipes");
    check(stoodFix(0, 7) == StoodFix::Reclaim && stoodFix(8, 7) == StoodFix::Reclaim, "a confirmed spot that is not the stay is reclaimed");
    check(stoodFix(7, 7) == StoodFix::Match, "the confirmed spot is the stay");

    // alreadyHeld is an earlier tick, including one whose leader is zoning. It is not a new refusal.
    check(deadMarkAfterRefuse(true) == DeadMarkStep::TryAnother, "a leader online tries another spot");
    check(deadMarkAfterRefuse(false) == DeadMarkStep::Halt, "no leader: the walk does not continue");
    check(deadMarkAfterRefuse(true, true) == DeadMarkStep::Held && deadMarkAfterRefuse(false, true) == DeadMarkStep::Held,
          "a hold from an earlier tick is kept, online or not");

    // The walk record is rewritten only when this key already has a camp walk or an outing.
    check(deadMarkAim(false, false) == DeadAim::ClaimOnly, "nobody walking: claim only");
    check(deadMarkAim(true, false) == DeadAim::Aim && deadMarkAim(false, true) == DeadAim::Aim, "a walk or an outing aims the replacement");

    // Off to on has to be visible this tick. On to off waits for the end-of-tick sweep. A match does nothing.
    check(featureSyncOnClaim(false, false) == FeatureSync::None && featureSyncOnClaim(true, true) == FeatureSync::None, "the machine already matches the switch");
    check(featureSyncOnClaim(false, true) == FeatureSync::Now, "off to on: sync now");
    check(featureSyncOnClaim(true, false) == FeatureSync::Defer, "on to off: defer to the sweep");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
