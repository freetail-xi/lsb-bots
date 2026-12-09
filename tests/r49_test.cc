// S415 R49: the head-out hold on a landing (bot_party_local.h headOutHoldMs), the aggressive-mob-beside-the-target rule
// (bot_party_ready.h aggroBesideRefuses), the last leg (bot_camp_reach.h lastLegExtends) and the stuck camp point
// (StuckSpots / nextOpenSpot). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/r49_test.cc -o /tmp/r49_test && /tmp/r49_test

#include "bot_camp_reach.h"
#include "bot_party_local.h"
#include "bot_party_ready.h"

#include <cstdint>
#include <iostream>
#include <utility>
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

constexpr std::int64_t kSec = 1000;
constexpr std::int64_t kMin = 60 * kSec;

} // namespace

int main()
{
    using namespace bots;

    // ---- Item 1: the head-out hold ----
    {
        using partylocal::headOutHoldMs;
        // 41.5.31: Isaure headed out 41 s after the Valkurm zone-in, Goldeth 2.4 min after.
        check(headOutHoldMs(true, true, 41 * kSec) == partylocal::kReturnDoorMs - 41 * kSec + 1, "1: on a landing 41 s after the zone-in -> waits the rest");
        check(headOutHoldMs(true, true, 144 * kSec) > 0, "1: on a landing 2.4 min after -> waits");
        check(headOutHoldMs(true, true, 6 * kMin) == 0, "1: on a landing 6 min after -> goes");
        check(headOutHoldMs(false, true, 41 * kSec) == 0, "1: not on a landing -> goes");
        check(headOutHoldMs(true, false, 0) == 0, "1: no zone-in stamp -> goes (the door rule alone)");
        // The hold ends where the door opens: the planner refuses while ago <= kReturnDoorMs.
        const std::int64_t ago = 100 * kSec;
        const auto         wait = headOutHoldMs(true, true, ago);
        check(partylocal::landingDoorRefused(true, ago + wait - 1) && !partylocal::landingDoorRefused(true, ago + wait),
              "1: the hold ends the first ms the door is open");
        check(headOutHoldMs(true, true, partylocal::kReturnDoorMs) == 1, "1: at exactly 5 min the door is still refused: 1 ms");
        check(headOutHoldMs(true, true, partylocal::kReturnDoorMs + 1) == 0, "1: past 5 min: no wait");
    }

    // ---- Item 2: an aggressive mob beside the target ----
    {
        using partyready::AggroFacts;
        using partyready::aggroBesideRefuses;
        // 41.5.31 Amore: Star_Bat lv19 (bats: hearing, sound range 8) 0 yalms from Night_Bats lv15; pulls up to lv15.
        AggroFacts star;
        star.aggressive = true;
        star.level      = 19;
        star.away       = 0.0f;
        star.sound      = 8.0f;
        check(aggroBesideRefuses(star, 15), "2: aggressive lv19 beside a lv15 target (cap 15) -> refused");
        AggroFacts calm = star;
        calm.aggressive = false;
        check(!aggroBesideRefuses(calm, 15), "2: a non-aggressive lv19 -> not");
        AggroFacts weak = star;
        weak.tooWeak = true;
        check(!aggroBesideRefuses(weak, 15), "2: an aggressive one that cons Too Weak to the puller -> not (tapMobAggro)");
        weak.alwaysAggro = true;
        check(aggroBesideRefuses(weak, 15), "2: ... unless it has AlwaysAggro");
        AggroFacts far = star;
        far.away = 9.0f;
        check(!aggroBesideRefuses(far, 15), "2: beyond reach (9 yalms, sound 8) -> not");
        far.away = 8.0f;
        check(!aggroBesideRefuses(far, 15), "2: at exactly the sound range -> not (the server's test is <)");
        AggroFacts sight = far;
        sight.away  = 12.0f;
        sight.sight = 15.0f;
        check(aggroBesideRefuses(sight, 15), "2: sight 15 reaches 12 yalms -> refused");
        AggroFacts low = star;
        low.level = 15;
        check(!aggroBesideRefuses(low, 15), "2: aggressive but not above the cap -> not");
        AggroFacts deaf = star;
        deaf.sound  = 0.0f;
        deaf.away   = 2.0f;
        check(!aggroBesideRefuses(deaf, 15), "2: no sight or sound detection -> not");
        deaf.ambush = true;
        check(aggroBesideRefuses(deaf, 15), "2: an ambusher 2 yalms away (3) -> refused");
    }

    // ---- Item 3b: the last leg ----
    {
        using campreach::LastLeg;
        using campreach::lastLegExtends;
        // 41.5.31 Zuzuro: the chained head-out ran out at 00:21:00, 62 s after the Ghelsba Outpost zone-in.
        LastLeg      row;
        std::int64_t until = 1000 * kMin;
        check(lastLegExtends(row, until, 0), "3b: run out in the camp zone -> extends");
        check(row.extendedTo == until + campreach::kLastLegMs, "3b: by kLastLegMs (10 min)");
        check(!lastLegExtends(row, row.extendedTo, 0), "3b: the extension running out again -> the run-out stands (once per head-out)");
        LastLeg one;
        check(lastLegExtends(one, until, 1), "3b: one foot line from the camp zone -> extends");
        LastLeg two;
        check(!lastLegExtends(two, until, 2), "3b: two lines away -> the run-out stands (R48 chain)");
        check(!lastLegExtends(two, until, -1), "3b: unknown hops -> the run-out stands");
        // A later head-out (a new deadline) gets its own extension.
        check(lastLegExtends(row, until + 30 * kMin, 0), "3b: a later head-out -> extends again");
    }

    // ---- Item 3c: the stuck camp point ----
    {
        using campreach::nextOpenSpot;
        using campreach::StuckSpots;
        constexpr std::uint32_t kLeader = 7;
        constexpr std::uint16_t kGhelsbaOutpost = 140;
        const std::int64_t      now = 500 * kMin;
        // Leader at the West Ronfaure landing (~101,-38). Camp points: the stuck one (51,-52), one ~90 yalms on, one far.
        const std::vector<std::pair<float, float>> spots{ { 51.3f, -51.8f }, { 150.0f, 40.0f }, { -60.0f, 80.0f } };
        StuckSpots stuck;
        check(nextOpenSpot(stuck, kLeader, kGhelsbaOutpost, spots, 101.0f, -38.0f, now) == 0, "3c repro: the nearest point is the one it gets stuck on");
        stuck.note(kLeader, kGhelsbaOutpost, 51.3f, -51.8f, now);
        check(nextOpenSpot(stuck, kLeader, kGhelsbaOutpost, spots, 101.0f, -38.0f, now) == 1, "3c: stuck there -> the next nearest point");
        check(nextOpenSpot(stuck, 8, kGhelsbaOutpost, spots, 101.0f, -38.0f, now) == 0, "3c: another leader is not affected");
        check(nextOpenSpot(stuck, kLeader, 100, spots, 101.0f, -38.0f, now) == 0, "3c: another zone is not affected");
        check(stuck.near(kLeader, kGhelsbaOutpost, 55.0f, -50.0f, now), "3c: a point within 15 yalms of a stuck one is left out too");
        stuck.note(kLeader, kGhelsbaOutpost, 150.0f, 40.0f, now);
        stuck.note(kLeader, kGhelsbaOutpost, -60.0f, 80.0f, now);
        check(nextOpenSpot(stuck, kLeader, kGhelsbaOutpost, spots, 101.0f, -38.0f, now) == -1, "3c: every point stuck -> none (stand as before)");
        check(nextOpenSpot(stuck, kLeader, kGhelsbaOutpost, spots, 101.0f, -38.0f, now + campreach::kStuckSpotMs + 1) == 0, "3c: after 30 min the memory is gone");
        StuckSpots many;
        for (int i = 0; i < 20; ++i)
        {
            many.note(kLeader, kGhelsbaOutpost, static_cast<float>(i * 100), 0.0f, now);
        }
        check(many.rows[kLeader].size() == campreach::kStuckSpotsMax, "3c: bounded to 8 rows per leader");
    }

    // ---- R49b ----
    {
        // 1: the member thinks first in the tick both run out; then the leader extends; then the member adopts.
        using campreach::MemberLeg;
        using campreach::memberLastLeg;
        const std::int64_t until = 2000 * kMin;
        campreach::LastLeg leg;
        // Tick T (= until): member first. The leader's outing still has the shared deadline.
        check(memberLastLeg(0, true, until, leg.extendedTo, until, until) == MemberLeg::Defer, "R49b 1: member first at the deadline -> waits for the leader");
        check(memberLastLeg(1, true, until, leg.extendedTo, until, until) == MemberLeg::Defer, "R49b 1: member 1 line out -> waits too");
        check(memberLastLeg(2, true, until, leg.extendedTo, until, until) == MemberLeg::AsBefore, "R49b 1: member 2 lines out -> runs out as before");
        // The leader thinks: extends (its outing until moves).
        check(campreach::lastLegExtends(leg, until, 0), "R49b 1: then the leader extends");
        const std::int64_t leadUntil = leg.extendedTo;
        // The expired-walk erase in joinOuting is not reached any more (the leader's until moved), and before it was kept.
        check(campreach::expiredOutingKept(true, until, until + 1000), "R49b 1: joinOuting keeps the leader's walk at its deadline");
        check(!campreach::expiredOutingKept(true, until, until + campreach::kLegDecideMs + 1), "R49b 1: ... for at most 30 s");
        check(!campreach::expiredOutingKept(false, until, until + 1000), "R49b 1: a leader whose own walk ended: erased as before");
        // Next tick: the member adopts.
        check(memberLastLeg(0, true, leadUntil, leg.extendedTo, until, until + 500) == MemberLeg::Adopt, "R49b 1: next tick the member adopts the extension");
        // The leader ended instead (no outing): as before. A leader that never decides: the defer ends after 30 s.
        check(memberLastLeg(0, false, 0, 0, until, until) == MemberLeg::AsBefore, "R49b 1: the leader ended its walk -> as before");
        campreach::LastLeg none;
        check(memberLastLeg(0, true, until, none.extendedTo, until, until + campreach::kLegDecideMs + 1) == MemberLeg::AsBefore,
              "R49b 1: a leader that never decides -> the member runs out after 30 s");
        // A later deadline that is not a recorded extension (a new head-out) is not adopted.
        check(memberLastLeg(0, true, until + 5 * kMin, none.extendedTo, until, until + 500) != MemberLeg::Adopt, "R49b 1: an unrecorded later deadline is not adopted");
    }
    {
        // 2: the landing hold keeps the R48 chain row live past kChainMs.
        campreach::ChainBook book;
        const std::int64_t   t0 = 3000 * kMin;
        book.note(9, 140, campreach::kNoRow, t0);
        // The run-out at t0, the leader zones in 4 min later and holds 5 min on the landing.
        const std::int64_t holdEnd = t0 + 9 * kMin;
        book.keepUntil(9, holdEnd + campreach::kChainAfterHoldMs, t0 + 4 * kMin);
        check(book.peek(9, holdEnd).has_value(), "R49b 2: the row is still live when the hold ends (9 min after the run-out)");
        check(book.take(9, holdEnd + 1000).has_value(), "R49b 2: and is taken by the pick after the hold");
        campreach::ChainBook plain;
        plain.note(9, 140, campreach::kNoRow, t0);
        check(!plain.take(9, holdEnd).has_value(), "R49b 2 repro: without the keep it was gone (5 min)");
        campreach::ChainBook stale;
        stale.note(9, 140, campreach::kNoRow, t0);
        stale.keepUntil(9, t0 + 20 * kMin, t0 + 6 * kMin);
        check(!stale.peek(9, t0 + 7 * kMin).has_value(), "R49b 2: a row already stale is not revived");
    }
    {
        // 3: sight needs facing (CanDetectTarget's facing(mob, target, 64)).
        partyready::AggroFacts f;
        f.aggressive = true;
        f.level      = 19;
        f.away       = 12.0f;
        f.sight      = 15.0f;
        f.facing     = false;
        check(!partyready::aggroBesideRefuses(f, 15), "R49b 3: sight 15 at 12 yalms, not facing the target -> not");
        f.sound = 8.0f;
        f.away  = 5.0f;
        check(partyready::aggroBesideRefuses(f, 15), "R49b 3: hearing needs no facing -> refused at 5");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
