// PARTY_LOCAL_FIRST (S415 R15): local-first ordering, the far cap, walk trouble, the head-out rule, the
// hopeless-member drop, the meet solo gate and the party fight counter.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_local_test.cc -o /tmp/party_local_test && /tmp/party_local_test

#include "bot_party_local.h"

#include <cstdint>
#include <iostream>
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
        noteMeetSolo(t, 15);
        auto m = takeMinute(t, 30);
        check(m.minute.pulls == 3 && m.minute.kills == 2 && m.minute.meetSolos == 1, "minute pulls, kills, meet fights");
        check(m.minute.parties.size() == 5, "parties fighting: 11 12 13 14 15, party 0 left out");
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
        check(h.hour.pulls == 4 && h.hour.kills == 2 && h.hour.parties.size() == 6, "hour totals");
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
