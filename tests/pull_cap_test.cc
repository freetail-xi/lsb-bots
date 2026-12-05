// S415 R19: the camp band, the short-party cap, the party rest trigger and the wipe mark (bot_pull_cap.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/pull_cap_test.cc -o /tmp/pull_cap_test && /tmp/pull_cap_test

#include "bot_pull_cap.h"

#include <cstdint>
#include <iostream>
#include <map>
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
        check(lv.level + lv.uncapped == 14, "on: without the cap 14 (size gap of four)");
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
        markUnsafe(rows, kValkurm, 11, 0);
        check(unsafeLeft(rows, kValkurm, 11, 0) == kUnsafeMs, "unsafe: 30 min for that level");
        check(unsafeLeft(rows, kValkurm, 9, 10 * kMin) == 20 * kMin, "unsafe: and below");
        check(unsafeLeft(rows, kValkurm, 12, 0) == 0, "unsafe: a higher party may camp there");
        check(unsafeLeft(rows, kWSaru, 11, 0) == 0, "unsafe: other zones are not marked");
        check(unsafeLeft(rows, kValkurm, 11, kUnsafeMs) == 0, "unsafe: expires after 30 min");
        markUnsafe(rows, kValkurm, 12, 5 * kMin);
        check(rows.size() == 1 && unsafeLeft(rows, kValkurm, 11, 5 * kMin) == kUnsafeMs, "unsafe: a new mark replaces a lower one");
        markUnsafe(rows, kWSaru, 12, kUnsafeMs + 6 * kMin);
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
        markUnsafe(rows, kValkurm, level, 0);
        check(unsafeLeft(rows, kValkurm, partyAvg, kMin) > 0, "R20 mark: the head-out average is covered");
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

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
