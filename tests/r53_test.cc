// S415 R53: the repeat-wipe guard (bot_pull_cap.h noteRepeatWipe, markUnsafe's forMs), the low-healer MP floor
// (bot_party_ready.h healerFloorFor), the link test along the pull's path (pathDist2 / linksOnPath) and the no-tank
// composition (bot_party_comp.h compOf). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/r53_test.cc -o /tmp/r53_test && /tmp/r53_test

#include "bot_party_comp.h"
#include "bot_party_ready.h"
#include "bot_pull_cap.h"

#include <algorithm>
#include <cmath>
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

constexpr std::int64_t  kMin     = 60 * 1000;
constexpr std::uint32_t kKaffo   = 101;
constexpr std::uint32_t kOther   = 202;
constexpr std::uint16_t kWSaruS  = 95;
constexpr std::uint16_t kGhelsba = 140;

} // namespace

int main()
{
    using namespace bots;

    // ---- 1. repeat wipes (Kaffokiffa, West Sarutabaruta [S], 41.5.32: 12:17, 12:47, 12:57, 13:54, 14:32) ----
    {
        std::vector<pullcap::WipeRow> rows;
        const std::int64_t t1217 = 0;
        check(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, t1217) == 1 && !pullcap::repeatWipe(1), "R53 guard: the first wipe only marks 30 min");
        check(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, t1217 + 2 * kMin) == 0, "R53 guard: a second mark of the same wipe (2 min) counts once (R52c: 0)");
        const int at1247 = pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, t1217 + 30 * kMin);
        check(at1247 == 2 && pullcap::repeatWipe(at1247), "R53 guard: the second wipe within 60 min fires (12:47)");
        check(pullcap::noteRepeatWipe(rows, kOther, kWSaruS, t1217 + 31 * kMin) == 1, "R53 guard: another party's wipe is its own");
        check(pullcap::noteRepeatWipe(rows, kKaffo, kGhelsba, t1217 + 32 * kMin) == 1, "R53 guard: another zone is its own");
        check(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, t1217 + 40 * kMin) == 3, "R53 guard: a third wipe in the hour renews it (12:57)");
        check(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, t1217 + 200 * kMin) == 1, "R53 guard: wipes older than 60 min are pruned");
    }
    {
        std::vector<pullcap::WipeRow> rows;
        pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, 0);
        check(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, 61 * kMin) == 1, "R53 guard: two wipes 61 min apart do not fire");
    }
    check(pullcap::repeatGuardLevel(14) == 19, "R53 guard: marked at the level + 5 (the party keeps levelling)");
    {
        std::vector<pullcap::UnsafeCamp> rows;
        pullcap::markUnsafe(rows, kKaffo, kWSaruS, 14, 0);
        pullcap::markUnsafe(rows, kKaffo, kWSaruS, pullcap::repeatGuardLevel(14), 0, pullcap::kRepeatGuardMs);
        check(pullcap::unsafeLeft(rows, kKaffo, kWSaruS, 15, 100 * kMin) == pullcap::kRepeatGuardMs - 100 * kMin,
              "R53 guard: the 3-h mark covers avg 15 at 100 min");
        pullcap::markUnsafe(rows, kKaffo, kWSaruS, 15, 110 * kMin);
        check(pullcap::unsafeLeft(rows, kKaffo, kWSaruS, 15, 110 * kMin) == pullcap::kRepeatGuardMs - 110 * kMin,
              "R53 guard: a later 30-min mark does not shorten it");
        check(pullcap::unsafeLeft(rows, kKaffo, kWSaruS, 15, pullcap::kRepeatGuardMs) == 0, "R53 guard: over after 3 h");
        check(pullcap::unsafeLeft(rows, kOther, kWSaruS, 15, kMin) == 0, "R53 guard: other parties are not marked");
    }
    {
        // The R20 rule is unchanged: a higher, later 30-min mark still replaces a lower one.
        std::vector<pullcap::UnsafeCamp> rows;
        pullcap::markUnsafe(rows, kKaffo, kGhelsba, 11, 0);
        pullcap::markUnsafe(rows, kKaffo, kGhelsba, 12, 5 * kMin);
        check(rows.size() == 1 && pullcap::unsafeLeft(rows, kKaffo, kGhelsba, 11, 5 * kMin) == pullcap::kUnsafeMs, "R53: 30-min marks replace as before");
    }

    // ---- 2. the low-healer MP floor ----
    check(partyready::healerFloorFor(false) == 60 && partyready::healerFloorFor(true) == 70, "R53 floor: off, the R36 floors");
    check(partyready::healerFloorFor(false, true) == 90 && partyready::healerFloorFor(true, true) == 90, "R53 floor: a low healer under the cap: 90");
    {
        std::vector<partyready::ReadyMember> m(2);
        m[0].name   = "Fayie";
        m[0].healer = true;
        m[0].mpp    = 75;
        m[1].name   = "Olie";
        m[1].tank   = true;
        check(partyready::readyCheck(m, 0, partyready::healerFloorFor(false)).hold == partyready::Hold::None, "R53 floor: 75% passed before");
        check(partyready::readyCheck(m, 0, partyready::healerFloorFor(false, true)).hold == partyready::Hold::HealerMP, "R53 floor: 75% holds a low healer");
    }

    // ---- 3. links along the pull ----
    // Target at (0,0), camp at (40,0). A mate at (20,6) is 6 from the path, 20 from the target.
    check(partyready::pathDist2(20.0f, 6.0f, 0.0f, 0.0f, 40.0f, 0.0f) == 36.0f, "R53 path: distance to the middle of the path");
    check(partyready::pathDist2(-3.0f, 4.0f, 0.0f, 0.0f, 40.0f, 0.0f) == 25.0f, "R53 path: behind the target: distance to the target");
    check(partyready::pathDist2(43.0f, 4.0f, 0.0f, 0.0f, 40.0f, 0.0f) == 25.0f, "R53 path: past the camp: distance to the camp");
    check(partyready::pathDist2(1.0f, 1.0f, 5.0f, 5.0f, 5.0f, 5.0f) == 32.0f, "R53 path: a zero-length path is a point");
    check(partyready::linksOnPath(36.0f, 10.0f, 0.0f), "R53 path: within the 10-yalm link radius of the path links");
    check(!partyready::linksOnPath(121.0f, 10.0f, 0.0f), "R53 path: 11 away does not");
    check(!partyready::linksOnPath(36.0f, 10.0f, 12.0f), "R53 path: a mate 12 above the path does not");
    check(!partyready::linksOnPath(0.0f, 0.0f, 0.0f), "R53 path: a link radius of 0 never links");

    // ---- 4. no tank job (Dramund, Valkurm 41.5.32: WHM11 RDM15 BLM12 RDM11 THF10 BLM12, Hill_Lizard lv17 twice) ----
    {
        using namespace partycomp;
        constexpr std::uint8_t kTHF = 6;
        constexpr std::uint8_t kBLM = 4;
        const auto c = compOf({ { kWHM, 11 }, { kRDM, 15 }, { kBLM, 12 }, { kRDM, 11 }, { kTHF, 10 }, { kBLM, 12 } });
        check(c.healer && c.lowHealer && c.meleeTank, "R53 comp: no tank job counts as a melee tank");
        check(healerCapOver(c, true) == kLowHealerFullOver && lowHealerFull(c, false), "R53 comp: capped avg + 1, Mid, no linking packs");
        const auto pld = compOf({ { kPLD, 15 }, { kWHM, 11 }, { kTHF, 10 } });
        check(!pld.meleeTank && !healerCapOver(pld, true).has_value(), "R53 comp: a curing PLD tank is still exempt");
        const auto whm = compOf({ { kWHM, 20 }, { kBLM, 18 }, { kTHF, 18 } });
        check(whm.meleeTank && !healerCapOver(whm, true).has_value(), "R53 comp: a real healer with no tank is not capped");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    // ---- S415 R52c ----
    {
        // agy R53 #5: the spread-wipe mark of the 2nd wipe does not fire the guard again.
        std::vector<pullcap::WipeRow> rows;
        pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, 0);
        check(pullcap::repeatWipe(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, 30 * kMin)), "R52c guard: the 2nd wipe fires");
        check(!pullcap::repeatWipe(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, 30 * kMin + 30'000)), "R52c guard: its 2nd mark 30 s later does not");
        check(pullcap::noteRepeatWipe(rows, kKaffo, kWSaruS, 40 * kMin) == 3, "R52c guard: a real 3rd wipe still counts 3");
    }
    {
        // agy R53 #3: a ramp from the camp (0, y 0) to the target (40, y 20).
        const float t = partyready::pathT(20.0f, 0.0f, 40.0f, 0.0f, 0.0f, 0.0f);
        check(t == 0.5f, "R52c path: the middle of the ramp is t 0.5");
        check(partyready::pathRise(10.0f, t, 20.0f, 0.0f) == 0.0f, "R52c path: a mate on the ramp is 0 above it (was 10 from an end)");
        check(partyready::linksOnPath(0.0f, 10.0f, partyready::pathRise(10.0f, t, 20.0f, 0.0f)), "R52c path: and links");
        const float t2 = partyready::pathT(18.0f, 0.0f, 40.0f, 0.0f, 0.0f, 0.0f);
        check(std::abs(partyready::pathRise(0.0f, t2, 20.0f, 0.0f) + 9.0f) < 1e-4f, "R52c path: a mate 9 under the ramp is 9 below it");
        check(!partyready::linksOnPath(0.0f, 10.0f, partyready::pathRise(0.0f, t2, 20.0f, 0.0f)), "R52c path: and does not link (was rise 0)");
        check(partyready::pathT(1.0f, 1.0f, 5.0f, 5.0f, 5.0f, 5.0f) == 0.0f, "R52c path: a zero-length path is t 0");
    }
    {
        // agy R53 #4: the count stops where linkRule's answer is settled; below it the answer is the same.
        bool same = true;
        for (const bool none : { false, true })
        {
            for (int present = 1; present <= 6; ++present)
            {
                const int limit = partyready::linkCountLimit(none, present);
                for (int n = 0; n <= 8; ++n)
                {
                    const int  capped = std::min(n, limit);
                    const auto verdict = [&](const int k)
                    { return none && k > 0 ? partyready::LinkRule::Short : partyready::linkRule(present, k, 12, 14); };
                    const auto highVerdict = [&](const int k)
                    { return none && k > 0 ? partyready::LinkRule::Short : partyready::linkRule(present, k, 14, 14); };
                    same = same && verdict(capped) == verdict(n) && highVerdict(capped) == highVerdict(n);
                }
            }
        }
        check(same, "R52c links: the capped count gives the same verdict for every party size, mob level and count");
        check(partyready::linkCountLimit(false, 6) == 3 && partyready::linkCountLimit(false, 4) == 1 && partyready::linkCountLimit(true, 6) == 1,
              "R52c links: limits 3 (full), 1 (short or linksNone)");
    }
    return gFailed == 0 ? 0 : 1;
}
