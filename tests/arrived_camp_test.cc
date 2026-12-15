// ARRIVED_CAMP_CAP: present-members threshold, invite reach, the 20-minute edge, and the fix-round bar.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/arrived_camp_test.cc -o /tmp/arrived_camp_test && /tmp/arrived_camp_test

#include "bot_arrived.h"
#include "bot_pull_cap.h"

#include <iostream>
#include <string>
#include <vector>

namespace
{

int failed = 0;

void check(const bool ok, const std::string& what)
{
    if (!ok)
    {
        std::cerr << "FAIL " << what << "\n";
        ++failed;
    }
}

// partyReady's rule, the gate in front of autoCamp: every member in the leader's zone, close, and healthy.
// Yelika arrived 3 of 6; the three still on the road fail this, so no Pull is created.
struct Close
{
    bool zone{};
    bool near{};
    int  hp{ 100 };
};

auto everyMemberClose(const std::vector<Close>& members) -> bool
{
    for (const auto& one : members)
    {
        if (!one.zone || !one.near || one.hp < 70)
        {
            return false;
        }
    }
    return !members.empty();
}

} // namespace

int main()
{
    using bots::arrived::atSpotNeed;
    using bots::arrived::dropNoPullRow;
    using bots::arrived::inviteOk;
    using bots::arrived::kNoPullMs;
    using bots::arrived::kSpotDrift;
    using bots::arrived::kStampGapMs;
    using bots::arrived::noPullAgeMs;
    using bots::arrived::noPullDropDue;
    using bots::arrived::postArrival;
    using bots::arrived::presentBar;
    using bots::arrived::pullerOk;
    using bots::arrived::pullWithPresent;
    using bots::arrived::sizeByPresent;
    using bots::arrived::skipFarHold;
    using bots::arrived::spotNearEnough;
    using bots::arrived::stepNoPull;
    using bots::arrived::unnamedPuller;

    check(atSpotNeed(1) == 1 && atSpotNeed(2) == 2 && atSpotNeed(3) == 3 && atSpotNeed(6) == 3 && atSpotNeed(0) == 1, "need");

    // The reported shape: 3 of 6 at the spot, 3 in other zones. The old gate refuses.
    // The new one camps only when a healer is among the three. Three damage dealers wait.
    const std::vector<Close> yelika = { { true, true, 100 }, { true, true, 100 }, { true, true, 90 }, { false, false, 100 }, { false, false, 100 }, { false, false, 80 } };
    check(!everyMemberClose(yelika), "old gate refuses 3 of 6");
    check(!pullWithPresent(false, true, false, 6, 3, true), "off: 3 of 6 does not open a pull");
    check(pullWithPresent(true, true, false, 6, 3, true), "on: 3 of 6 with a healer opens a pull");
    check(!pullWithPresent(true, true, false, 6, 3, false), "on: 3 of 6 with no healer waits");
    check(!pullWithPresent(true, true, false, 6, 2, true), "on: 2 of 6 waits");
    check(pullWithPresent(true, true, false, 6, 4, true), "on: 4 of 6 with a healer opens a pull");
    check(!pullWithPresent(true, true, false, 6, 5, false), "on: 5 of 6 with the healer away waits");
    check(!pullWithPresent(true, false, false, 6, 6, true), "not arrived: no pull from this rule");
    check(!pullWithPresent(true, true, true, 6, 6, true), "real player party does not open a pull");

    check(!pullWithPresent(true, true, false, 2, 1, true) && pullWithPresent(true, true, false, 2, 2, true), "duo needs both, and a healer");
    check(!pullWithPresent(true, true, false, 2, 2, false), "duo with no healer waits");
    check(pullWithPresent(true, true, false, 1, 1, true), "solo healer needs itself");
    check(!pullWithPresent(true, true, false, 1, 1, false), "solo with no healer waits");
    check(!pullWithPresent(true, true, false, 0, 0, true), "empty party");

    check(presentBar(6, 4, true) && presentBar(6, 3, true) && !presentBar(6, 3, false) && !presentBar(6, 2, true), "healer bar");

    // Scope: the skip runs only for the post-arrival pull. An established camp keeps today's hold.
    check(postArrival(true, true, false, true, false, false, false), "post-arrival");
    check(!postArrival(true, true, false, true, true, false, false), "ordered camp is not this arrival");
    check(!postArrival(true, true, false, true, false, true, false), "mission pull is not this arrival");
    check(!postArrival(true, true, true, true, false, false, false), "a farm is not this arrival");
    check(!postArrival(true, true, false, false, false, false, false), "alliance refill (no camp average) is not this arrival");
    check(!postArrival(true, true, false, true, false, false, true), "real player party is not this arrival");
    check(!postArrival(false, true, false, true, false, false, false), "off: not this arrival");

    // Far members do not hold the pull once the healer bar is met. A real player's party still waits.
    // An established camp (arrived state false) does not take this skip, healer or not.
    check(skipFarHold(true, true, false, true, 6, 3, true), "away bot skipped at 3 with a healer");
    check(!skipFarHold(true, true, false, true, 6, 3, false), "away bot holds when no healer is here");
    check(!skipFarHold(true, true, false, true, 6, 5, false), "healer walking back: the party waits");
    check(!skipFarHold(true, true, false, true, 6, 2, true), "away bot holds at 2");
    check(!skipFarHold(true, true, true, true, 6, 6, true), "real player party waits");
    check(!skipFarHold(true, true, false, false, 6, 6, true), "same zone is not a far hold");
    check(!skipFarHold(false, true, false, true, 6, 6, true), "off: far hold stays");
    check(!skipFarHold(true, false, false, true, 6, 5, true), "established camp does not skip");

    // Invites after arrival: same zone, or a walk inside the hop cap when parties walk.
    // MOVE_PARTY off warps, so a far invite is not refused here. Off and not-yet-arrived stay on today's path.
    check(inviteOk(false, true, false, true, false), "off: a far invite is not refused here");
    check(inviteOk(true, false, false, true, false), "not arrived: today's invites");
    check(inviteOk(true, true, true, true, false), "arrived: same zone");
    check(inviteOk(true, true, false, true, true), "arrived, walking: inside the hop cap");
    check(!inviteOk(true, true, false, true, false), "arrived, walking: over the hop cap");
    check(inviteOk(true, true, false, false, false), "arrived, MOVE_PARTY off: a far invite is not refused here");

    check(!noPullDropDue(true, true, false, kNoPullMs - 1, true), "19:59.999 no drop");
    check(noPullDropDue(true, true, false, kNoPullMs, true), "20:00 drops");
    check(noPullDropDue(true, true, false, kNoPullMs + 60'000, true), "past 20 min drops");
    check(!noPullDropDue(false, true, false, kNoPullMs, true), "off: no drop");
    check(!noPullDropDue(true, false, false, kNoPullMs, true), "not arrived: no drop");
    check(!noPullDropDue(true, true, true, kNoPullMs * 2, true), "a Pull: no drop");
    check(!noPullDropDue(true, true, false, kNoPullMs, false), "fighting, resting or raising: no drop");

    // The rank winner may be a far or dead bot. Naming them opens a Pull that never runs and clears the drop clock.
    check(pullerOk(false, false, false, false), "off: today's puller");
    check(pullerOk(true, true, true, true), "on: alive at the spot");
    check(!pullerOk(true, false, true, true), "on: another zone cannot pull");
    check(!pullerOk(true, true, false, true), "on: a dead bot cannot pull");
    check(!pullerOk(true, true, true, false), "on: in the zone but not at the spot");
    check(!unnamedPuller(false, false, false), "off: a puller is still named");
    check(unnamedPuller(true, false, false), "on: far winner and nobody at the spot");
    check(!unnamedPuller(true, false, true), "on: someone at the spot is named instead");
    check(!unnamedPuller(true, true, false), "on: the winner is already here");

    // An unwalkable table center leaves the leader outside the drift. That must not become a Pull.
    check(!spotNearEnough(true, kSpotDrift + 1.0f), "table spot past the drift");
    check(spotNearEnough(true, kSpotDrift), "table spot on the drift");
    check(spotNearEnough(false, kSpotDrift + 20.0f), "no table spot: the recruit point can open");

    // Present-count sizing. The far healer is level 24; three at camp average 20; the whole party averages 21.
    // Off, and an established camp: the window is the whole party's. On for this arrival: the short cap from 20.
    const auto whole = bots::pullcap::pullLevelsBase(24, 6, 21, false, 3, 20, false, false);
    const auto here  = bots::pullcap::pullLevelsBase(24, 6, 21, false, 3, 20, false, false, std::nullopt, true, false, true);
    const auto local = bots::pullcap::pullLevelsBase(24, 6, 21, true, 3, 20, false, false);
    check(whole.level == 24 && whole.toughest == 2, "off: sized from the whole party");
    check(here.level == 20 && here.toughest == 0 && here.shortCapped, "on: sized from who is present");
    check(here.level + here.toughest <= local.level + local.toughest, "present sizing does not raise the local-first window");
    check(!sizeByPresent(false, true) && !sizeByPresent(true, false) && sizeByPresent(true, true), "sizing only for this arrival");

    // The 20-minute row. A gap, another party, or another zone starts it over. Switch off, not leader, or no party drops it.
    auto stamp = stepNoPull({}, true, 7, 104, 1'000);
    check(stamp.sinceMs == 1'000 && noPullAgeMs(stamp, 1'000 + kNoPullMs) == kNoPullMs, "clock runs");
    stamp = stepNoPull(stamp, true, 7, 104, 1'000 + kStampGapMs);
    check(stamp.sinceMs == 1'000, "a short gap keeps the clock");
    const auto gapAt = stamp.seenMs + kStampGapMs + 1;
    stamp = stepNoPull(stamp, true, 7, 104, gapAt);
    check(stamp.sinceMs == gapAt && noPullAgeMs(stamp, gapAt) == 0, "a gap restarts the clock");
    stamp = stepNoPull(stamp, true, 8, 104, gapAt + 1'000);
    check(stamp.sinceMs == gapAt + 1'000, "another party restarts the clock");
    stamp = stepNoPull(stamp, true, 8, 109, gapAt + 2'000);
    check(stamp.sinceMs == gapAt + 2'000, "another zone restarts the clock");
    stamp = stepNoPull(stamp, false, 8, 109, gapAt + 3'000);
    check(stamp.sinceMs == 0 && stamp.seenMs == 0, "not active clears the clock");
    check(dropNoPullRow(false, true, true), "switch off drops the row");
    check(dropNoPullRow(true, false, true), "not the leader drops the row");
    check(dropNoPullRow(true, true, false), "no party drops the row");
    check(!dropNoPullRow(true, true, true), "the leader keeps the row");

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "arrived_camp_test ok\n";
    return 0;
}
