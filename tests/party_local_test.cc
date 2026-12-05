// PARTY_LOCAL_FIRST (S415 R15): local-first ordering, the far cap, walk trouble, the head-out rule, the
// hopeless-member drop, the meet solo gate and the party fight counter. S415 R16: drop holds, invite origins,
// head-out triggers, the apart check gate, progress while waiting, the 30 s trouble merge, meet kills, pruning.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_local_test.cc -o /tmp/party_local_test && /tmp/party_local_test

#include "bot_party_local.h"

#include <cstdint>
#include <algorithm>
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

    // ---- 2. head out with who's here ----
    check(localHeadOut({ true, 4, 30 }), "timeline 1: full, 4 of 6 in Selbina, leaves at once");
    check(localHeadOut({ true, 3, 0 }), "full with three here leaves");
    check(!localHeadOut({ true, 2, 900 }), "two here never leave on this rule");
    check(!localHeadOut({ false, 3, kShortWaitSec - 1 }), "a short party recruits two minutes first");
    check(localHeadOut({ false, 3, kShortWaitSec }), "a short party of three leaves after two minutes");
    check(localHeadOut({ false, 5, 600 }), "five here, short, leaves");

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
    check(apartProgress(true, false, 0.0f), "a zone change is progress");
    check(apartProgress(false, true, kProgressMoveYalms), "a route that moved 25 yalms is progress");
    check(!apartProgress(false, true, 5.0f), "a route jittering in place is not");
    check(!apartProgress(false, false, 200.0f), "moving without a route is not");

    // ---- R16 (3): the apart check after a who's-here head-out ----
    check(!apartCheckRuns({ false, false, false, false, false, true }), "switch off: short party with a member apart returns (old rule)");
    check(apartCheckRuns({ false, false, false, true, false, true }), "forming party with a member apart runs the check");
    check(apartCheckRuns({ false, false, false, false, true, true }), "headed out with who's here, member still apart: check keeps running");
    check(!apartCheckRuns({ false, false, false, false, true, false }), "everyone arrived: the follow-up ends");
    check(apartCheckRuns({ true, false, false, false, false, false }) && apartCheckRuns({ false, true, false, false, false, false }),
          "full or depart still reach it");

    // ---- R16 (4): head-out triggers stop meet fights ----
    check(!headOutPending({}), "no trigger, meet fights allowed");
    check(headOutPending({ false, false, false, true, false }), "a real player's go is pending");
    check(headOutPending({ false, true, false, false, false }) && headOutPending({ false, false, true, false, false }), "depart and departSoon");
    check(headOutPending({ true, false, false, false, false }) && headOutPending({ false, false, false, false, true }), "full and localGo");

    // ---- R16 (1): drop hold ----
    {
        dropHolds().clear();
        inviteOrigins().clear();
        noteInviteOrigin(1, 2, true, 0);
        holdDropped(1, 2, 10 * kMin);
        check(dropHeld(1, 2, 10 * kMin) && dropHeld(1, 2, 19 * kMin), "a dropped member is held by that leader for 10 minutes");
        check(!dropHeld(1, 2, 20 * kMin), "and free again after");
        check(!dropHeld(3, 2, 11 * kMin) && !dropHeld(1, 4, 11 * kMin), "the hold is per (leader, member)");
        check(!inviteOrigins().contains({ 1, 2 }), "a drop forgets the invite origin");
        pruneLocalTables(21 * kMin);
        check(dropHolds().empty(), "expired holds are pruned");
    }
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

    // ---- 4. meet solo ----
    check(meetSoloOk(10, true, 40.0f), "level 10, easy prey, 40 yalms");
    check(meetSoloOk(12, true, kMeetSoloRange), "at the range edge");
    check(!meetSoloOk(10, true, 61.0f), "past 60 yalms");
    check(!meetSoloOk(9, true, 10.0f), "under level 10");
    check(!meetSoloOk(15, false, 10.0f), "not Easy Prey or Decent Challenge");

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
        noteMeetSolo(t);
        check(noteKill(t, 15, 901, 2000, true), "a meet fight's kill is counted");
        check(!noteKill(t, 15, 901, 2500, true), "once");
        auto m = takeMinute(t, 30);
        check(m.minute.pulls == 3 && m.minute.kills == 2 && m.minute.meetSolos == 1, "minute pulls, kills, meet fights");
        check(m.minute.meetSoloKills == 1, "meet kills apart from party kills");
        check(m.minute.parties.size() == 4, "parties fighting: 11 12 13 14; party 0 and the meet fighter's 15 left out");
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
        check(h.hour.pulls == 4 && h.hour.kills == 2 && h.hour.parties.size() == 5 && h.hour.meetSoloKills == 1, "hour totals");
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

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
