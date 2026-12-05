// S415 R25: party composition (healer detection by job and level, the cap with no healer or a low one, the healer
// seat and the head-out hold; bot_party_comp.h with bot_pull_cap.h), the ready-cap clock across hold reasons and the
// waiver (bot_party_ready.h), the member mission hold, and the inviter's zone-in hold (bot_join_guard.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_comp_test.cc -o /tmp/party_comp_test && /tmp/party_comp_test

#include "bot_join_guard.h"
#include "bot_party_comp.h"
#include "bot_party_ready.h"
#include "bot_pull_cap.h"

#include <cstdint>
#include <iostream>
#include <optional>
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

using namespace bots::partycomp;

constexpr std::uint8_t kMNK = 2;
constexpr std::uint8_t kBLM = 4;
constexpr std::uint8_t kTHF = 6;
constexpr std::uint8_t kBRD = 10;

constexpr std::int64_t kSec = 1000;

} // namespace

int main()
{
    // ---- Healer detection by main job and level ----
    {
        check(castsCureAt(kWHM, 1), "WHM1 cures");
        check(!castsCureAt(kRDM, 2) && castsCureAt(kRDM, 3), "RDM cures from 3");
        check(!castsCureAt(kPLD, 4) && castsCureAt(kPLD, 5), "PLD cures from 5");
        check(!castsCureAt(kSCH, 4) && castsCureAt(kSCH, 5), "SCH cures from 5");
        check(!castsCureAt(kWAR, 75) && !castsCureAt(kBLM, 75) && !castsCureAt(kBRD, 75) && !castsCureAt(kTHF, 75), "WAR/BLM/BRD/THF never");
        check(!castsCureAt(0, 10), "no job: no");
    }

    // ---- Ghaali's party: WAR10 x4, MNK10, THF10 (no healer) ----
    const std::vector<Member> ghaali{ { kWAR, 10 }, { kWAR, 10 }, { kWAR, 10 }, { kMNK, 10 }, { kWAR, 10 }, { kTHF, 10 } };
    {
        const auto c = compOf(ghaali);
        check(!c.healer && c.healerTop == 0 && c.meleeTank && c.members == 6, "Ghaali: no healer, WAR tank");
        check(healerCapOver(c) == 0 && capWhy(c) == CapWhy::NoHealer, "Ghaali: cap at avg + 0");
        check(healerFirst(c), "Ghaali: recruit a healer first");
        // 5 at camp, avg 10: the short cap alone allows avg + 2 = lv12 (the Tiny_Lycopodium lv12 that killed Ghaali).
        const auto shortOnly = bots::pullcap::pullLevels(10, 6, 10, true, 5, 10);
        check(bots::pullcap::maxPullLevel(shortOnly) == 12 && !shortOnly.healerCapped, "Ghaali: short cap alone: up to lv12");
        const auto lv = bots::pullcap::pullLevels(10, 6, 10, true, 5, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(lv) == 10 && lv.healerCapped, "Ghaali: no healer: up to lv10 (Tiny_Lycopodium lv12 refused)");
        check(lv.level + lv.beforeHealer == 12, "Ghaali: beforeHealer is the short cap's own top (lv12)");
        check(lv.shortCapped, "Ghaali: the short cap is still in force under it");
        // The short cap lifted (R22): the composition cap still holds.
        const auto lifted = bots::pullcap::pullLevels(10, 6, 10, true, 5, 10, false, true, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(lifted) == 10 && lifted.healerCapped, "Ghaali: a lifted short cap does not lift the healer cap");
        // The step-up (notch) does not either.
        const auto notched = bots::pullcap::pullLevels(10, 6, 10, true, 4, 10, true, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(notched) == 10, "Ghaali: the short step-up does not pass the healer cap");
        // Switch off: no composition cap.
        const auto off = bots::pullcap::pullLevels(10, 6, 10, false, 5, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(!off.healerCapped && bots::pullcap::maxPullLevel(off) == 15, "switch off: the healer cap is not applied");
    }

    // ---- A full melee party with its highest member above the average ----
    {
        const std::vector<Member> six{ { kWAR, 11 }, { kWAR, 10 }, { kMNK, 10 }, { kTHF, 10 }, { kWAR, 10 }, { kMNK, 9 } };
        const auto c  = compOf(six);
        const auto lv = bots::pullcap::pullLevels(11, 6, 10, true, 6, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(lv) == 10 && lv.level == 10 && lv.toughest == 0, "full melee: the level moves down to the cap, lv10");
        check(lv.level + lv.uncapped == 15 && lv.level + lv.beforeHealer == 15, "full melee: the uncapped top is unchanged (lv15)");
        const auto none = bots::pullcap::pullLevels(11, 6, 10, true, 6, 10);
        check(bots::pullcap::maxPullLevel(none) == 15, "full party without the rule: lv15");
    }

    // ---- Mahvi's party: WAR10 x4 + RDM10 (a low healer, a melee tank) ----
    {
        const std::vector<Member> mahvi{ { kWAR, 10 }, { kRDM, 10 }, { kWAR, 10 }, { kWAR, 10 }, { kWAR, 10 } };
        const auto c = compOf(mahvi);
        check(c.healer && c.healerTop == 10 && c.meleeTank, "Mahvi: RDM10 healer, WAR tank");
        check(healerCapOver(c) == 1 && capWhy(c) == CapWhy::LowHealer, "Mahvi: cap at avg + 1");
        check(!healerFirst(c), "Mahvi: has a healer (no healer-first recruit)");
        const auto lv = bots::pullcap::pullLevels(10, 5, 10, true, 5, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(lv) == 11, "Mahvi: 5 here: up to lv11 (the short cap alone: lv12)");
        const auto three = bots::pullcap::pullLevels(10, 5, 10, true, 3, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(three) == 10 && !three.healerCapped, "Mahvi: 3 here: the short cap (lv10) is the lower one");
    }

    // ---- Edges of the low-healer rule ----
    {
        check(!healerCapOver(compOf({ { kWAR, 12 }, { kWHM, 13 } })).has_value(), "WHM13 + WAR: not low (over 12): no cap");
        check(healerCapOver(compOf({ { kWAR, 12 }, { kWHM, 12 } })) == 1, "WHM12 + WAR tank: avg + 1");
        check(!healerCapOver(compOf({ { kPLD, 10 }, { kWAR, 10 }, { kMNK, 10 } })).has_value(), "PLD10 tank cures: a healer, not a melee tank: no cap");
        check(!healerCapOver(compOf({ { kWHM, 10 }, { kBLM, 10 }, { kTHF, 10 } })).has_value(), "WHM10, no tank job: no melee tank, no cap");
        check(healerCapOver(compOf({ { kRDM, 2 }, { kWAR, 10 } })) == 0, "RDM2 is no healer (Cure at 3): avg + 0");
        check(healerCapOver(compOf({ { kRDM, 10 }, { kNIN, 10 }, { kWAR, 12 } })) == 1, "NIN beats WAR for the tank: still melee");
        check(compOf({ { kPLD, 4 }, { kWAR, 10 } }).meleeTank && !compOf({ { kPLD, 4 }, { kWAR, 10 } }).healer,
              "PLD4 (no Cure yet) tanks as melee, no healer");
        check(healerCapTop(0, 0, 11) == 11, "nobody at camp yet: the whole party's average");
        check(!healerCapTop(std::nullopt, 10, 10).has_value(), "no cap: none");
    }

    // ---- Recruit seat and head-out hold ----
    {
        const auto none = compOf(ghaali);
        const auto with = compOf({ { kWAR, 10 }, { kWHM, 10 } });
        check(!seatHeldForHealer(none, 4), "4 members: any role may join");
        check(seatHeldForHealer(none, 5), "5 members, no healer: the last seat is a healer's");
        check(!seatHeldForHealer(none, 6), "full: no seat to hold");
        check(!seatHeldForHealer(with, 5), "with a healer: no seat held");
        check(headOutWaitsForHealer(none, 0) && headOutWaitsForHealer(none, kHealerWaitSec - 1), "no healer: head-out waits");
        check(!headOutWaitsForHealer(none, kHealerWaitSec), "after 10 min it goes (capped)");
        check(!headOutWaitsForHealer(with, 0), "with a healer: no wait");
    }

    // ---- The ready cap clock across hold reasons (Olympe: 870 s on "Waiting for Gumgar to get here") ----
    {
        using bots::partyready::readyHoldStep;
        std::int64_t since = 0;
        const std::int64_t t0 = 100 * kSec;
        check(!readyHoldStep(since, true, t0) && since == t0, "new camp hold starts the clock");
        check(!readyHoldStep(since, true, t0 + 5 * kSec) && since == t0, "reason changes to 'away': the clock keeps running");
        check(!readyHoldStep(since, true, t0 + 299 * kSec), "away 4:59: still held");
        check(readyHoldStep(since, true, t0 + 300 * kSec), "away at 5:00: the cap runs out (not 870 s)");
        std::int64_t other = t0;
        check(!readyHoldStep(other, false, t0 + 10 * kSec) && other == 0, "a ready look stops the clock");
        check(!readyHoldStep(other, true, t0 + 11 * kSec) && other == t0 + 11 * kSec, "the next hold starts a new clock");
        using bots::partyready::waiverEnds;
        check(!waiverEnds(true, false, false), "waived and still away: stays waived");
        check(!waiverEnds(false, false, false), "in the zone, not at camp: stays waived");
        check(!waiverEnds(false, true, true), "at camp, weakened: stays waived");
        check(waiverEnds(false, true, false), "at camp alive: waited on again");
    }

    // ---- Member mission trips while camped (Gumgar's "following" trip) ----
    {
        using bots::partyready::memberTripHeld;
        check(memberTripHeld(true, true, false, false), "Gumgar: member, camp held, leader on no mission: held");
        check(!memberTripHeld(true, true, false, true), "leader at its circle: following goes");
        check(!memberTripHeld(true, true, true, false), "leader on a trip of its own: following goes");
        check(!memberTripHeld(false, true, false, false), "the leader itself: not held here");
        check(!memberTripHeld(true, false, false, false), "no camp: not held here");
    }

    // ---- The inviter's zone-in hold (Duplicate entry '274') ----
    {
        using bots::inviterHolds;
        check(inviterHolds(false, 1149), "Mahvi: invite 1.15 s after the zone-in: held");
        check(inviterHolds(true, -1), "zoning: held");
        check(inviterHolds(false, 0), "the zone-in tick: held");
        check(!inviterHolds(false, bots::kInviterSettleMs), "3 s after: sent");
        check(!inviterHolds(false, -1), "no zone-in known, not zoning: sent");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
