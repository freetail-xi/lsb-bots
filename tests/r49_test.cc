// S415 R49: the head-out hold on a landing (bot_party_local.h headOutHoldMs), the aggressive-mob-beside-the-target rule
// (bot_party_ready.h aggroBesideRefuses), the last leg (bot_camp_reach.h lastLegExtends) and the stuck camp point
// (StuckSpots / nextOpenSpot). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/r49_test.cc -o /tmp/r49_test && /tmp/r49_test

#include "bot_camp_reach.h"
#include "bot_party_local.h"
#include "bot_party_ready.h"
#include "bot_prey_window.h"
#include "bot_pull_cap.h"

#include <algorithm>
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

    // ---- R49b / R49c ----
    {
        // 1: the member thinks first in the tick both run out; then the leader extends; then the member adopts.
        using campreach::MemberLeg;
        using campreach::memberLastLeg;
        const std::int64_t until = 2000 * kMin;
        campreach::LastLeg leg;
        // Tick T (= until): member first. The leader's outing still has the shared deadline.
        check(memberLastLeg(true, false, until, leg.extendedTo, until, until) == MemberLeg::Defer, "R49b 1: member first at the deadline -> waits for the leader");
        // The leader thinks: extends (its outing until moves).
        check(campreach::lastLegExtends(leg, until, 0), "R49b 1: then the leader extends");
        const std::int64_t leadUntil = leg.extendedTo;
        // The expired-walk erase in joinOuting is not reached any more (the leader's until moved), and before it was kept.
        check(campreach::expiredOutingKept(true, until, until + 1000), "R49b 1: joinOuting keeps the leader's walk at its deadline");
        check(!campreach::expiredOutingKept(true, until, until + campreach::kLegDecideMs + 1), "R49b 1: ... for at most 30 s");
        check(!campreach::expiredOutingKept(false, until, until + 1000), "R49b 1: a leader whose own walk ended: erased as before");
        // Next tick: the member adopts.
        check(memberLastLeg(true, false, leadUntil, leg.extendedTo, until, until + 500) == MemberLeg::Adopt, "R49b 1: next tick the member adopts the extension");
        // R49c finding 3: leader extended AND arrived (leadOuting false), campWalks still holds leadUntil -> member still adopts.
        check(memberLastLeg(false, true, leadUntil, leg.extendedTo, until, until + 4000) == MemberLeg::Adopt,
              "R49c 3: leader extended and arrived (campWalks fallback) -> member still adopts");
        // R49d 3: the leader extended, then dropped the walk (not at the spot, no arrival noted): the member does not adopt.
        check(memberLastLeg(false, false, leadUntil, leg.extendedTo, until, until + 4000) == MemberLeg::AsBefore,
              "R49d 3: leader dropped the walk (campWalks still extended) -> as before");
        // R49e 2: arrivedTo is stamped only on a real arrival; leadArrived needs the leader still in the camp zone.
        campreach::LastLeg dropped = leg;
        campreach::noteLegArrived(dropped, false, leadUntil);
        check(dropped.arrivedTo == 0, "R49e 2: a walk ended in the camp zone without arriving is not stamped");
        campreach::noteLegArrived(leg, true, leadUntil);
        check(leg.arrivedTo == leadUntil, "R49e 2: an arrival stamps the walk's deadline");
        check(campreach::leadArrivedFor(false, leadUntil, true, false, leg.arrivedTo), "R49e 2: stamped and still in the camp zone -> arrived");
        check(campreach::leadArrivedFor(false, leadUntil, true, true, 0), "R49e 2: at the spot -> arrived");
        check(!campreach::leadArrivedFor(false, leadUntil, false, false, leg.arrivedTo),
              "R49e 2: stamped but the leader left the camp zone (homepoint) -> not arrived");
        check(!campreach::leadArrivedFor(false, leadUntil, true, false, dropped.arrivedTo), "R49e 2: dropped in the zone, away from the spot -> not arrived");
        check(!campreach::leadArrivedFor(true, leadUntil, true, true, leg.arrivedTo), "R49e 2: the leader's outing stands -> not the fallback");
        // Leader arrived WITHOUT extending (leadOuting false, walkUntil == until) -> AsBefore (no defer after arrival).
        check(memberLastLeg(false, true, until, 0, until, until + 500) == MemberLeg::AsBefore,
              "R49c 3: leader ended without extending (campWalks unextended) -> as before");
        // The leader ended instead (no outing, no campWalk): as before. A leader that never decides: the defer ends after 30 s.
        check(memberLastLeg(false, false, 0, 0, until, until) == MemberLeg::AsBefore, "R49b 1: the leader ended its walk -> as before");
        campreach::LastLeg none;
        check(memberLastLeg(true, false, until, none.extendedTo, until, until + campreach::kLegDecideMs + 1) == MemberLeg::AsBefore,
              "R49b 1: a leader that never decides -> the member runs out after 30 s");
        // A later deadline that is not a recorded extension (a new head-out) is not adopted.
        check(memberLastLeg(true, false, until + 5 * kMin, none.extendedTo, until, until + 500) != MemberLeg::Adopt, "R49b 1: an unrecorded later deadline is not adopted");
        check(memberLastLeg(false, true, until + 5 * kMin, none.extendedTo, until, until + 500) != MemberLeg::Adopt,
              "R49c 3: an unrecorded campWalks deadline is not adopted");
    }
    {
        // R49c finding 1 / R49e: aggroOnly freezes stalls; aggroDryRuns keeps BoundDry running for
        // kAggroLatchMs after the last aggro refusal (and while an earned dry mark stands).
        // The production dry clock that called these was the retired PULL_CLOCK_V2 off path. The helpers stay.
        using preywin::aggroDryRuns;
        using preywin::aggroOnly;
        using preywin::dryClockRuns;
        const std::int64_t t0     = 4000 * kMin;
        const std::int64_t latchMs = preywin::kAggroLatchMs;
        // One look: aggroDryRuns -> dryClockRuns -> boundDryStep (pullable false; skipped when an aggro refusal is up).
        auto look = [&](pullcap::BoundDry& d, const bool refused, const std::int64_t t, const bool held = false) {
            const bool run = aggroDryRuns(d.aggroAtMs, d.dry, true, false, held, false, refused, t);
            return pullcap::boundDryStep(d, dryClockRuns(true, held, false, false, run), false, refused, t, preywin::dryAfterMs());
        };
        {
            pullcap::BoundDry dry;
            // Tick 1: Night_Bats lv15 guarded by Star_Bat lv19 -> stalls frozen, the dry clock starts.
            check(aggroOnly(true, false, true, dry.aggroAtMs, t0), "R49c 1: aggro refusal with nothing pullable freezes stalls");
            check(!look(dry, true, t0) && dry.since == t0 && dry.aggroAtMs == t0, "R49c 1: the dry clock starts on an aggro refusal");
            // R49e 1: the guarded mob roams out / dies for a tick: the clock is not wiped, the stalls stay frozen (no lag).
            check(!look(dry, false, t0 + 10 * kSec) && dry.since == t0, "R49e 1: a 1-tick gap does not wipe BoundDry.since");
            check(aggroOnly(true, false, false, dry.aggroAtMs, t0 + 10 * kSec), "R49e 1: ... and the stalls stay frozen in the window");
            // Guard back every 50 s (gaps under the window): the clock fires at 6 min.
            bool fired = false;
            for (std::int64_t t = t0 + 50 * kSec; t <= t0 + preywin::dryAfterMs() + kMin; t += 10 * kSec)
            {
                const bool refused = (t - t0) % (50 * kSec) == 0;
                fired              = look(dry, refused, t) || fired;
            }
            check(fired && dry.dry, "R49e 1: refusals with short gaps -> the spot goes dry after 6 min");
            // The earned dry mark survives a refusal-free stretch longer than the window (watchCampLevel polls every 60 s).
            look(dry, false, t0 + preywin::dryAfterMs() + 5 * kMin);
            check(dry.dry, "R49e 1: an earned dry mark is kept past the window");
            // A pullable mob clears the stamp (and boundDryStep the mark).
            check(!aggroOnly(true, true, false, dry.aggroAtMs, t0), "R49c 1: pullable mob unfreezes stalls");
            check(!aggroDryRuns(dry.aggroAtMs, dry.dry, true, false, false, true, false, t0) && dry.aggroAtMs == 0,
                  "R49c 1: pullable mob clears the aggro stamp");
        }
        {
            // R49d 2 / R49e: a passing aggressor (one refusal), then an empty window while kills respawn: the clock stops
            // within kAggroLatchMs, the spot is not marked dry.
            pullcap::BoundDry dry;
            look(dry, true, t0);
            check(!look(dry, false, t0 + latchMs) && dry.since == t0, "R49e 1: still running at the window's end");
            check(!look(dry, false, t0 + latchMs + kSec) && dry.since == 0 && dry.aggroAtMs == 0 && !dry.dry,
                  "R49d 2: past the window with no refusal -> the dry clock stops, nothing dry");
            check(!aggroOnly(true, false, false, dry.aggroAtMs, t0 + latchMs + kSec), "R49d 2: ... and the stalls are not frozen for aggro");
            // No refusal for 6 min after one: never dry.
            pullcap::BoundDry once;
            look(once, true, t0);
            for (std::int64_t t = t0 + kMin / 2; t <= t0 + 7 * kMin; t += 10 * kSec)
            {
                look(once, false, t);
            }
            check(!once.dry, "R49d 2: one passing aggressor never marks the spot dry through a respawn");
        }
        {
            // R49e 1: held (too few / below tier) is checked before the stamp expires.
            pullcap::BoundDry dry;
            dry.aggroAtMs = t0;
            check(!aggroDryRuns(dry.aggroAtMs, false, true, false, true, false, false, t0 + 5 * kMin) && dry.aggroAtMs == t0,
                  "R49e 1: held -> no run, the stamp is not expired");
            dry.dry = true;
            check(aggroDryRuns(dry.aggroAtMs, dry.dry, true, false, false, false, false, t0 + 5 * kMin),
                  "R49e 1: after the hold, an earned dry mark keeps the feed running");
        }
        // Non-table camp (boundHere false): never stamps.
        std::int64_t nonTable = 0;
        check(!aggroDryRuns(nonTable, false, false, false, false, false, true, t0) && nonTable == 0, "R49c 1: non-table camp never stamps aggroDry");
        // R49d 1 (V2 off, boundHere false: a real player's party, a farm or ordered camp): aggro-only refusals do not freeze
        // the stalls, so the composition stall still steps after 4 min (as in R49b).
        check(!aggroOnly(false, false, true, t0, t0), "R49d 1: off a table camp an aggro refusal does not freeze the stalls");
        {
            pullcap::CompStall cs;
            int                stepped = 0;
            for (std::int64_t t = t0; t <= t0 + 5 * kMin; t += 10 * kSec)
            {
                const bool held = aggroOnly(false, false, true, t, t);
                const int  step = held ? 0 : pullcap::compStallStep(cs, 1, false, true, t);
                stepped         = std::max(stepped, step);
            }
            check(stepped == 1, "R49d 1: ... the composition stall steps after 4 min of aggro-only refusals");
        }
        // freezeClocks clears the aggro stamp when not yet dry, keeps it when already dry.
        pullcap::ShortStall  sh;
        pullcap::CompStall   comp;
        partyready::LinkStall lk;
        pullcap::BoundDry    unDry;
        unDry.since     = t0;
        unDry.aggroAtMs = t0;
        preywin::freezeClocks(sh, comp, lk, unDry);
        check(unDry.since == 0 && unDry.aggroAtMs == 0, "R49c 1: freezeClocks clears a pre-dry aggro stamp");
        pullcap::BoundDry alreadyDry;
        alreadyDry.dry   = true;
        alreadyDry.aggroAtMs = t0;
        preywin::freezeClocks(sh, comp, lk, alreadyDry);
        check(alreadyDry.dry && alreadyDry.aggroAtMs == t0, "R49c 1: freezeClocks keeps earned dry mark and its aggro stamp");
    }
    {
        // R49c finding 2: openSpotIndices filters stuck points on outside-zone picks; noneAt tracks exhaustion separately.
        campreach::StuckSpots                      stuck;
        constexpr std::uint32_t                    kLeader = 42;
        constexpr std::uint16_t                    kZone   = 140;
        const std::int64_t                         t0      = 5000 * kMin;
        const std::vector<std::pair<float, float>> spots{ { 51.3f, -51.8f }, { 150.0f, 40.0f }, { -60.0f, 80.0f } };
        stuck.note(kLeader, kZone, 51.3f, -51.8f, t0);
        const auto open = campreach::openSpotIndices(stuck, kLeader, kZone, spots, t0 + 10 * kMin);
        check(open.size() == 2 && open[0] == 1 && open[1] == 2, "R49c 2: openSpotIndices filters stuck spots on outside-zone picks");
        // Even if the leader revisits a spot near a prior stuck point, isNoneAt is false (not exhausted) so retarget runs.
        check(!stuck.isNoneAt(kLeader, kZone, 51.3f, -51.8f, t0 + 10 * kMin), "R49c 2: stuck spot with open alternatives is not exhausted");
        stuck.noteNone(kLeader, kZone, 51.3f, -51.8f, t0 + 10 * kMin);
        check(stuck.isNoneAt(kLeader, kZone, 51.3f, -51.8f, t0 + 10 * kMin + kSec), "R49c 2: noteNone suppresses retries at the exhausted stand");
        check(!stuck.isNoneAt(kLeader, kZone, 150.0f, 40.0f, t0 + 10 * kMin + kSec), "R49c 2: another stand is not suppressed by noneAt");
        stuck.clearNone(kLeader);
        check(!stuck.isNoneAt(kLeader, kZone, 51.3f, -51.8f, t0 + 10 * kMin + kSec), "R49c 2: clearNone clears exhaustion after a retarget");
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
