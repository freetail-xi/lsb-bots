// CAMP_STALL_GUARD: the camp-stall decisions (bot_camp_stall.h) and the idle line's noLook (bot_idle_party.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camp_stall_test.cc -o /tmp/camp_stall_test && /tmp/camp_stall_test

#include "bot_camp_stall.h"
#include "bot_idle_party.h"

#include <iostream>
#include <span>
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

using bots::campstall::Member;
using bots::campstall::inZoneCapFails;
using bots::campstall::kNoLookMs;
using bots::campstall::lookStale;
using bots::campstall::lookStampWhileBusy;
using bots::campstall::lookWhy;
using bots::campstall::pullerStale;
using bots::campstall::replaceStalePuller;
using bots::campstall::settleInZoneCap;
using bots::idleparty::Facts;
using bots::idleparty::State;
using bots::idleparty::classify;

auto one(const Member& member) -> std::span<const Member>
{
    return std::span<const Member>(&member, 1);
}
} // namespace

int main()
{
    const Member live{ 1, true, false, true };
    const Member dead{ 1, false, false, true };
    const Member zoning{ 1, true, true, true };
    const Member away{ 1, true, false, false };
    const Member other{ 2, true, false, true };

    check(pullerStale(0, one(live)), "puller 0 is stale");
    check(pullerStale(1, {}), "puller missing from the party is stale");
    check(pullerStale(9, one(other)), "puller id not in the party is stale");
    check(pullerStale(1, one(dead)), "dead puller is stale");
    check(pullerStale(1, one(zoning)), "zoning puller is stale");
    check(pullerStale(1, one(away)), "puller in another zone is stale");
    check(!pullerStale(1, one(live)), "live puller in the zone is not stale");
    {
        const std::vector<Member> party{ other, live };
        check(!pullerStale(1, party), "live puller among others is not stale");
    }

    check(lookWhy(0, one(live)) == "no puller", "why: no puller");
    check(lookWhy(9, one(live)) == "missing", "why: missing");
    check(lookWhy(1, one(dead)) == "dead", "why: dead");
    check(lookWhy(1, one(zoning)) == "zoning", "why: zoning");
    check(lookWhy(1, one(away)) == "other zone", "why: other zone");
    check(lookWhy(1, one(live)) == "no Waiting look", "why: present, no Waiting look");

    check(replaceStalePuller(true, true, false, false), "stale puller, bot party, not ordered: rename");
    check(!replaceStalePuller(true, true, true, false), "a party with a real player keeps its puller");
    check(!replaceStalePuller(true, true, false, true), "an ordered pull keeps its puller");
    check(!replaceStalePuller(true, false, false, false), "a live puller is not renamed");
    check(!replaceStalePuller(false, true, false, false), "switch off: a stale puller stays");

    const std::int64_t now = 1'000'000'000;
    const std::int64_t fight = 20 * kNoLookMs;
    const auto         during = lookStampWhileBusy(now, now - fight, true, true);
    check(during == now, "busy refreshes the look");
    check(!lookStale(now, during, 0, true), "the first tick after a long fight is not a 10 min drop");
    check(lookStale(now, lookStampWhileBusy(now, now - fight, false, true), 0, true), "not busy: an old look stays stale");
    check(lookStampWhileBusy(now, now - fight, true, false) == now - fight, "switch off: busy does not stamp");

    const auto failed = settleInZoneCap(true, true, true, true);
    check(failed.clearCampAvg && failed.headOutNow && !failed.markAtCamp, "in-zone failure: not at camp, head out now");
    const auto landed = settleInZoneCap(false, true, true, true);
    check(!landed.clearCampAvg && !landed.headOutNow && landed.markAtCamp, "a landing with the walk over still marks at camp");
    check(!settleInZoneCap(false, true, false, true).markAtCamp, "a walk still in progress is not an arrival");

    check(!lookStale(now, now - kNoLookMs, 0, true), "look exactly 10 min old: not stale");
    check(lookStale(now, now - kNoLookMs - 1, 0, true), "look 10 min and 1 ms old: stale");
    check(!lookStale(now, now - kNoLookMs + 1, 0, true), "look 1 ms under 10 min: not stale");
    check(!lookStale(now, now - kNoLookMs - 1, -1, true), "a pull out is not stale");
    check(!lookStale(now, now - kNoLookMs - 1, 0, false), "switch off: not stale");
    check(!lookStale(now, 0, 0, true), "no stamp and no anchor: not stale");
    check(!lookStale(now, 0, now - kNoLookMs, true), "no stamp, anchor exactly 10 min: not stale");
    check(lookStale(now, 0, now - kNoLookMs - 1, true), "no stamp, anchor older than 10 min: stale");
    check(!lookStale(now, now - 1000, now - kNoLookMs - 1, true), "a fresh stamp wins over an old anchor");
    check(!lookStale(now, now + 1, 0, true), "a stamp in the future is not stale");

    for (int bits = 0; bits < 16; ++bits)
    {
        const bool on      = (bits & 1) != 0;
        const bool capped  = (bits & 2) != 0;
        const bool arrived = (bits & 4) != 0;
        const bool inZone  = (bits & 8) != 0;
        const bool got     = inZoneCapFails(on, capped, arrived, inZone);
        const bool want    = on && capped && !arrived && inZone;
        check(got == want, std::string("in-zone cap ") + (on ? "on" : "off") + (capped ? " capped" : " open") + (arrived ? " arrived" : " short") +
                               (inZone ? " in zone" : " outside") + (want ? " fails" : " does not fail"));
    }

    {
        Facts camp;
        camp.hasCamp = true;
        camp.members = 6;
        camp.noLook  = "dead";
        const auto stalled = classify(camp);
        check(stalled.state == State::AtCamp && stalled.reason == "no puller look (dead)" && stalled.category == "no puller look",
              "at camp, noLook replaces unknown");
        camp.waitKey = "fight";
        check(classify(camp).reason == "fighting", "a hold beats no puller look");
        camp.waitKey.clear();
        camp.busy = "mission";
        check(classify(camp).reason == "leader busy (mission)", "leader busy beats no puller look");
        camp.busy.clear();
        camp.noLook.clear();
        check(classify(camp).reason == "unknown" && classify(camp).category == "unknown", "at camp, empty noLook stays unknown");
    }
    {
        Facts heading;
        heading.heading = true;
        heading.noLook  = "dead";
        check(classify(heading).reason == "on the way to camp", "noLook is not a heading line");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
