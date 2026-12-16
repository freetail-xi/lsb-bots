// PARTY_LOCAL_FIRST (S415 R15): local-first ordering, the far cap, walk trouble, the head-out rule, the
// hopeless-member drop and the party fight counter. S415 R16: drop holds, invite origins, the apart check gate,
// progress while waiting, the 30 s trouble merge, pruning. S415 R17: meet fight removed; unlisted far members, the
// follow-up mark, per-member drop hold, local stall skip, leader-walks exemption, at-cap counting, origin lifetime.
// S415 R18: follow-up mark replaced by the short-party gate (apartOnly), unlisted members by party row
// (unlistedHolds, incl. an unlisted zoning member's clock), clocks carried on a leader change, leaderWalks bounded.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_local_test.cc -o /tmp/party_local_test && /tmp/party_local_test

#include "bot_party_local.h"

#include <cstdint>
#include <algorithm>
#include <iostream>
#include <map>
#include <set>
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

using namespace bots::partylocal;

constexpr std::uint16_t kSelbina  = 248;
constexpr std::uint16_t kValkurm  = 103;
constexpr std::uint16_t kLaTheine = 102;
constexpr std::uint16_t kNG       = 106;
constexpr std::int64_t  kMin      = 60'000;

} // namespace

auto main() -> int
{
    // ---- 1. local first ----
    check(localRecruit(kSelbina, kSelbina, kSelbina, kSelbina, kValkurm, 0), "leader's zone is local");
    check(localRecruit(kValkurm, kSelbina, kSelbina, kSelbina, kValkurm, 0), "the band's meet door is local");
    check(localRecruit(kValkurm, kSelbina, kValkurm, kSelbina, 0, 0), "the camp zone is local");
    check(!localRecruit(kLaTheine, kSelbina, kSelbina, kSelbina, kValkurm, 0), "La Theine for a Selbina meet is far");
    check(!localRecruit(kNG, kValkurm, kValkurm, kSelbina, kValkurm, 0), "North Gustaberg for a Valkurm party is far");
    check(!localRecruit(0, 0, 0, 0, 0, 0), "zone 0 never matches");

    check(farSeatOpen(0) && farSeatOpen(1), "up to two far members");
    check(!farSeatOpen(2) && !farSeatOpen(5), "a third far member is refused");
    check(farSeatOpen(2, 3), "the cap is a parameter");

    // Timeline 3: Kanhi recruiting in Valkurm (meet town Selbina, door Valkurm): NG and La Theine are far, Selbina local.
    check(localRecruit(kSelbina, kValkurm, kValkurm, kSelbina, kValkurm, 0) && !localRecruit(kLaTheine, kValkurm, kValkurm, kSelbina, kValkurm, 0),
          "timeline 3: Selbina local, La Theine far");

    // ---- walk trouble ----
    {
        WalkTrouble row;
        troubleNote(row, 1000);
        troubleNote(row, 1000); // "stuck going to" and "route failed" in the same tick
        troubleNote(row, 4000); // "meet travels" follow-up inside 5 s
        check(row.at.size() == 1, "lines within 5 s are one incident");
        troubleNote(row, 1000 + 33'000);
        check(row.at.size() == 2, "a later stuck is a second incident");
        check(troubleCount(row, 0) == 2 && troubleCount(row, 2000) == 1, "incidents counted since a time");
        check(troubleRecent(row, 34'000 + 9 * kMin), "trouble 9 minutes ago is recent");
        check(!troubleRecent(row, 34'000 + 11 * kMin), "trouble 11 minutes ago is not");
        check(!troubleRecent(WalkTrouble{}, 0), "no trouble, not recent");
        for (int i = 0; i < 20; ++i)
        {
            troubleNote(row, 100 * kMin + i * kMin);
        }
        check(row.at.size() == kTroubleKeep && row.at.back() == 100 * kMin + 19 * kMin, "at most eight incidents kept, newest last");
    }
    // ---- R16 (5): one stall, two clocks ----
    {
        WalkTrouble row;
        troubleNote(row, 10'020); // logPartyStall with timer::now()
        troubleNote(row, 10'000); // guardWalk's "stuck going to" with the earlier think tick, same tick
        check(row.at.size() == 1 && row.at.front() == 10'000, "an earlier time from another clock merges (abs), start is the earlier");
        troubleNote(row, 10'000 + 12'000); // "stalled at" and "stuck going to" for one stand, timers seconds apart
        check(row.at.size() == 1, "lines 12 s apart are one incident");
        check(troubleCount(row, 0) == 1, "one stall counts once (no 'stuck 2 times')");
        const ApartFacts once{ 2 * kMin, 1 * kMin, troubleCount(row, 0), false };
        check(apartDrop(once, true) == ApartDrop::Keep, "a single stall seen by two writers is not a drop");
        troubleNote(row, 10'000 + 30'000);
        check(row.at.size() == 2, "30 s later is a second incident");
        troubleNote(row, 5 * kMin);
        troubleNote(row, 3 * kMin); // out of order, far from the others
        check(row.at.size() == 4 && std::is_sorted(row.at.begin(), row.at.end()), "an out-of-order incident is inserted sorted");
        check(row.at.back() == 5 * kMin && troubleRecent(row, 5 * kMin + 1), "the newest stays last");
    }
    {
        walkTroubles().clear();
        noteWalkTrouble(42, 5 * kMin);
        check(walkTroubledRecently(42, 6 * kMin) && !walkTroubledRecently(43, 6 * kMin), "the process table answers per bot");
        check(walkTroubleCount(42, 0) == 1 && walkTroubleCount(42, 6 * kMin) == 0, "the table counts since a time");
        noteWalkTrouble(7, 80 * kMin); // prune pass: row 42 is over an hour old
        check(!walkTroubles().contains(42) && walkTroubles().contains(7), "rows older than an hour are pruned");
        walkTroubles().clear();
    }
    check(ngOffTerrace(3.3f) && ngOffTerrace(-4.4f), "North Gustaberg lowland is off the terrace");
    check(ngOffTerrace(97.1f), "the upper plateau is off the terrace");
    check(!ngOffTerrace(40.1f) && !ngOffTerrace(35.5f), "the terrace (line z2y6) is not");
    // S415 R28 Part B 4 / R29: a bot standing in NG is offered only its own level's lines (nearestExit).
    check(ngLineOffStand(kNorthGustaberg, "z2y6", 3.3f), "R28: NG lowland stuck spot (-537.5,3.3,577.5): no Konschtat line");
    check(ngLineOffStand(kNorthGustaberg, "z2y4", -5.0f), "R28: NG lowland: no SG west line either (terrace)");
    check(ngLineOffStand(kNorthGustaberg, "z2y6", 97.1f), "R28: the upper plateau: no Konschtat line");
    check(!ngLineOffStand(kNorthGustaberg, "z2y6", 35.5f), "R28: landed on the terrace from SG's west line: Konschtat line open");
    check(!ngLineOffStand(kNorthGustaberg, "z2y2", 3.3f), "R28: NG lowland: the SG lowland line stays open");
    check(!ngLineOffStand(kNorthGustaberg, "z2y8", 3.3f), "R28: NG lowland: Palborough stays open");
    check(!ngLineOffStand(108, "z2y6", 3.3f), "R28: another zone's tag is not NG's");
    check(ngLineOffStand(kNorthGustaberg, "z2y0", 40.0f), "R29 (8): the NG outpost / warp landing (terrace, y 40): no Port Bastok line");
    check(ngLineOffStand(kNorthGustaberg, "z2y2", 35.5f), "R29 (8): a Konschtat arrival (y 35.5): no SG lowland line");
    check(ngLineOffStand(kNorthGustaberg, "z2y8", 35.5f) && ngLineOffStand(kNorthGustaberg, "z2ya", 35.5f), "R29 (8): nor Palborough / Dangruf");
    check(!ngLineOffStand(kNorthGustaberg, "z2y4", 35.5f), "R29 (8): the terrace keeps SG's west line");
    check(!ngLineOffStand(kNorthGustaberg, "z2ya", 93.1f), "R29: the plateau (Dangruf arrival) keeps the Dangruf line");

    // ---- 2. head out with who's here ----
    check(localHeadOut({ true, 4, 30 }), "timeline 1: full, 4 of 6 in Selbina, leaves at once");
    check(localHeadOut({ true, 3, 0 }), "full with three here leaves");
    check(!localHeadOut({ true, 2, 900 }), "two here never leave on this rule");
    check(!localHeadOut({ false, 3, kShortWaitSec - 1 }), "a short party recruits two minutes first");
    check(localHeadOut({ false, 3, kShortWaitSec }), "a short party of three leaves after two minutes");
    check(localHeadOut({ false, 5, 600 }), "five here, short, leaves");

    // ---- S415 R42: the early head-out at avg 10-14 with a real player in the camp's zone ----
    check(earlyGoTry({ false, 3, 30 }, 12) && formingHeadOut({ false, 3, 30 }, 12, true), "R42: avg 12, 3 of 5 here, 30 s: player in the camp zone: goes now");
    check(!formingHeadOut({ false, 3, 30 }, 12, false), "R42: avg 12, 30 s, no player in the camp zone: keeps recruiting");
    check(!formingHeadOut({ false, 5, kShortWaitSec - 1 }, 14, false), "R42: avg 14, 5 here, no player: still recruiting before the bound");
    check(formingHeadOut({ false, 3, kShortWaitSec }, 12, false), "R42: no player: today's bound (kShortWaitSec) still sends it");
    check(formingHeadOut({ true, 4, 0 }, 12, false) && !earlyGoTry({ true, 4, 0 }, 12), "R42: full: today's rule (at once), no early try");
    check(!earlyGoTry({ false, 3, 30 }, 9) && !formingHeadOut({ false, 3, 30 }, 9, true), "R42: avg 9: no early go, even with a player");
    check(!earlyGoTry({ false, 3, 30 }, 15) && !formingHeadOut({ false, 3, 30 }, 15, true), "R42: avg 15: no early go, even with a player");
    check(earlyGoTry({ false, 3, 0 }, 10) && earlyGoTry({ false, 3, 0 }, 14), "R42: avg 10 and 14 are in the band");
    check(!earlyGoTry({ false, 2, 30 }, 12) && !formingHeadOut({ false, 2, 30 }, 12, true), "R42: 2 here: never early (kHereToGo)");
    check(!earlyGoTry({ false, 3, kShortWaitSec }, 12), "R42: past the bound no early try (today's rule decides)");

    // ---- S415 R42b: an early try that stays changes nothing; the 120-s head-out still fires on time ----
    check(earlyStayWhy({ false, true, false, true }) == EarlyStay::NoCamp, "R42b: no camp first");
    check(earlyStayWhy({ true, true, true, true }) == EarlyStay::LoopAvoid, "R42b: zone-loop avoid before the player");
    check(earlyStayWhy({ true, false, false, true }) == EarlyStay::Rejected, "R42b: level reject before the player");
    check(earlyStayWhy({ true, false, true, false }) == EarlyStay::NoPlayer, "R42b: every check passes, no player: stays");
    check(earlyStayWhy({ true, false, true, true }) == EarlyStay::None, "R42b: every check passes, a player: goes");
    {
        // A forming party (avg 12, 3 of 5 here, recruiting from t=0). Early tries every 30 s, each hitting a different
        // reject (and a refused pin); the look's throttle would be t + 300 s (kHeadOutWait). With the throttle restored
        // the head-out look at 120 s is not throttled and localHeadOut sends it.
        // S415 R43: startHeadOut's earlyStay sets bot.nextHeadOut from earlyNextHeadOut itself, so this guards the live line.
        const EarlyStay rejects[] = { EarlyStay::NoCamp, EarlyStay::LoopAvoid, EarlyStay::Rejected, EarlyStay::PinRefused, EarlyStay::NoPlayer };
        std::int64_t next = 0; // nextHeadOut, seconds
        bool         went = false;
        std::int64_t at   = -1;
        int          i    = 0;
        for (std::int64_t t = 0; t <= 300 && !went; t += 30)
        {
            const bool throttled = t < next;
            if (throttled)
            {
                continue;
            }
            const HeadOutFacts f{ false, 3, t };
            if (earlyGoTry(f, 12))
            {
                next = earlyNextHeadOut(rejects[i++ % 5], next, t + 300);
                continue;
            }
            if (localHeadOut(f))
            {
                went = true;
                at   = t;
            }
        }
        check(went && at == kShortWaitSec, "R42b: four rejected early tries (no camp, loop avoid, level reject, pin refused): the 120-s head-out fires at 120 s");
        // Red check: a stay that kept the look's throttle would have held it to t = 300.
        check(earlyNextHeadOut(EarlyStay::Rejected, 0, 300) == 0 && earlyNextHeadOut(EarlyStay::None, 0, 300) == 300,
              "R42b: a stay restores the throttle, a go keeps the look's");
    }

    // ---- 3. drop the hopeless ----
    check(apartDrop({ 15 * kMin, 0, 0 }, false) == ApartDrop::Timeout, "switch off: 15 minutes is the kick");
    check(apartDrop({ 14 * kMin, 14 * kMin, 5 }, false) == ApartDrop::Keep, "switch off: nothing earlier");
    check(apartDrop({ 15 * kMin, 0, 0 }, true) == ApartDrop::Timeout, "switch on: 15 minutes stays the upper bound");
    check(apartDrop({ 1 * kMin, 1 * kMin, 2 }, true) == ApartDrop::Stuck, "two stuck walks drop");
    check(apartDrop({ 1 * kMin, 1 * kMin, 1 }, true) == ApartDrop::Keep, "one stuck walk is kept");
    check(apartDrop({ 6 * kMin, 5 * kMin, 0 }, true) == ApartDrop::NoProgress, "no zone change in five minutes drops");
    check(apartDrop({ 9 * kMin, 4 * kMin, 1 }, true) == ApartDrop::Keep, "a zone change in the last five minutes is progress");
    check(apartDrop({ 6 * kMin, 6 * kMin, 3 }, true) == ApartDrop::Stuck, "stuck is named before no progress");
    // R16 (2): waiting in the camp/meet zone or riding a ship is not "no progress".
    check(apartDrop({ 8 * kMin, 8 * kMin, 0, true }, true) == ApartDrop::Keep, "a member already at the meet zone waits, not dropped");
    check(apartDrop({ 15 * kMin, 15 * kMin, 0, true }, true) == ApartDrop::Timeout, "waiting still ends at kApartKick");
    check(apartDrop({ 3 * kMin, 3 * kMin, 2, true }, true) == ApartDrop::Stuck, "waiting does not hide two stuck walks");
    check(apartDrop({ 8 * kMin, 8 * kMin, 0, false }, true) == ApartDrop::NoProgress, "a far zone with no progress still drops");
    // R17 (5): members waiting at the meet while the leader is the one walking there.
    check(apartDrop({ 16 * kMin, 16 * kMin, 0, true, true }, true) == ApartDrop::Keep, "leader still walking: a waiting member is not timed out");
    check(apartDrop({ 25 * kMin, 25 * kMin, 1, true, true }, true) == ApartDrop::Keep, "nor dropped for no progress (within the R18 bound)");
    check(apartDrop({ 2 * kMin, 2 * kMin, 2, true, true }, true) == ApartDrop::Stuck, "two stuck walks still drop it");
    check(apartDrop({ 16 * kMin, 16 * kMin, 0, true, false }, true) == ApartDrop::Timeout, "leader at the meet or camp: Timeout as before");
    check(apartProgress(true, false, 0.0f), "a zone change is progress");
    check(apartProgress(false, true, kProgressMoveYalms), "a route that moved 25 yalms is progress");
    check(!apartProgress(false, true, 5.0f), "a route jittering in place is not");
    check(!apartProgress(false, false, 200.0f), "moving without a route is not");

    // ---- R16 (3), R18 (1): the apart check gate ----
    // { full, depart, localGo, localForming, localShort, apart }
    check(!apartCheckRuns({ false, false, false, false, false, true }), "switch off: short party with a member apart returns (old rule)");
    check(apartCheckRuns({ false, false, false, true, false, true }), "forming party with a member apart runs the check");
    check(apartCheckRuns({ false, false, false, false, true, true }), "R18: short camped / heading-out party with a member apart runs the check");
    check(!apartCheckRuns({ false, false, false, false, true, false }), "R18: short party, nobody apart: no check");
    check(apartCheckRuns({ true, false, false, false, false, false }) && apartCheckRuns({ false, true, false, false, false, false }),
          "full or depart still reach it");
    check(apartOnly({ false, false, false, false, true, true }, false), "R18: short, apart, no head-out due: only the apart check (every tick)");
    check(apartOnly({ false, false, true, true, true, true }, true), "R18: throttled between head-out looks: only the apart check");
    check(!apartOnly({ false, false, true, true, true, true }, false), "R18: localGo due and not throttled: the head-out goes on");
    check(!apartOnly({ true, false, false, false, false, true }, true), "R18: a full party is not apart-only (throttled as before)");
    check(!apartOnly({ false, false, false, false, false, true }, true), "R18: switch off is never apart-only");

    // APART_HOLD_CAP: (a) leaderOdd, (b) no recruit row, (c) returnUntil. Held before the cap, released after it.
    // Nothing changes with the switch off.
    {
        const std::int64_t cap = kLeaderWalksCapMs;
        check(leaderOddAct(false, true, cap + kMin, true, false) == LeaderOddAct::Hold, "a off: leaderOdd holds with no time limit");
        check(leaderOddAct(true, true, cap - 1, true, false) == LeaderOddAct::Hold, "a on: held before the cap");
        check(leaderOddAct(true, true, cap, true, false) == LeaderOddAct::Hand, "a on: after the cap, hand the lead to the group");
        check(leaderOddAct(true, true, cap, true, true) == LeaderOddAct::Hand, "a on: an eligible heir who is a real player, in the group's zone");
        check(leaderOddAct(true, true, cap, false, true) == LeaderOddAct::Hold, "a on: a real player off the group is not handed the lead and the bot does not leave");
        check(leaderOddAct(true, true, cap, false, false) == LeaderOddAct::Leave, "a on: after the cap, nobody to lead, the leader leaves");
        check(leaderOddAct(true, false, cap, true, false) == LeaderOddAct::Hold, "a: the leader is not the odd one out");
        check(leaderOddStep(true, true, cap, false, false) == OddStep::Leave, "inline leave: no eligible heir and no real player");
        check(leaderOddStep(true, true, cap, true, false) == OddStep::Hand, "inline hand: an eligible heir");
        check(leaderOddStep(true, true, cap, false, true) == OddStep::Hold, "inline: a real player in another zone is neither handed the lead nor left");
        check(!heirEligible({ true, false, false, true }), "a dead member is not an heir");
        check(!heirEligible({ true, true, true, true }), "a zoning member is not an heir");
        check(!heirEligible({ true, true, false, false }), "a member in another zone is not an heir");
        check(!heirEligible({ false, true, false, true }), "a member with no zone is not an heir");
        check(heirEligible({ true, true, false, true }), "alive, not zoning, in the group's zone: an heir");

        check(!noRowDropDue(false, false, false, cap), "b off: no recruit row does not run the drop check");
        check(!noRowDropDue(true, false, false, cap - 1), "b on: held before the cap");
        check(noRowDropDue(true, false, false, cap), "b on: no recruit row and no pull past the cap");
        check(!noRowDropDue(true, true, false, cap), "b on: a recruit row is not this rule");
        check(!noRowDropDue(true, false, true, cap), "b on: a pull is not this rule");

        check(returnUntilHold(false, true, true, cap) == ReturnHold::Block, "c off: returnUntil returns at once");
        check(returnUntilHold(true, true, true, cap - 1) == ReturnHold::Block, "c on: held before the cap");
        check(returnUntilHold(true, true, true, cap) == ReturnHold::Clear, "c on: idle past the cap, clear it");
        check(returnUntilHold(true, true, false, cap) == ReturnHold::Block, "c on: a party with a pull is not idle");
        check(returnUntilHold(true, false, true, cap) == ReturnHold::Open, "c: returnUntil is not set");

        const std::int64_t t0    = 1'700'000'000'000;
        const std::int64_t until = t0 + 25 * kMin;
        check(!returnWalkIdle(true, true, false, false), "c: a pull is not idle");
        check(!returnWalkIdle(true, false, true, false), "c: route progress is not idle");
        check(!returnWalkIdle(true, false, false, true), "c: a chained or extended walk is not idle");
        check(returnWalkIdle(true, false, false, false), "c: no pull and no progress is idle");
        check(!returnWalkIdle(false, false, false, false), "c: returnUntil unset is not an idle walk");

        auto stamp = stepReturnStamp({ t0, until }, true, until, t0 + cap, true);
        check(returnHeldMs(stamp, t0 + cap) == cap, "c: one walk's idle time reaches the cap");
        check(returnUntilHold(true, true, true, returnHeldMs(stamp, t0 + cap)) == ReturnHold::Clear, "c: that idle walk clears");
        stamp = stepReturnStamp(stamp, false, until, t0 + cap + kMin, true);
        check(stamp.sinceMs == 0, "c: returnUntil unset erases the stamp");
        const std::int64_t next = until + 40 * kMin;
        stamp = stepReturnStamp({ t0, until }, true, next, t0 + 40 * kMin, true);
        check(stamp.sinceMs == t0 + 40 * kMin && stamp.armedUntilMs == next, "c: a new deadline re-arms");
        check(returnHeldMs(stamp, t0 + 40 * kMin) == 0, "c: the next head-out is not already past the cap");
        stamp = stepReturnStamp(stamp, true, next, t0 + 40 * kMin + cap, false);
        check(stamp.sinceMs == 0, "c: route progress clears the idle stamp");

        Episode episode;
        auto     now = t0;
        for (int sec = 0; sec <= 5 * 60; ++sec)
        {
            episode = stepEpisode(episode, true, now);
            now += 1000;
        }
        check(episodeAgeMs(episode, now - 1000) >= 5 * kMin - 1000, "episode: five minutes apart, ticks a second apart, counts");
        episode = stepEpisode(episode, false, now);
        check(episodeAgeMs(episode, now) == 0, "episode: back with the group, the clock is gone");
        episode = stepEpisode(episode, true, now + 1000);
        check(episodeAgeMs(episode, now + 1000) == 0, "episode: apart again starts from the second episode");
        episode = stepEpisode(episode, true, now + 1000 + 10 * 1000);
        check(episodeAgeMs(episode, now + 1000 + 10 * 1000) == 0, "episode: a gap of more than a few seconds starts over");
        episode = stepEpisode(episode, true, now + 1000 + 11 * 1000);
        check(episodeAgeMs(episode, now + 1000 + 11 * 1000) == 1000, "episode: ticks a second apart keep the new episode");
    }

    // ---- R18 (1, 4): an unlisted (zoning) member holds the party by its party row ----
    check(unlistedHolds(false, 1, 1), "unlisted, party row is this party: holds");
    check(!unlistedHolds(false, 0, 1), "item 4: zoning with no party row does not hold (charZoning alone is not enough)");
    check(!unlistedHolds(false, 7, 1), "party row of another party does not hold");
    check(!unlistedHolds(true, 1, 1), "listed in another party does not hold");
    check(!unlistedHolds(false, 0, 0), "no party id never holds");

    // ---- R18 (1): scenario, an UNLISTED zoning member keeps its apart clock ----
    {
        // Leader 1 (party id 1, camped short in Valkurm), member 3 walking from La Theine. Mirrors startHeadOut:
        // listed + away -> try_emplace; listed + here -> erase; unlisted -> kept while unlistedHolds, never judged.
        std::map<PairKey, std::int64_t> since;
        since.try_emplace({ 1, 3 }, 0); // t 0: listed, in La Theine
        // t 5: crossing the zone line: not in the member list (PopMember), party row still party 1.
        const bool keep5 = unlistedHolds(false, 1, 1);
        if (!keep5)
        {
            since.erase({ 1, 3 });
        }
        check(keep5 && since.at({ 1, 3 }) == 0, "unlisted zoning member: not judged, apart clock not reset");
        // t 9: listed again, in Konschtat (still apart): the clock is the original one.
        const auto [it, added] = since.try_emplace({ 1, 3 }, 9 * kMin);
        check(!added && it->second == 0, "listed again in the next zone: the clock runs from t 0");
        check(apartDrop({ 9 * kMin, 0, 0, false }, true) == ApartDrop::Keep, "t 9: kept (zone progress)");
        check(apartDrop({ 15 * kMin, 1 * kMin, 0, false }, true) == ApartDrop::Timeout, "t 15: Timeout from first seen apart, zoning did not reset it");
        // A member that zoned out of a party it left: its party row is gone, the row ends.
        std::map<PairKey, std::int64_t> left{ { { 1, 4 }, 0 } };
        if (!unlistedHolds(false, 0, 1))
        {
            left.erase({ 1, 4 });
        }
        check(left.empty(), "unlisted member with no party row (left): its apart row ends");
    }

    // ---- R18 (2): the apart clocks follow a leader change ----
    {
        const auto never = [](std::uint32_t) { return false; };
        std::map<PairKey, std::int64_t> since{ { { 1, 3 }, 2 * kMin }, { { 1, 4 }, 5 * kMin } };
        // Leader 1 left; member 2 leads (SetLeader renumbers the party to 2).
        check(carryApartRow(since, 2, 3, never) == 1 && since.at({ 2, 3 }) == 2 * kMin && !since.contains({ 1, 3 }),
              "new leader takes the old leader's row with its clock");
        check(apartDrop({ 15 * kMin - 2 * kMin, 0, 0 }, true) == ApartDrop::Keep && apartDrop({ 15 * kMin, 0, 0 }, true) == ApartDrop::Timeout,
              "the Timeout counts from the first leader's start");
        check(carryApartRow(since, 2, 3, never) == 0 && since.at({ 2, 3 }) == 2 * kMin, "an own row is kept, nothing carried");
        check(carryApartRow(since, 2, 9, never) == 0 && !since.contains({ 2, 9 }), "no row anywhere: nothing carried");
        // Two former leaders (1 -> 2 -> 5): the earliest clock wins, every other row of the member ends.
        std::map<PairKey, std::int64_t> two{ { { 1, 3 }, 1 * kMin }, { { 2, 3 }, 4 * kMin } };
        check(carryApartRow(two, 5, 3, never) == 1 && two.size() == 1 && two.at({ 5, 3 }) == 1 * kMin, "the earliest former row is carried");
        // A row of a leader that still leads its own party is stale (the member changed parties).
        std::map<PairKey, std::int64_t> stale{ { { 9, 3 }, 0 } };
        check(carryApartRow(stale, 2, 3, [](std::uint32_t id) { return id == 9; }) == 0 && stale.empty(), "a still-leading leader's row is dropped, not carried");
        // The companion table follows.
        std::map<PairKey, int> zone{ { { 1, 3 }, kValkurm }, { { 7, 3 }, kSelbina } };
        moveApartRow(zone, 1, 2, 3);
        check(zone.size() == 1 && zone.at({ 2, 3 }) == kValkurm, "the zone row moves with it");
    }

    // ---- R18 (3): the leaderWalks exemption is bounded ----
    check(apartDrop({ 2 * kApartKickMs - 1, 2 * kApartKickMs - 1, 0, true, true }, true) == ApartDrop::Keep, "leader walking: kept just under 30 min");
    check(apartDrop({ 2 * kApartKickMs, 2 * kApartKickMs, 0, true, true }, true) == ApartDrop::Timeout, "at 2 x kApartKick the Timeout applies");
    check(apartDrop({ 40 * kMin, 1 * kMin, 0, true, true }, true) == ApartDrop::Timeout, "past the bound: Timeout as for anyone");
    check(apartDrop({ 20 * kMin, 20 * kMin, 2, true, true }, true) == ApartDrop::Stuck, "within the bound two stuck walks still drop");

    // ---- R16 (1), R17 (4): drop hold, per member ----
    {
        dropHolds().clear();
        inviteOrigins().clear();
        noteInviteOrigin(1, 2, true, 0);
        holdDropped(1, 2, 10 * kMin);
        check(dropHeld(2, 10 * kMin) && dropHeld(2, 19 * kMin), "a dropped member is held for 10 minutes");
        check(!dropHeld(2, 20 * kMin), "and free again after");
        check(!dropHeld(4, 11 * kMin), "only that member is held");
        check(!inviteOrigins().contains({ 1, 2 }), "a drop forgets the invite origin");
        pruneLocalTables(21 * kMin);
        check(dropHolds().empty(), "expired holds are pruned");
        // Item 4 scenario: L1 drops B (stuck in a meet door); L2 in the same band must not take it either.
        holdDropped(1, 50, 30 * kMin);
        check(dropHeld(50, 31 * kMin), "R17: the hold covers every leader (L2 does not invite B)");
        check(dropHeld(50, 39 * kMin) && !dropHeld(50, 40 * kMin), "for 10 minutes");
        dropHolds().clear();
    }
    // ---- R17 (4): local candidates outside the leader's zone get the walk check ----
    check(localStallSkip(kNG, kValkurm, true), "a stalled bot in a meet-door zone (not the leader's) is skipped");
    check(!localStallSkip(kValkurm, kValkurm, true), "one standing with the leader is not checked");
    check(!localStallSkip(kNG, kValkurm, false), "no recent incident: invited");
    // ---- R17 (8): far refused at cap only without a local pick ----
    check(farCapCounts(false, false), "no local pick, seats full: counted");
    check(!farCapCounts(true, false), "a local pick at the cap is not a refusal");
    check(!farCapCounts(false, true), "a far seat open is not at cap");
    // ---- R16 (6): far decided at invite time ----
    {
        inviteOrigins().clear();
        noteInviteOrigin(1, 10, true, 0);
        noteInviteOrigin(1, 11, false, 0);
        check(memberFar(1, 10, true, false), "a far invitee crossing a zone line holds its far seat");
        check(memberFar(1, 10, false, true), "a far invitee that arrived still counts far");
        check(!memberFar(1, 11, true, false), "a local invitee zoning is not far");
        check(memberFar(1, 12, true, false) && !memberFar(1, 12, false, true) && memberFar(1, 12, false, false),
              "no row: zoning or outside the local zones now is far");
        noteInviteOrigin(1, 13, true, 0);
        int farNow = 0;
        for (const auto& [id, zoning] : std::vector<std::pair<std::uint32_t, bool>>{ { 10, true }, { 13, false } })
        {
            farNow += memberFar(1, id, zoning, false) ? 1 : 0;
        }
        check(!farSeatOpen(farNow), "two far members (one mid-zone) close the far seat");
        pruneLocalTables(kOriginKeepMs);
        check(inviteOrigins().empty(), "origins older than two hours are pruned");
    }
    // ---- R17 (1): a far member mid zone-in is not listed ----
    {
        inviteOrigins().clear();
        noteInviteOrigin(1, 10, true, 0);  // far, listed
        noteInviteOrigin(1, 13, true, 0);  // far, zoning: its slot is gone from members
        noteInviteOrigin(1, 14, false, 0); // local, unlisted
        noteInviteOrigin(2, 15, true, 0);  // another leader's far row
        const std::set<std::uint32_t> listed{ 1, 10 };
        const auto rows = unlistedFarRows(1, listed);
        check(rows == std::vector<std::uint32_t>{ 13 }, "only this leader's unlisted far rows");
        // Scenario: 2 far members, one mid zone-in. Listed count 1, plus the unlisted one that holds the party.
        int farNow = memberFar(1, 10, false, true) ? 1 : 0;
        for (const auto id : rows)
        {
            const bool holds = id == 13; // the caller: zoning or this party's accounts_parties row
            farNow += holds ? 1 : 0;
        }
        check(farNow == 2 && !farSeatOpen(farNow), "the zoning far member still holds its seat: no third far invite");
        check(unlistedFarRows(1, { 1, 10, 13 }).empty(), "once listed again it is counted once, by the member loop");
    }
    // ---- R17 (9): invite origins end with the invite or membership ----
    {
        inviteOrigins().clear();
        noteInviteOrigin(1, 20, true, 0);
        noteInviteOrigin(3, 20, true, 0);
        forgetOriginsOfMember(20, 3);
        check(!inviteOrigins().contains({ 1, 20 }) && inviteOrigins().contains({ 3, 20 }),
              "a decline forgets that inviter's row and keeps the party the bot is in");
        forgetOriginsOfMember(20);
        check(inviteOrigins().empty(), "a leave forgets every row of the member");
        noteInviteOrigin(1, 21, true, 0);
        noteInviteOrigin(1, 22, false, 0);
        noteInviteOrigin(4, 21, true, 0);
        forgetOriginsOfLeader(1);
        check(inviteOrigins().size() == 1 && inviteOrigins().contains({ 4, 21 }), "a disband forgets the leader's rows only");
        forgetOrigin(4, 21);
        check(inviteOrigins().empty(), "a kick forgets that row");
        // Item 9 scenario: B far-invited by L, declines, then joins L's next party through the seeding pass (no row).
        noteInviteOrigin(1, 30, true, 0);
        forgetOriginsOfMember(30, 0);
        check(!memberFar(1, 30, false, true), "after the decline B counts by where it stands (local here)");
    }

    // ---- 5. party fight counter ----
    {
        PartyFights t;
        notePull(t, 11);
        notePull(t, 11);
        notePull(t, 12);
        check(noteKill(t, 11, 900, 1000), "a first kill counts");
        check(!noteKill(t, 11, 900, 1500), "the same mob seen by a second member does not");
        check(!noteKill(t, 11, 0, 1500), "mob 0 is not a kill");
        check(noteKill(t, 13, 900, 1000 + kKillDedupMs), "the same id a minute later (respawn) counts again");
        noteEngaged(t, 14);
        noteEngaged(t, 0);
        auto m = takeMinute(t, 30);
        check(m.minute.pulls == 3 && m.minute.kills == 2, "minute pulls and kills");
        check(m.minute.parties.size() == 4, "parties fighting: 11 12 13 14; party 0 left out");
        check(!m.hourDue, "no hour line after one minute");
        auto next = takeMinute(t, 30);
        check(next.minute.pulls == 0 && next.minute.parties.empty(), "the minute window starts again");
        for (int i = 0; i < 57; ++i)
        {
            (void)takeMinute(t, 30);
        }
        notePull(t, 16);
        auto h = takeMinute(t, 30);
        check(h.hourDue, "the hour line on the 60th minute");
        check(h.hour.pulls == 4 && h.hour.kills == 2 && h.hour.parties.size() == 5, "hour totals");
        check(h.partiedBotHours > 29.99 && h.partiedBotHours < 30.01, "30 partied bots for 60 minutes is 30 bot-hours");
        check(perBotHour(h.hour.pulls, h.partiedBotHours) > 0.13 && perBotHour(h.hour.pulls, h.partiedBotHours) < 0.14, "pulls per partied bot-hour");
        check(perBotHour(5, 0.0) == 0.0, "no partied bots, rate 0");
        auto after = takeMinute(t, 0);
        check(!after.hourDue && after.minute.pulls == 0, "the hour starts again");
    }

    // ---- local stats ----
    {
        localStats() = {};
        check(!localStats().any(), "empty stats");
        ++localStats().drops;
        const auto taken = takeLocalStats();
        check(taken.drops == 1 && taken.any() && !localStats().any(), "take returns and clears");
    }

    // A shared reject is not reported as a dungeon skip, so pass 2 is not asked to walk a line it will refuse.
    check(roadLineReject(true, true, false) == RoadLine::Shared, "a sealed or dead dungeon line is not a dungeon skip");
    check(roadLineReject(false, true, false) == RoadLine::Dungeon, "pass 1 leaves a counted dungeon out");
    check(roadLineReject(false, true, true) == RoadLine::Open, "pass 2 may walk that dungeon");
    check(roadLineReject(false, false, false) == RoadLine::Open, "an ordinary line is not a skip");
    check(roadLineReject(true, false, true) == RoadLine::Shared, "pass 2 still refuses a shared reject");

    // A shared reject does not set the search's skipped flag, so pass 2 is not asked to walk the line again.
    const auto marksSkipped = [](const bool shared, const bool counted) -> bool
    {
        switch (roadLineReject(shared, counted, false))
        {
            case RoadLine::Dungeon:
                return true;
            case RoadLine::Shared:
            case RoadLine::Open:
                return false;
        }
        return false;
    };
    const bool sealed = oldtonThrough(kOldtonMovalpolos, kSelbina, kNorthGustaberg);
    const bool dead   = deadLine(kKonschtatHighlands, "z304");
    const bool offNg  = ngLineOffLevel(kNorthGustaberg, "z2y8", true);
    check(sealed && !marksSkipped(sealed, true), "a sealed Oldton edge leaves skipped false");
    check(dead && !marksSkipped(dead, true), "a dead edge leaves skipped false");
    check(offNg && !marksSkipped(offNg, true), "an off-level North Gustaberg line leaves skipped false");
    check(marksSkipped(false, true), "a counted dungeon on pass 1 still sets skipped");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
