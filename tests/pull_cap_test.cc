// S415 R19: the camp band, the short-party cap, the party rest trigger and the wipe mark (bot_pull_cap.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/pull_cap_test.cc -o /tmp/pull_cap_test && /tmp/pull_cap_test

#include "bot_party_ready.h"
#include "bot_pull_cap.h"

#include <cstdint>
#include <iostream>
#include <map>
#include <set>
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

using namespace bots::pullcap;

constexpr std::int64_t  kMin     = 60'000;
constexpr std::uint16_t kValkurm = 103;
constexpr std::uint16_t kWSaru   = 95;
constexpr std::uint32_t kPartyA  = 1001; // leader ids
constexpr std::uint32_t kPartyB  = 2002;

} // namespace

auto main() -> int
{
    // ---- short-party cap table ----
    check(!shortCapOver(6).has_value() && !shortCapOver(7).has_value(), "six present: no cap (as today)");
    check(shortCapOver(5) == 2, "five present: average + 2");
    check(shortCapOver(4) == 1, "four present: average + 1");
    check(shortCapOver(3) == 0 && shortCapOver(2) == 0 && shortCapOver(1) == 0, "three or fewer: the average");
    for (int p = 0; p < kFullParty; ++p)
    {
        check(*shortCapOver(p) <= kShortNever, "short: never past average + 3");
    }
    check(sizeGap(6) == 5 && sizeGap(5) == 5 && sizeGap(4) == 3 && sizeGap(3) == 3 && sizeGap(2) == 2 && sizeGap(1) == 2, "size gap unchanged");

    // ---- camp band (any party, switch off) ----
    {
        // Golkka's Valkurm party: avg 11, highest 13, six in the party. Before: 13 + 5 = 18 (Goblin Butcher lv18).
        const auto lv = pullLevels(13, 6, 11, false, 6, 11);
        check(maxPullLevel(lv) == 16, "off: avg 11 party tops out at 16 (avg + 5), not 18");
        check(maxPullLevel(lv) < 18, "off: Goblin Butcher lv18 is out of the band");
        check(!lv.shortCapped && lv.uncapped == lv.toughest, "off: no short cap");
        check(lv.level == 13, "off: still measured from the highest member");
    }
    {
        const auto lv = pullLevels(12, 6, 12, false, 6, 12);
        check(maxPullLevel(lv) == 17, "off: an even party keeps +5");
    }
    {
        const auto lv = pullLevels(30, 6, 15, false, 6, 15);
        check(lv.level == 15 && maxPullLevel(lv) == 20, "off: a highest member far over the average measures from the average");
    }
    {
        // Real player (levelOf is the lowest): lowest 8, avg 11, small party: 8 + 3 = 11 stays under the band.
        const auto lv = pullLevels(8, 3, 11, false, 3, 11);
        check(maxPullLevel(lv) == 11, "off: lowest-level rule unchanged under the band");
    }

    // ---- short-party cap (switch on) ----
    {
        // Four of six here, avg 11 (13, 11, 11, 10): at most 12.
        const auto lv = pullLevels(13, 4, 11, true, 4, 11);
        check(lv.shortCapped, "on: four here is short");
        check(lv.level == 11, "on: short measures from the present average");
        check(maxPullLevel(lv) == 12, "on: four here pulls up to avg + 1");
        check(lv.level + lv.uncapped == maxPullLevel(pullLevels(13, 4, 11, true, 4, 11, false, true)), "on: the skip window reaches the lifted window's top (R22 audit)");
    }
    {
        // Yayazoto: Savanna Rarab lv14 at a level 11-12 camp.
        const auto five = pullLevels(12, 5, 12, true, 5, 12);
        check(maxPullLevel(five) == 14, "on: five here at avg 12 tops at 14");
        const auto five11 = pullLevels(12, 5, 11, true, 5, 11);
        check(maxPullLevel(five11) == 13, "on: five here at avg 11: Savanna Rarab lv14 refused");
        const auto three = pullLevels(12, 3, 11, true, 3, 11);
        check(maxPullLevel(three) == 11, "on: three here: the average only (Tiny Lycopodium lv12 refused)");
    }
    {
        const auto lv = pullLevels(13, 6, 11, true, 6, 11);
        check(!lv.shortCapped && maxPullLevel(lv) == 16, "on: six here: band only");
    }
    {
        // Two members dead mid-camp: present drops, the cap tightens.
        const auto lv = pullLevels(14, 6, 12, true, 2, 12);
        check(lv.shortCapped && maxPullLevel(lv) == 12, "on: two standing: the average");
    }
    {
        // Present is with trusts: three bots and three trusts are a full six.
        const auto lv = pullLevels(20, 6, 20, true, 6, 20);
        check(!lv.shortCapped && maxPullLevel(lv) == 25, "on: six with trusts is not short");
    }

    // ---- party rest ----
    check(!heavyPull({ 80, 60, 40, 30 }), "rest: nobody under 25%: no party rest");
    check(heavyPull({ 80, 60, 3, 90 }), "rest: a member at 3% (Kanhi -97%) rests the party");
    check(heavyPull({ 0, 100, 100 }), "rest: a death is under 25%");
    check(heavyPull({ 0, 0, 100 }), "rest: two dead");
    check(heavyPull({ 24 }) && !heavyPull({ 25 }), "rest: the line is under 25");
    check(!heavyPull({}), "rest: nothing sampled");
    check(!restOver(false, 0, kRestCapMs - 1) && restOver(false, 0, kRestCapMs), "rest: capped at 5 minutes");
    check(restOver(true, 0, 1), "rest: over when everyone is full");

    // ---- wipe ----
    check(isWipe(4, 4) && isWipe(5, 4) && isWipe(6, 5), "wipe: all or all but one dead");
    check(!isWipe(6, 4), "wipe: two standing is not a wipe");
    check(!isWipe(3, 2) && !isWipe(2, 2), "wipe: needs three dead");
    check(isWipe(3, 3), "wipe: three of three");
    {
        std::map<std::uint32_t, std::int64_t> deaths{ { 1, 0 }, { 2, 2 * kMin }, { 3, 4 * kMin } };
        pruneDeaths(deaths, 4 * kMin);
        check(deaths.size() == 2 && !deaths.contains(1), "wipe: deaths older than 3 min are dropped");
    }
    {
        std::vector<UnsafeCamp> rows;
        markUnsafe(rows, kPartyA, kValkurm, 11, 0);
        check(unsafeLeft(rows, kPartyA, kValkurm, 11, 0) == kUnsafeMs, "unsafe: 30 min for that level");
        check(unsafeLeft(rows, kPartyA, kValkurm, 9, 10 * kMin) == 20 * kMin, "unsafe: and below");
        check(unsafeLeft(rows, kPartyA, kValkurm, 12, 0) == 0, "unsafe: a higher party may camp there");
        check(unsafeLeft(rows, kPartyA, kWSaru, 11, 0) == 0, "unsafe: other zones are not marked");
        check(unsafeLeft(rows, kPartyA, kValkurm, 11, kUnsafeMs) == 0, "unsafe: expires after 30 min");
        markUnsafe(rows, kPartyA, kValkurm, 12, 5 * kMin);
        check(rows.size() == 1 && unsafeLeft(rows, kPartyA, kValkurm, 11, 5 * kMin) == kUnsafeMs, "unsafe: a new mark replaces a lower one");
        markUnsafe(rows, kPartyA, kWSaru, 12, kUnsafeMs + 6 * kMin);
        check(rows.size() == 1 && rows.front().zone == kWSaru, "unsafe: expired rows are pruned on mark");
    }

    // ---- S415 R20 ----
    // 1: a wipe is marked once; raised/homepointed dead stay recorded, so `wiped` holds until the window is empty.
    {
        bool wiped = false;
        check(wipeStep(wiped, 4, 3), "R20 wipe: three of four dead marks");
        check(!wipeStep(wiped, 4, 3), "R20 wipe: the next tick (dead raised, deaths still recorded) does not mark again");
        int marks = 0;
        for (int t = 0; t < 1000; ++t)
        {
            marks += wipeStep(wiped, 4, 3) ? 1 : 0;
        }
        check(marks == 0 && wiped, "R20 wipe: no re-mark while a recorded death is in the window");
        check(!wipeStep(wiped, 4, 0) && !wiped, "R20 wipe: cleared once no recorded death is left");
        check(wipeStep(wiped, 4, 3), "R20 wipe: a new wipe after that marks again");
        bool fresh = false;
        check(!wipeStep(fresh, 6, 4) && !fresh, "R20 wipe: no wipe, not marked");
        std::map<std::uint32_t, std::int64_t> deaths{ { 1, 0 }, { 2, 0 }, { 3, 0 } };
        pruneDeaths(deaths, kWipeWindowMs);
        check(deaths.size() == 3, "R20 wipe: deaths kept for the full window");
        pruneDeaths(deaths, kWipeWindowMs + 1);
        check(deaths.empty(), "R20 wipe: then dropped");
    }
    // 2: the rest cap clock starts when the rest is first judged, not at the pull's end.
    {
        const std::int64_t pullEnd = 10 * kMin;
        const std::int64_t judged  = pullEnd + 6 * kMin; // dead, raised, weak for 6 min
        const auto         since   = restClock(0, judged);
        check(since == judged, "R20 rest: the clock starts at the first judgment");
        check(restClock(since, judged + kMin) == since, "R20 rest: and keeps its start");
        check(!restOver(false, since, judged), "R20 rest: not over at once after 6 min dead/weak");
        check(!restOver(false, since, judged + kRestCapMs - 1) && restOver(false, since, judged + kRestCapMs), "R20 rest: 5 min from the first judgment");
    }
    // 3: the mark covers the party's head-out average.
    {
        // Five lv11 at Valkurm and one lv17 elsewhere: camp avg 11, party avg (55+17)/6 rounded = 12.
        const int partyAvg = (55 + 17 + 3) / 6;
        check(partyAvg == 12, "R20 mark: the evidence party averages 12");
        const int level = wipeMarkLevel(partyAvg, 11);
        check(level == 12, "R20 mark: marked at the higher of party and camp average");
        std::vector<UnsafeCamp> rows;
        markUnsafe(rows, kPartyA, kValkurm, level, 0);
        check(unsafeLeft(rows, kPartyA, kValkurm, partyAvg, kMin) > 0, "R20 mark: the head-out average is covered");
        check(wipeMarkLevel(10, 11) == 11, "R20 mark: camp average when higher");
    }
    // 4: the carried mark (char vars).
    {
        const auto packed = packMark(kValkurm, 12);
        const std::int64_t now = 1'800'000'000;
        check(carriedLeft(packed, now + 1800, kValkurm, 12, now) == kUnsafeMs, "R20 carried: 30 min for that level");
        check(carriedLeft(packed, now + 1800, kValkurm, 9, now) > 0, "R20 carried: and below");
        check(carriedLeft(packed, now + 1800, kValkurm, 13, now) == 0, "R20 carried: not above");
        check(carriedLeft(packed, now + 1800, kWSaru, 12, now) == 0, "R20 carried: other zones are not marked");
        check(carriedLeft(packed, now, kValkurm, 12, now) == 0, "R20 carried: expired");
        check(carriedLeft(0, now + 1800, kValkurm, 12, now) == 0, "R20 carried: no mark");
        check(packMark(291, 75) > 0 && carriedLeft(packMark(291, 75), now + 60, 291, 75, now) == kMin, "R20 carried: a high zone id packs");
    }
    // 5: the notch after 2 minutes dry under the short cap.
    {
        check(!shortNotchDue(0, 10 * kMin), "R20 notch: no clock, no notch");
        check(!shortNotchDue(kMin, kMin + kShortDryMs - 1) && shortNotchDue(kMin, kMin + kShortDryMs), "R20 notch: due after 2 min");
        // Three present at a boxed Valkurm spot, avg 11: lv12-16 targets. Cap: lv11; notch: lv12.
        const auto capped  = pullLevels(11, 6, 11, true, 3, 11);
        const auto notched = pullLevels(11, 6, 11, true, 3, 11, true);
        check(maxPullLevel(capped) == 11 && maxPullLevel(notched) == 12, "R20 notch: three present, avg 11: lv11 -> lv12");
        check(notched.shortCapped, "R20 notch: still the short cap");
        check(maxPullLevel(pullLevels(11, 6, 11, true, 4, 11, true)) == 13, "R20 notch: four present: avg + 2");
        check(maxPullLevel(pullLevels(11, 6, 11, true, 5, 11, true)) == 14, "R20 notch: five present: avg + 3 (kShortNever)");
        check(maxPullLevel(pullLevels(13, 6, 11, true, 6, 11, true)) == maxPullLevel(pullLevels(13, 6, 11, true, 6, 11)), "R20 notch: no effect when not short");
        check(maxPullLevel(pullLevels(11, 6, 11, false, 3, 11, true)) == maxPullLevel(pullLevels(11, 6, 11, false, 3, 11)), "R20 notch: no effect with the switch off");
        for (int p = 1; p < kFullParty; ++p)
        {
            const auto lv = pullLevels(11, 6, 11, true, p, 11, true);
            check(maxPullLevel(lv) <= 11 + kShortNever, "R20 notch: never past average + 3");
        }
    }
    // 6: present at camp (the count passed in) decides the cap: 6 in the party, 4 at camp.
    {
        const auto lv = pullLevels(16, 6, 11, true, 4, 11);
        check(lv.shortCapped && maxPullLevel(lv) == 12, "R20 present: four at camp of six: avg + 1");
    }
    // 7: switch off, an unskewed party with one member at avg + 2 (the camp band, as intended).
    {
        const auto lv = pullLevels(12, 6, 10, false, 6, 10);
        check(maxPullLevel(lv) == 15, "R20 band: lv10x5 + lv12, switch off: max lv15 (was 17)");
    }

    // ---- S415 R21 ----
    // 1: the mark is the wiping party's only.
    {
        std::vector<UnsafeCamp> rows;
        markUnsafe(rows, kPartyA, kValkurm, 12, 0);
        check(unsafeLeft(rows, kPartyA, kValkurm, 12, kMin) > 0, "R21 party mark: the wiping party skips the zone");
        check(unsafeLeft(rows, kPartyB, kValkurm, 12, kMin) == 0, "R21 party mark: another party at the same level does not");
        check(unsafeLeft(rows, kPartyB, kValkurm, 5, kMin) == 0, "R21 party mark: nor one far below it");
        markUnsafe(rows, kPartyB, kValkurm, 14, kMin);
        check(rows.size() == 2, "R21 party mark: another party's mark does not replace this one's");
        check(unsafeLeft(rows, kPartyA, kValkurm, 13, kMin) == 0 && unsafeLeft(rows, kPartyB, kValkurm, 13, kMin) > 0,
              "R21 party mark: each party sees its own level");
        markUnsafe(rows, kPartyA, kValkurm, 13, 2 * kMin);
        check(rows.size() == 2 && unsafeLeft(rows, kPartyA, kValkurm, 13, 2 * kMin) == kUnsafeMs, "R21 party mark: a party's new mark replaces its lower one");
    }
    // 2: the short stall: step-up (R22: then the lift; see the R22 block for the rest).
    {
        ShortStall s;
        check(shortStallStep(s, true, 3, false, true, 0) == StallEvent::None && s.drySince == 0 && !s.notch,
              "R21 stall: a clock at 0 ms counts as not started (as R20)");
        s = {};
        const std::int64_t t0 = kMin;
        check(shortStallStep(s, true, 3, false, true, t0) == StallEvent::None && s.drySince == t0, "R21 stall: a refused mob starts the clock");
        check(shortStallStep(s, true, 3, false, false, t0 + kMin) == StallEvent::None && s.drySince == t0,
              "R21 stall: the skipped mob briefly missing keeps the clock");
        check(shortStallStep(s, true, 3, false, false, t0 + kShortDryMs) == StallEvent::Notch && s.notch,
              "R21 stall: the step-up after 2 min, though the mob was missing that look");
        check(shortStallStep(s, true, 2, false, true, t0 + kShortDryMs + kMin) == StallEvent::None && s.notch,
              "R21 stall: three to two present (same tier) keeps the step-up");
        check(shortStallStep(s, true, 2, false, false, t0 + 2 * kShortDryMs - 1) == StallEvent::None && !shortLifted(s), "R22 stall: not lifted before 2 more min");
        check(shortStallStep(s, true, 2, false, false, t0 + 2 * kShortDryMs) == StallEvent::Lift && shortLifted(s), "R22 stall: lifted 2 min after the step-up");
        check(shortStallStep(s, true, 2, false, true, t0 + 3 * kShortDryMs) == StallEvent::None && shortLifted(s), "R22 stall: lift said once, and held");
        check(shortStallStep(s, true, 2, true, false, t0 + 3 * kShortDryMs) == StallEvent::None && shortLifted(s) && s.notch,
              "R22 stall: a pull under the lift keeps it");
    }
    {
        ShortStall p;
        shortStallStep(p, true, 3, false, true, kMin);
        check(shortStallStep(p, true, 3, true, false, kMin + kShortDryMs) == StallEvent::None && p.drySince == 0 && !p.notch,
              "R21 stall: a pullable mob stops the clock before the step-up");
        ShortStall q;
        check(shortStallStep(q, true, 3, false, false, kMin) == StallEvent::None && q.drySince == 0, "R21 stall: nothing refused, no clock");
        ShortStall r;
        shortStallStep(r, true, 4, false, true, 10 * kMin);
        check(shortStallStep(r, false, 6, false, false, 11 * kMin) == StallEvent::None && r.drySince == 0 && !r.notch,
              "R21 stall: the cap no longer applying resets everything");
    }
    // 4: one body still dead at the 3-min prune is not recorded again (no re-mark).
    {
        std::map<std::uint32_t, std::int64_t> deaths;
        std::set<std::uint32_t>               seen;
        bool                                  wiped = false;
        for (std::uint32_t id = 1; id <= 3; ++id)
        {
            noteMember(deaths, seen, id, true, 0);
        }
        noteMember(deaths, seen, 4, false, 0);
        check(wipeStep(wiped, 4, static_cast<int>(deaths.size()), true), "R21 wipe: three of four dead marks");
        int marks = 0;
        for (std::int64_t t = kMin; t <= 10 * kMin; t += kMin / 2)
        {
            for (std::uint32_t id = 1; id <= 3; ++id)
            {
                noteMember(deaths, seen, id, true, t); // still lying there
            }
            pruneDeaths(deaths, t);
            marks += wipeStep(wiped, 4, static_cast<int>(deaths.size()), true) ? 1 : 0;
        }
        check(marks == 0, "R21 wipe: bodies still dead past the window do not re-mark");
        check(deaths.empty() && wiped, "R21 wipe: deaths aged out, but `wiped` holds while bodies lie there");
        for (std::uint32_t id = 1; id <= 3; ++id)
        {
            noteMember(deaths, seen, id, false, 11 * kMin); // raised
        }
        check(seen.empty() && !wipeStep(wiped, 4, 0, false) && !wiped, "R21 wipe: cleared once nobody in the zone is dead");
        for (std::uint32_t id = 1; id <= 3; ++id)
        {
            noteMember(deaths, seen, id, true, 12 * kMin);
        }
        check(deaths.size() == 3 && wipeStep(wiped, 4, 3, true), "R21 wipe: a later real wipe marks again");
        std::map<std::uint32_t, std::int64_t> d2;
        std::set<std::uint32_t>               s2;
        noteMember(d2, s2, 7, true, 0);
        noteMember(d2, s2, 7, true, kMin);
        check(d2.at(7) == 0, "R21 wipe: a body is recorded at its first sight only");
        bool w2 = true;
        check(!wipeStep(w2, 4, 0, true) && w2, "R21 wipe: deaths empty but a body in the zone keeps `wiped`");
    }

    // ---- S415 R22 ----
    // 1: the lift: the pre-R19 window under the camp band, until the tier goes up or the camp moves.
    {
        // Three present at a boxed Valkurm spot, avg 11, six in the party with highest 13: capped lv11, step-up lv12,
        // lifted: levelOf 13 + sizeGap(6) 5 = 18, under the band 11 + 5 = 16.
        const auto capped = pullLevels(13, 6, 11, true, 3, 11);
        const auto lifted = pullLevels(13, 6, 11, true, 3, 11, true, true);
        check(maxPullLevel(capped) == 11, "R22 lift: capped at lv11");
        check(!lifted.shortCapped && lifted.isShort, "R22 lift: the cap is off but the party still short");
        check(maxPullLevel(lifted) == 16, "R22 lift: the normal window, still under avg + 5");
        check(maxPullLevel(lifted) == maxPullLevel(pullLevels(13, 6, 11, false, 3, 11)), "R22 lift: the same as with the switch off");
        check(capped.isShort && capped.shortCapped, "R22 lift: isShort with the cap in force");
        check(!pullLevels(13, 6, 11, true, 6, 11, false, true).isShort, "R22 lift: six present is not short");
        check(!pullLevels(13, 6, 11, false, 3, 11).isShort, "R22 lift: switch off is not short");
    }
    {
        // The full path: refused 2 min -> step-up; 2 more -> lift; nothing else (no dry mark, no move).
        ShortStall s;
        std::int64_t t = kMin;
        int          lifts = 0;
        int          notches = 0;
        for (; t <= 30 * kMin; t += 5000)
        {
            const auto e = shortStallStep(s, true, 3, false, !shortLifted(s), t);
            lifts += e == StallEvent::Lift ? 1 : 0;
            notches += e == StallEvent::Notch ? 1 : 0;
        }
        check(notches == 1 && lifts == 1 && shortLifted(s), "R22 lift: one step-up and one lift over 30 min, held after");
        check(shortStallStep(s, true, 2, false, false, t) == StallEvent::None && shortLifted(s) && s.liftTier == 0, "R22 lift: same or lower tier keeps it");
        check(shortStallStep(s, true, 4, false, true, t + 1) == StallEvent::None && !shortLifted(s) && s.notch,
              "R22 lift: four present (tier up) ends it; the step-up is kept (re-derived for four)");
        check(s.drySince == 0 && s.stuckSince == t + 1, "R22 lift: a new 2-min clock from the mob the cap refuses at four");
        check(shortStallStep(s, true, 4, false, false, t + kShortDryMs) == StallEvent::None && !shortLifted(s), "R22 lift: not before 2 min");
        check(shortStallStep(s, true, 4, false, false, t + 1 + kShortDryMs) == StallEvent::Lift && s.liftTier == 1, "R22 lift: 2 min later, lifted again");
        ShortStall d;
        shortStallStep(d, true, 5, false, true, kMin);
        shortStallStep(d, true, 5, false, true, kMin + kShortDryMs);
        shortStallStep(d, true, 5, false, true, kMin + 2 * kShortDryMs);
        check(shortLifted(d) && d.liftTier == 2, "R22 lift: lifted at five");
        shortStallStep(d, true, 3, false, false, kMin + 3 * kShortDryMs);
        check(shortLifted(d) && d.liftTier == 0, "R22 lift: down to three keeps it, at tier 0");
        shortStallStep(d, true, 4, false, false, kMin + 3 * kShortDryMs + 1);
        check(!shortLifted(d), "R22 lift: back up from three to four ends it");
        ShortStall six;
        shortStallStep(six, true, 3, false, true, kMin);
        shortStallStep(six, true, 3, false, true, kMin + kShortDryMs);
        shortStallStep(six, true, 3, false, true, kMin + 2 * kShortDryMs);
        check(shortLifted(six) && shortStallStep(six, false, 6, false, false, kMin + 3 * kShortDryMs) == StallEvent::None && !shortLifted(six),
              "R22 lift: a full six ends it");
        check(!shortLifted(ShortStall{}), "R22 lift: a reset stall (moveCamp/setCamp) is not lifted");
    }
    // 2: clocks kept across tier changes.
    {
        ShortStall s;
        shortStallStep(s, true, 3, false, true, kMin);
        check(shortStallStep(s, true, 4, false, true, kMin + kMin) == StallEvent::None && s.drySince == kMin, "R22 clocks: a tier change keeps the 2-min clock");
        check(shortStallStep(s, true, 5, false, false, kMin + kShortDryMs) == StallEvent::Notch && s.notch, "R22 clocks: the step-up on time across tiers");
        check(shortStallStep(s, true, 3, false, true, kMin + kShortDryMs + kMin) == StallEvent::None && s.notch && s.stuckSince == kMin + kShortDryMs,
              "R22 clocks: the step-up and its clock kept going 5 -> 3");
        check(maxPullLevel(pullLevels(11, 6, 11, true, 3, 11, s.notch)) == 12 && maxPullLevel(pullLevels(11, 6, 11, true, 5, 11, s.notch)) == 14,
              "R22 clocks: the step-up re-derived from the tier (3: +1, 5: +3)");
        check(shortStallStep(s, true, 4, false, false, kMin + 2 * kShortDryMs) == StallEvent::Lift, "R22 clocks: lifted 4 min from the first refusal");
    }
    // 2: present smoothed: the max over the last 10 s.
    {
        std::vector<PresentSample> rows;
        check(smoothPresent(rows, 0, 5, 11).present == 5, "R22 present: first sample");
        const auto dip = smoothPresent(rows, 2000, 3, 10);
        check(dip.present == 5 && dip.avg == 11, "R22 present: a dip to 3 still counts 5 (with its average)");
        check(smoothPresent(rows, 9999, 3, 10).present == 5, "R22 present: inside 10 s");
        check(smoothPresent(rows, 10000, 3, 10).present == 3, "R22 present: 10 s after, the dip counts");
        check(smoothPresent(rows, 11000, 6, 12).present == 6 && rows.size() == 1, "R22 present: a higher count replaces the lower rows at once");
        for (std::int64_t t = 12000; t < 600000; t += 400)
        {
            smoothPresent(rows, t, static_cast<int>((t / 400) % 6), 11);
        }
        check(rows.size() <= 6, "R22 present: at most one row per count");
        std::vector<PresentSample> two;
        smoothPresent(two, 0, 4, 11);
        smoothPresent(two, 1000, 4, 12);
        check(two.size() == 1 && two.front().at == 1000 && two.front().avg == 12, "R22 present: the same count refreshes its time");
    }
    // 4: the carried mark matches the leader it was set under.
    {
        const std::vector<std::uint32_t> partyA{ kPartyA, 11, 12 };
        const std::vector<std::uint32_t> partyB{ kPartyB, 12, 13 }; // bot 12 left A for B
        check(carriedForParty(kPartyA, kPartyA, partyA), "R22 carried: the same leader");
        check(carriedForParty(kPartyA, 11, partyA), "R22 carried: a lead change inside the party (the old leader still in it)");
        check(!carriedForParty(kPartyA, kPartyB, partyB), "R22 carried: a former member in a new party does not carry it");
        check(!carriedForParty(0, kPartyA, partyA), "R22 carried: no leader stored (pre-R22 mark): no match");
    }

    // S415 R24: a camp whose in-band mobs are all linking packs. The link rule's refusals feed the short stall (the caller
    // passes skipped = cap skip || link skip) and the link stall; both lift at 4 min, so the camp is pulled again.
    {
        using bots::partyready::LinkStall;
        using bots::partyready::linkStallStep;
        ShortStall s;
        LinkStall  l;
        const std::int64_t t0 = 50 * 1000;
        const bool capSkip = false, linkSkip = true; // only the link rule refused anything
        check(shortStallStep(s, true, 4, false, capSkip || linkSkip, t0) == StallEvent::None && s.drySince == t0,
              "R24: a link skip starts the short stall clock (it did not before)");
        check(!linkStallStep(l, false, linkSkip, t0) && l.since == t0, "R24: and the link stall's");
        check(shortStallStep(s, true, 4, false, capSkip || linkSkip, t0 + kShortDryMs) == StallEvent::Notch, "R24: 2 min: the step-up");
        check(!linkStallStep(l, false, linkSkip, t0 + kShortDryMs), "R24: the link rule still holds at 2 min");
        shortStallStep(s, true, 4, false, capSkip || linkSkip, t0 + kShortDryMs + 1);
        check(shortStallStep(s, true, 4, false, capSkip || linkSkip, t0 + 2 * kShortDryMs + 1) == StallEvent::Lift, "R24: 4 min: the short cap lifts");
        check(linkStallStep(l, false, linkSkip, t0 + 2 * kShortDryMs) && l.lifted, "R24: 4 min: the link rule lifts (once)");
        check(bots::partyready::linkRule(4, 2, 12, 14, l.lifted) == bots::partyready::LinkRule::Ok, "R24: lifted: the pack is pullable");
        LinkStall full;
        check(!linkStallStep(full, false, true, t0) && linkStallStep(full, false, true, t0 + bots::partyready::kLinkLiftMs),
              "R24: a full party (no short stall) lifts the link rule at 4 min too");
    }

    // ---- S415 R26: the composition cap's stall (bot_pull_cap.h CompStall) ----
    {
        const std::int64_t t0 = 10 * kMin;
        CompStall          s;
        check(compStallStep(s, 0, false, true, t0) == 0 && s.over == 1, "R26: the composition cap refuses: the clock runs");
        check(compStallStep(s, 0, false, false, t0 + 4 * kMin) == 1, "R26: 4 min with nothing pullable: one level more");
        check(compStallStep(s, 0, false, false, t0 + 8 * kMin) == 2, "R26: 4 more: the cap comes off");
        check(compStallOver(0, 1, 5, false) == 1, "R26 audit: step 1 is +1");
        check(!compStallOver(0, 2, 2, true).has_value() && !compStallOver(1, 2, 4, false).has_value(), "R26 audit: step 2 takes the composition cap off");
        check(shortWindowOver(6, false) == kShortNever, "R26: a full party: never past kShortNever");
        {
            CompStall f;
            compStallStep(f, 1, false, true, t0);
            compStallStep(f, 0, false, true, t0 + 2 * kMin);
            check(compStallStep(f, 1, false, true, t0 + 4 * kMin) == 1, "R26 audit: a low healer flipping in and out of range keeps the clock");
        }
        CompStall moved = s;
        moved           = CompStall{}; // the caller's reset on a camp move
        check(compStallStep(moved, 0, false, false, t0 + 9 * kMin) == 0 && moved.step == 0, "R26: a camp move starts over");
    }

    // ---- S415 R27: too few at camp (bot_pull_cap.h TooFew) ----
    {
        const std::int64_t t0 = 20 * kMin;
        check(tooFewHolds(true, false, 2) && tooFewHolds(true, false, 0), "R27: 2 here (Shishilaru + Sevden): no pull");
        check(!tooFewHolds(true, false, 3), "R27: 3 here (trusts count): pulls");
        check(!tooFewHolds(false, false, 2), "R27: switch off: no hold");
        check(!tooFewHolds(true, true, 1), "R27: exempt (real player / farm): no hold");
        // The hold is a fixed rule: the short cap's lift and the composition escape do not change present.
        {
            ShortStall lifted;
            lifted.liftTier = 0;
            check(shortLifted(lifted) && tooFewHolds(true, false, 2), "R27: a lifted short cap does not release the hold");
            check(!compStallOver(0, 2, 2, false).has_value() && tooFewHolds(true, false, 2), "R27: the composition cap off (step 2) does not release it");
        }
        TooFew s;
        check(tooFewStep(s, true, false, 2, false, t0) == TooFewStep::Hold && s.since == t0, "R27: the clock starts at the first look under 3");
        check(tooFewStep(s, true, false, 2, false, t0 + 9 * kMin) == TooFewStep::Hold, "R27: 9 min: still holding");
        check(tooFewStep(s, true, false, 1, false, t0 + 10 * kMin) == TooFewStep::BreakUp, "R27: 10 min under 3, nobody on the way: break up");
        {
            TooFew w;
            tooFewStep(w, true, false, 2, true, t0);
            check(tooFewStep(w, true, false, 2, true, t0 + 15 * kMin) == TooFewStep::Hold, "R27: a member on the way back holds the break-up");
            check(tooFewStep(w, true, false, 2, false, t0 + 15 * kMin + 1) == TooFewStep::BreakUp,
                  "R27: once nobody is on the way (arrived dead / dropped), the clock already ran: break up");
        }
        {
            TooFew r;
            tooFewStep(r, true, false, 2, false, t0);
            check(tooFewStep(r, true, false, 3, false, t0 + 8 * kMin) == TooFewStep::None && r.since == 0, "R27: refilled to 3: the clock clears");
            check(tooFewStep(r, true, false, 2, false, t0 + 9 * kMin) == TooFewStep::Hold && r.since == t0 + 9 * kMin,
                  "R27: under 3 again: a new 10 min");
            check(tooFewStep(r, true, false, 2, false, t0 + 18 * kMin) == TooFewStep::Hold, "R27: 9 min into the new clock: holding");
        }
        {
            TooFew x;
            tooFewStep(x, true, false, 2, false, t0);
            check(tooFewStep(x, false, false, 2, false, t0 + 11 * kMin) == TooFewStep::None && x.since == 0, "R27: switch turned off: no break-up, clock cleared");
            tooFewStep(x, true, false, 2, false, t0);
            check(tooFewStep(x, true, true, 2, false, t0 + 11 * kMin) == TooFewStep::None, "R27: a real player joined: exempt, no break-up");
        }
        check(huntHeldAway(true, true, true, false), "R27: partied, camp in Valkurm, standing in West Sarutabaruta [S]: no solo hunt");
        check(!huntHeldAway(true, true, true, true), "R27: in the camp zone: hunts as before");
        check(!huntHeldAway(true, true, false, false), "R27: no camp picked yet (forming): as before");
        check(!huntHeldAway(true, false, true, false), "R27: not partied: as before");
        check(!huntHeldAway(false, true, true, false), "R27: switch off: as before");
    }

    // ---- S415 R28 Part A (R27 audit) ----
    {
        const std::int64_t t0 = 5'000'000;
        // A3: on the way holds the break-up for at most 20 min.
        TooFew w;
        tooFewStep(w, true, false, 2, true, t0);
        check(tooFewStep(w, true, false, 2, true, t0 + 19 * kMin) == TooFewStep::Hold, "R28 A3: 19 min, a member on the way: holding");
        check(tooFewStep(w, true, false, 2, true, t0 + 20 * kMin) == TooFewStep::BreakUp, "R28 A3: 20 min, still 'on the way': break up anyway");
        TooFew n;
        tooFewStep(n, true, false, 2, false, t0);
        check(tooFewStep(n, true, false, 2, false, t0 + 10 * kMin) == TooFewStep::BreakUp, "R28 A3: nobody on the way: 10 min as before");

        // A1 / A4: the exemptions.
        TooFewFacts f;
        f.on      = true;
        f.partied = true;
        f.hasCamp = true;
        check(!tooFewExempt(f), "R28: a bot party with a camp picked: held");
        auto g = f;
        g.withPlayer = true;
        check(tooFewExempt(g), "R28 A1: the leader's withPlayer (a real player on another map): exempt");
        g = f;
        g.remoteUnseen = true;
        check(tooFewExempt(g), "R28 A1: split, LoadPartySize above the members listed here: exempt");
        g = f;
        g.realPlayer = true;
        check(tooFewExempt(g), "R28: a real player listed: exempt");
        g = f;
        g.hasCamp = false;
        check(tooFewExempt(g), "R28 A4: no camp picked (band-8 duo recruiting with an autoCamp Pull): exempt");
        g = f;
        g.farm = true;
        check(tooFewExempt(g), "R28: farm: exempt");
        g = f;
        g.on = false;
        check(tooFewExempt(g), "R28: switch off: exempt");
        g = f;
        g.partied = false;
        check(tooFewExempt(g), "R28: no party: exempt");

        // A2: the hunt hold only while the walk can run, never with a real player, and 10 min at most.
        check(huntHeldAway(true, true, true, false, true, false), "R28 A2: walk can run: held");
        check(!huntHeldAway(true, true, true, false, false, false), "R28 A2: split, camp on another map, MOVE_PARTY off: not held (hunts)");
        check(!huntHeldAway(true, true, true, false, true, true), "R28 A2: a real player in the party: not held");
        HuntHold h;
        check(huntHoldStep(h, true, t0, 400) == HuntHoldStep::Hold && h.since == t0, "R28 A2: the hold clock starts");
        // Held on every think (every 2 s here): the clock runs on.
        bool steady = true;
        for (std::int64_t t = t0 + 2000; t < t0 + 9 * kMin; t += 2000)
        {
            steady = steady && huntHoldStep(h, true, t, 400) == HuntHoldStep::Hold && h.since == t0;
        }
        check(steady, "R28 A2: held without a break: one clock");
        check(huntHoldStep(h, true, t0 + 9 * kMin, 400) == HuntHoldStep::Hold, "R28 A2: 9 min: holding");
        for (std::int64_t t = t0 + 9 * kMin + 2000; t < t0 + 10 * kMin; t += 2000)
        {
            (void)huntHoldStep(h, true, t, 400);
        }
        check(huntHoldStep(h, true, t0 + 10 * kMin, 400) == HuntHoldStep::Drop && h.since == 0, "R28 A2: 10 min held: drop the camp");
        check(huntHoldStep(h, true, t0 + 10 * kMin + 1, 400) == HuntHoldStep::Hold && h.since == t0 + 10 * kMin + 1, "R28 A2: a new hold starts a new clock");
        check(huntHoldStep(h, false, t0 + 12 * kMin, 400) == HuntHoldStep::None && h.since == 0, "R28 A2: not held: the clock clears");

        // R29 (3): a hold not seen for more than 5 s (the leader walked its camp route, fought, rested) restarts.
        HuntHold g3;
        check(huntHoldStep(g3, true, t0, 400) == HuntHoldStep::Hold, "R29: held 1 min ...");
        check(huntHoldStep(g3, true, t0 + kMin, 400) == HuntHoldStep::Hold && g3.since == t0 + kMin, "R29: ... a 1 min gap restarts the clock");
        check(huntHoldStep(g3, true, t0 + 10 * kMin + 1000, 400) == HuntHoldStep::Hold && g3.since == t0 + 10 * kMin + 1000,
              "R29: held 1 min, walked 9 min unseen: no drop, a new clock");
        check(huntHoldStep(g3, true, t0 + 10 * kMin + 5000, 400) == HuntHoldStep::Hold && g3.since == t0 + 10 * kMin + 1000, "R29: a 4 s gap keeps the clock");
        check(huntHoldStep(g3, true, t0 + 10 * kMin + 10'001, 400) == HuntHoldStep::Hold && g3.since == t0 + 10 * kMin + 10'001, "R29: a 5.001 s gap restarts it");
        check(huntHoldStep(g3, true, t0 + 10 * kMin + 15'001, 400) == HuntHoldStep::Hold && g3.since == t0 + 10 * kMin + 10'001, "R29: exactly 5 s keeps it");

        // R30 (4): the gap is max(2 x think cadence, 5 s), bot_stall.h's stallGapMs rule.
        check(huntHoldGapMs(400) == 5000 && huntHoldGapMs(2500) == 5000 && huntHoldGapMs(5200) == 10'400, "R30: gap = max(2 x think, 5 s)");
        HuntHold slow; // AWAY_THINK_EVERY 13: a think every 5.2 s
        bool slowSteady = huntHoldStep(slow, true, t0, 5200) == HuntHoldStep::Hold;
        std::int64_t t  = t0 + 5200;
        for (; t < t0 + 10 * kMin; t += 5200)
        {
            slowSteady = slowSteady && huntHoldStep(slow, true, t, 5200) == HuntHoldStep::Hold && slow.since == t0;
        }
        check(slowSteady, "R30: a 5.2 s think cadence keeps one clock (the fixed 5 s restarted it every think)");
        check(huntHoldStep(slow, true, t, 5200) == HuntHoldStep::Drop, "R30: ... and the 10 min drop fires");
        HuntHold slowGap;
        (void)huntHoldStep(slowGap, true, t0, 5200);
        check(huntHoldStep(slowGap, true, t0 + 10'400, 5200) == HuntHoldStep::Hold && slowGap.since == t0, "R30: two slow thinks (10.4 s) keep it");
        check(huntHoldStep(slowGap, true, t0 + 20'801, 5200) == HuntHoldStep::Hold && slowGap.since == t0 + 20'801, "R30: longer restarts it");
        HuntHold fastOld; // the R29 rule still holds for a fast thinker
        (void)huntHoldStep(fastOld, true, t0, 400);
        check(huntHoldStep(fastOld, true, t0 + 5200, 400) == HuntHoldStep::Hold && fastOld.since == t0 + 5200, "R30: a 400 ms thinker: 5.2 s unseen restarts");
    }


    // ---- S415 R32: the bound on a released window (Lirasha, Buburimu: 5 here, avg 12, WHM10 + WAR tank) ----
    {
        // levelOf 13 (highest), six listed (one away), party average 12, present 5 at avg 12. Composition cap: low healer
        // with a melee tank, avg + 1 = lv13. R26 step 2 (cap off) and R22's lift (short cap off): before R32 the window was
        // levelOf + sizeGap(6) under the band = min(18, 17) = lv17 (Sylvestre lv17, four dead).
        const auto pre = pullLevels(13, 6, 12, true, 5, 12, true, true, std::nullopt);
        check(maxPullLevel(pre) == 17, "R32: evidence: unbounded lift + escape gave lv17");
        const auto lv = pullLevels(13, 6, 12, true, 5, 12, true, true, std::nullopt, true, false);
        check(maxPullLevel(lv) == 14 && lv.boundCapped, "R32: lifted + escaped, low healer, 5 here: bounded at avg + 2 = lv14");
        check(lv.level + lv.beforeBound == 17, "R32: the bound's skip window reaches the lifted top (Sylvestre counts as bound-skipped)");
        check(!lv.shortCapped && !lv.healerCapped, "R32: only the bound holds it (short lifted, composition off)");
        // Escape step 1 (low healer: +1 -> +2 = lv14) under a lifted short cap: the composition cap is the binding one.
        const auto s1 = pullLevels(13, 6, 12, true, 5, 12, true, true, std::optional<int>(14), true, false);
        check(maxPullLevel(s1) == 14 && s1.healerCapped && !s1.boundCapped, "R32: step 1 at lv14, the bound not lower");
        // The short step-up alone (5 here: +3 before R32) with a real healer: bounded at +2 for a short party.
        const auto notch = pullLevels(13, 6, 12, true, 5, 12, true, false, std::nullopt, true, true);
        check(maxPullLevel(notch) == 14 && notch.shortCapped, "R32: short step-up at five: avg + 2 (was avg + 3)");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 5, 12, true, false)) == 15, "R32: ... (the unbounded step-up was lv15)");
        // Short party, real healer, lifted: still avg + 2.
        check(maxPullLevel(pullLevels(13, 6, 12, true, 4, 12, true, true, std::nullopt, true, true)) == 14, "R32: four here, real healer, lifted: avg + 2");
        // Three here, no healer, lifted and escaped: avg 10 + 2.
        check(maxPullLevel(pullLevels(11, 6, 10, true, 3, 10, true, true, std::nullopt, true, false)) == 12, "R32: three here, no healer, lifted: avg + 2");
        // A full party: no healer escaped to step 2: avg + 2; a real healer (released): avg + 3; never released: the band.
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12, false, false, std::nullopt, true, false)) == 14, "R32: full, no/low healer, escaped: avg + 2");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12, false, false, std::nullopt, true, true)) == 15, "R32: full, real healer, released: avg + 3");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12)) == 17, "R32: full, real healer, nothing released: the camp band avg + 5");
        check(releaseBoundOver(5, true) == 2 && releaseBoundOver(6, false) == 2 && releaseBoundOver(6, true) == 3 && releaseBoundOver(1, true) == 2,
              "R32: releaseBoundOver table");
        // Switch off: no bound.
        check(maxPullLevel(pullLevels(13, 6, 12, false, 5, 12, true, true, std::nullopt, true, false)) == 17, "R32: switch off: no bound");
        // A bound under the measuring level moves the level down (the weak side follows), toughest 0.
        const auto low = pullLevels(15, 6, 12, true, 5, 10, true, true, std::nullopt, true, false);
        check(low.level == 12 && maxPullLevel(low) == 12 && low.toughest == 0, "R32: bound under levelOf: measured from the bound (avg 10 + 2)");
        // Nobody at camp: the bound is from the party average.
        check(maxPullLevel(pullLevels(13, 6, 12, true, 0, 0, false, true, std::nullopt, true, false)) <= 14, "R32: nobody here: bound from avgAll");
        // S415 R35b: with the con top (switch on) the bound still holds a released non-Full party at min(con top, avg + 2);
        // a full party with a real healer reaches the con top; a con top under the bound wins.
        check(maxPullLevel(pullLevels(13, 6, 12, true, 4, 12, true, true, std::nullopt, true, true, 16)) == 14, "R35b: four here, lifted, con top 16: avg + 2");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12, false, false, std::nullopt, true, false, 16)) == 14, "R35b: full, no healer, escaped: avg + 2");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12, false, false, std::nullopt, true, true, 18)) == 18, "R35b: full, real healer: the con top");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 4, 12, true, true, std::nullopt, true, true, 13)) == 13, "R35b: a con top under the bound wins");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 4, 12, true, true, std::nullopt, false, true, 16)) == 16, "R35b: not released (not boundHere): the con top");
    }

    // ---- S415 R32: only prey above the bound after a lift: the spot is dry ----
    {
        const std::int64_t t0 = 50 * kMin;
        BoundDry d;
        check(!boundDryStep(d, false, false, true, t0) && d.since == 0, "R32 dry: no lift: no clock");
        check(!boundDryStep(d, true, false, false, t0) && d.since == 0, "R32 dry: lifted, nothing refused: no clock");
        check(!boundDryStep(d, true, false, true, t0) && d.since == t0, "R32 dry: a bound refusal starts the clock");
        check(!boundDryStep(d, true, false, false, t0 + kBoundDryMs - 1) && !d.dry, "R32 dry: the mob briefly missing keeps it; 59 s: not dry");
        check(boundDryStep(d, true, false, false, t0 + kBoundDryMs) && d.dry, "R32 dry: 1 min: the spot is dry");
        check(!boundDryStep(d, true, false, true, t0 + 2 * kBoundDryMs) && d.dry, "R32 dry: said once, held");
        check(!boundDryStep(d, true, true, false, t0 + 2 * kBoundDryMs) && !d.dry && d.since == 0, "R32 dry: something pullable clears it");
        BoundDry e;
        (void)boundDryStep(e, true, false, true, t0);
        (void)boundDryStep(e, true, false, true, t0 + kBoundDryMs);
        check(e.dry && !boundDryStep(e, false, false, true, t0 + kBoundDryMs + 1) && !e.dry, "R32 dry: the lift ending (tier up, too few) resets it");

        struct S
        {
            std::uint32_t id{};
        };
        std::vector<S>          row{ { 1 }, { 2 }, { 3 } };
        std::set<std::uint32_t> left{ 1 };
        dropTriedSpots(row, left);
        check(row.size() == 2 && row[0].id == 2 && row[1].id == 3, "R32 spots: a spot left dry is not picked again (no A -> B -> A)");
        left.insert(2);
        left.insert(3);
        std::vector<S> all{ { 1 }, { 2 }, { 3 } };
        dropTriedSpots(all, left);
        check(all.empty(), "R32 spots: every spot tried: nothing left (the camp is outgrown)");
    }

    // ---- S415 R33: where the bound applies, its give-up, and the rows left bound-dry ----
    {
        BoundFacts f;
        f.on        = true;
        f.tableStay = true;
        check(boundApplies(f), "R33 bound: bot-only party on a table-camp stay: bounded");
        f.farm = true;
        check(!boundApplies(f), "R33 bound: farm row: not bounded (item 1)");
        f.farm      = false;
        f.tableStay = false;
        check(!boundApplies(f), "R33 bound: no TableStay / CAMP_TABLE off: not bounded");
        f.tableStay = true;
        f.ordered   = true;
        check(!boundApplies(f), "R33 bound: set_camp camp: not bounded");
        f.ordered    = false;
        f.realPlayer = true;
        check(!boundApplies(f), "R33 bound: a real player in the party: not bounded (item 4)");
        f.realPlayer = false;
        f.on         = false;
        check(!boundApplies(f), "R33 bound: switch off: not bounded");
        // Item 1's farm party: 3 here avg 72, lifted. Not bounded (released=false): the pre-R32 lifted window opens past lv74.
        const auto farmLv = maxPullLevel(pullLevels(72, 3, 72, true, 3, 72, true, true, std::nullopt, false, true));
        check(farmLv > 74 && farmLv <= 77, "R33 bound: a farm party's lift opens the old window (past avg+2, within the band)");
        check(maxPullLevel(pullLevels(72, 3, 72, true, 3, 72, true, true, std::nullopt, true, true)) == 74, "R33 bound: at a table camp: avg+2");
        {
            // R33 audit: a top member exactly at the camp band (toughest 0): the bound lowers the level and must flag it.
            const auto lv = pullLevels(16, 5, 11, true, 5, 11, true, true, std::nullopt, true, false);
            check(maxPullLevel(lv) == 13 && lv.boundCapped, "R33 audit: level lowered by the bound is boundCapped");
        }

        const std::int64_t t0 = 80 * kMin;
        BoundDry d;
        (void)boundDryStep(d, true, false, true, t0);
        check(boundDryStep(d, true, false, false, t0 + kBoundDryMs) && d.dry && d.drySince == t0 + kBoundDryMs, "R33 give-up: dry mark stamped");
        check(!boundGiveUpStep(d, t0 + kBoundDryMs + kBoundGiveUpMs - 1) && d.dry, "R33 give-up: under 5 min dry: held");
        check(boundGiveUpStep(d, t0 + kBoundDryMs + kBoundGiveUpMs) && d.gaveUp && !d.dry, "R33 give-up: 5 min dry, no move: the bound goes (item 2)");
        check(!boundGiveUpStep(d, t0 + kBoundDryMs + 2 * kBoundGiveUpMs), "R33 give-up: said once");
        check(!boundDryStep(d, true, true, false, t0 + 20 * kMin) && d.gaveUp, "R33 give-up: a pull under the old window keeps it off (no dry/give-up loop)");
        check(!boundDryStep(d, true, false, true, t0 + 30 * kMin) && d.gaveUp && !d.dry, "R33 give-up: no new dry mark while given up");
        check(!boundDryStep(d, false, false, false, t0 + 31 * kMin) && !d.gaveUp, "R33 give-up: the lift ending brings the bound back");
        BoundDry n;
        check(!boundGiveUpStep(n, t0 + 60 * kMin), "R33 give-up: never dry: nothing");

        DryRows rows;
        const std::int64_t r0 = 90 * kMin;
        noteDryRow(rows, 7, 3, r0); // A left dry
        check(dryRowLeft(rows, 7, 3, r0 + kMin) == kDryRowMs - kMin, "R33 rows: A left bound-dry is avoided (no A <-> B ping-pong, item 3)");
        check(dryRowLeft(rows, 7, 4, r0 + kMin) == 0, "R33 rows: another row is not");
        check(dryRowLeft(rows, 8, 3, r0 + kMin) == 0, "R33 rows: another leader's party is not");
        noteDryRow(rows, 7, 4, r0 + 5 * kMin); // B left dry too
        check(dryRowLeft(rows, 7, 3, r0 + 6 * kMin) > 0 && dryRowLeft(rows, 7, 4, r0 + 6 * kMin) > 0, "R33 rows: A and B both out: no loop");
        check(dryRowLeft(rows, 7, 3, r0 + kDryRowMs) == 0 && dryRowLeft(rows, 7, 4, r0 + kDryRowMs) > 0, "R33 rows: A expires after 30 min");
        check(dryRowLeft(rows, 7, 4, r0 + 5 * kMin + kDryRowMs) == 0 && rows.empty(), "R33 rows: all expired: pruned");

        DryRows moved;
        noteDryRow(moved, 7, 3, r0);
        noteDryRow(moved, 7, 4, r0 + 5 * kMin);
        noteDryRow(moved, 9, 3, r0 + kMin); // the new leader already had a later mark on A
        takeDryRows(moved, 7, 9);
        check(dryRowLeft(moved, 9, 3, r0 + kMin) == kDryRowMs, "lead change: the new leader's later mark stays");
        check(dryRowLeft(moved, 9, 4, r0 + kMin) > 0, "lead change: B came with the party");
        check(dryRowLeft(moved, 7, 3, r0 + kMin) == 0 && moved.find(7) == moved.end(), "lead change: the old leader does not keep the camp");
        check(dryRowLeft(moved, 8, 3, r0 + kMin) == 0, "lead change: another party is not");
        takeDryRows(moved, 0, 9);
        takeDryRows(moved, 9, 9);
        check(dryRowLeft(moved, 9, 4, r0 + kMin) > 0, "lead change: a no-op move leaves the party rows");

        DryRows older;
        noteDryRow(older, 7, 3, r0 + kMin); // from: later expiry on A
        noteDryRow(older, 7, 4, r0);
        noteDryRow(older, 9, 3, r0); // to: earlier expiry on A
        takeDryRows(older, 7, 9);
        check(dryRowLeft(older, 9, 3, r0 + kMin) == kDryRowMs, "lead change: the old leader's later mark overwrites");
        check(dryRowLeft(older, 9, 4, r0 + kMin) > 0, "lead change: the old leader's other row still comes");
        check(older.find(7) == older.end(), "lead change: the old leader does not keep a later mark");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
