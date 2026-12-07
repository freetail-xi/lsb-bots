// S415 R25: party composition (healer detection by job and level, the cap with no healer or a low one, the healer
// seat and the head-out hold; bot_party_comp.h with bot_pull_cap.h), the ready-cap clock across hold reasons and the
// waiver (bot_party_ready.h), the member mission hold, and the inviter's zone-in hold (bot_join_guard.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_comp_test.cc -o /tmp/party_comp_test && /tmp/party_comp_test

#include "bot_join_guard.h"
#include "bot_party_comp.h"
#include "bot_party_ready.h"
#include "bot_prey_window.h"
#include "bot_pull_cap.h"
#include "tests/base_exp_table.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <string>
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
        // S415 R42: an RDM10 is a low healer: the recruit pass looks for one that is not (a WHM13+) first.
        check(healerFirst(c) && c.lowHealer, "R42 Mahvi: only a low healer (RDM10): healer-first recruit for a better one");
        const auto lv = bots::pullcap::pullLevels(10, 5, 10, true, 5, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(lv) == 11, "Mahvi: 5 here: up to lv11 (the short cap alone: lv12)");
        const auto three = bots::pullcap::pullLevels(10, 5, 10, true, 3, 10, false, false, healerCapTop(healerCapOver(c), 10, 10));
        check(bots::pullcap::maxPullLevel(three) == 10 && !three.healerCapped, "Mahvi: 3 here: the short cap (lv10) is the lower one");
        // S415 R38 (PULL_CLOCK_V2, fullOk): 5 is not Full: the cap stays.
        check(healerCapOver(c, true) == 1 && !lowHealerFull(c, false), "R38: Mahvi (5): still capped with the Full exception on");
        // a sixth member: Full with a low healer: no cap with the exception, the R25 cap without it.
        auto six = mahvi;
        six.push_back({ kWAR, 10 });
        const auto c6 = compOf(six);
        check(lowHealerFull(c6, false) && healerCapOver(c6, true) == kLowHealerFullOver, "R42: Mahvi + 1 (6): low-healer Full cap avg+1 (R41: avg+3, R38: none)");
        check(healerCapOver(c6) == 1, "R38: Mahvi + 1 (6), switch off: the R25 cap as before");
        // 6 in the party, 5 here (one away): the cap stays.
        six.back().healerHere = false;
        check(healerCapOver(compOf(six), true) == 1, "R38: 6 in the party, 5 here: capped");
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

    // ---- The ready cap clock (Olympe: 870 s on "Waiting for Gumgar to get here"). S415 R26: one clock per hold ----
    {
        using bots::partyready::readyHoldStep;
        std::int64_t since = 0;
        std::string  key;
        const std::int64_t t0 = 100 * kSec;
        check(!readyHoldStep(since, key, "camp", t0) && since == t0, "new camp hold starts the clock");
        check(!readyHoldStep(since, key, "away:Gumgar", t0 + 5 * kSec) && since == t0 + 5 * kSec, "R26: reason changes to 'away': a new clock");
        check(!readyHoldStep(since, key, "away:Gumgar", t0 + 304 * kSec), "away 4:59: still held");
        check(readyHoldStep(since, key, "away:Gumgar", t0 + 305 * kSec), "away at 5:00: the cap runs out (not 870 s)");
        std::int64_t other = t0;
        std::string  okey  = "x";
        check(!readyHoldStep(other, okey, "", t0 + 10 * kSec) && other == 0 && okey.empty(), "a ready look stops the clock");
        check(!readyHoldStep(other, okey, "x", t0 + 11 * kSec) && other == t0 + 11 * kSec, "the next hold starts a new clock");
        using bots::partyready::waiverEnds;
        check(!waiverEnds(true, false, false), "waived and still away: stays waived");
        check(!waiverEnds(false, false, false), "in the zone, not at camp: stays waived");
        check(!waiverEnds(false, true, true), "at camp, weakened: stays waived");
        check(waiverEnds(false, true, false), "at camp alive: waited on again");
    }

    // ---- S415 R26 item 3: a healer counts for the composition cap only alive and at camp ----
    {
        const std::vector<Member> deadHealer{ { kWAR, 10 }, { kWAR, 10 }, { kWHM, 12, false }, { kMNK, 10 } };
        const auto dead = compOf(deadHealer);
        check(!dead.healer && dead.healerTop == 0 && healerCapOver(dead) == 0, "R26: a dead / away WHM12: no healer, cap avg + 0");
        const std::vector<Member> back{ { kWAR, 10 }, { kWAR, 10 }, { kWHM, 12, true }, { kMNK, 10 } };
        check(compOf(back).healer && healerCapOver(compOf(back)) == 1, "R26: the WHM12 back at camp: a low healer, avg + 1");
        const std::vector<Member> twoRdm{ { kWAR, 10 }, { kRDM, 20, false }, { kRDM, 10, true } };
        check(compOf(twoRdm).healerTop == 10, "R26: the healer level is the present healer's (RDM20 away, RDM10 here)");
        check(compOf({ { kPLD, 10, false }, { kWAR, 10 } }).meleeTank == false, "R26: the tank is read from every member (an away PLD still tanks)");
        check(compOf(ghaali).members == 6, "R26: every member still counted");
    }

    // ---- S415 R26 item 1: the composition cap's escape (Ghaali camped forever on +1..+5 prey) ----
    {
        using namespace bots::pullcap;
        const auto c    = compOf(ghaali);
        const auto over = healerCapOver(c); // 0
        CompStall  st;
        const std::int64_t t0 = 1000 * kSec;
        const std::int64_t m4 = 4 * 60 * kSec;
        check(compStallStep(st, over, false, true, t0) == 0 && st.since == t0, "R26: a composition refusal starts the clock");
        check(compStallStep(st, over, false, false, t0 + m4 - 1) == 0, "R26: 3:59 nothing pullable: no step");
        check(compStallStep(st, over, false, false, t0 + m4) == 1 && st.step == 1, "R26: 4 min: one level more");
        // 5 here, avg 10: step 1 = lv11, step 2 = the short cap's window (5 here: +2 = lv12).
        auto lv = pullLevels(10, 6, 10, true, 5, 10, false, false, healerCapTop(compStallOver(over, st.step, 5, false), 10, 10));
        check(maxPullLevel(lv) == 11 && lv.healerCapped, "R26: step 1: Ghaali pulls up to lv11");
        check(compStallStep(st, over, false, false, t0 + 2 * m4 - 1) == 0, "R26: 7:59: still step 1");
        check(compStallStep(st, over, false, false, t0 + 2 * m4) == 2 && st.step == 2, "R26: 8 min: up to the short cap");
        lv = pullLevels(10, 6, 10, true, 5, 10, false, false, healerCapTop(compStallOver(over, st.step, 5, false), 10, 10));
        check(maxPullLevel(lv) == 12 && !lv.healerCapped, "R26: step 2: the short cap's lv12, the composition cap no longer lower");
        // A lifted short cap: step 2 still never past the short cap's window.
        const auto lifted = pullLevels(10, 6, 10, true, 5, 10, false, true, healerCapTop(compStallOver(over, 2, 5, false), 10, 10));
        check(!lifted.healerCapped, "R26 audit: step 2 takes the composition cap off (other caps still apply)");
        // A full melee party: the window is kShortNever (avg + 3).
        const auto full = pullLevels(10, 6, 10, true, 6, 10, false, false, healerCapTop(compStallOver(over, 2, 6, false), 10, 10));
        check(!full.healerCapped && maxPullLevel(full) <= 15, "R26 audit: full party, step 2: composition cap off, the camp band still bounds it");
        check(compStallStep(st, over, false, true, t0 + 3 * m4) == 0 && st.step == 2, "R26: no step past 2");
        // A healer arrives: the cap changes, the stall starts over.
        check(compStallStep(st, std::optional<int>(1), false, true, t0 + 3 * m4) == 0 && st.step == 2,
              "R26 audit: the cap's value changing (0 -> 1) keeps the stall (no reset on flapping)");
        check(compStallStep(st, std::nullopt, false, false, t0 + 3 * m4) == 0 && st.step == 0 && st.over == -1, "R26: a real healer: no cap, no stall");
        // Something pullable stops the clock.
        CompStall p;
        compStallStep(p, over, false, true, t0);
        check(compStallStep(p, over, true, false, t0 + m4) == 0 && p.since == 0, "R26: a pull resets the clock");
        // Nothing refused: the clock never starts (camp empty of prey is not the cap's doing).
        CompStall e;
        check(compStallStep(e, over, false, false, t0) == 0 && e.since == 0 && compStallStep(e, over, false, false, t0 + 2 * m4) == 0,
              "R26: no refusal: no clock");
        // Low healer (avg + 1), 3 here: the short window (avg + 0) is lower; the steps never raise past the cap's own over.
        check(compStallOver(1, 1, 3, false) == 2 && !compStallOver(1, 2, 3, false).has_value(), "R26 audit: low healer: +1 then off");
        check(compStallOver(0, 1, 3, false) == 1 && !compStallOver(0, 2, 4, true).has_value(), "R26 audit: no healer: +1 then off");
        check(!compStallOver(std::nullopt, 2, 5, false).has_value(), "R26: no cap stays no cap");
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


    // ---- S415 R32: Lirasha's party (5 here, avg 12, WHM10 + WAR tank): no stall releases it past avg + 2 ----
    {
        using namespace bots::pullcap;
        const std::vector<Member> lirasha{ { kWHM, 10 }, { kWAR, 13 }, { kWAR, 12 }, { kMNK, 13 }, { kTHF, 12 } };
        const auto c    = compOf(lirasha);
        const auto over = healerCapOver(c);
        check(c.healer && c.healerTop == 10 && c.meleeTank && over == 1, "R32 Lirasha: low healer with a melee tank, avg + 1");
        CompStall          cs;
        ShortStall         ss;
        const std::int64_t t0    = 1000 * kSec;
        int                top   = 0;
        bool               cap14 = true;
        // 20 min of looks every 5 s with Sylvestre lv17 the only prey (refused by whichever cap is lowest).
        for (std::int64_t t = t0; t <= t0 + 20 * 60 * kSec; t += 5 * kSec)
        {
            const bool released = ss.notch || shortLifted(ss) || cs.step > 0;
            const auto lv = pullLevels(13, 6, 12, true, 5, 12, ss.notch, shortLifted(ss), healerCapTop(compStallOver(over, cs.step, 5, ss.notch), 12, 12),
                                       released, !over.has_value());
            top           = maxPullLevel(lv);
            cap14         = cap14 && top <= 14;
            const bool sk = 17 > top;
            (void)compStallStep(cs, over, false, sk && lv.healerCapped, t);
            (void)shortStallStep(ss, lv.isShort, 5, false, sk && lv.shortCapped && !lv.healerCapped, t);
        }
        check(cap14 && top == 14, "R32 Lirasha: 20 min of stalls (step-up, lift, escape): never past lv14, Sylvestre lv17 never pullable");
        check(cs.step == 2 && shortLifted(ss), "R32 Lirasha: both the escape and the lift ran (the bound holds after them)");
        // A healer at 13 on a full party: no composition cap; a released window would be avg + 3, unreleased the band.
        const std::vector<Member> six{ { kWHM, 13 }, { kWAR, 13 }, { kWAR, 12 }, { kMNK, 13 }, { kTHF, 12 }, { kWHM, 10 } };
        check(!healerCapOver(compOf(six)).has_value(), "R32: a lv13 WHM: no composition cap");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12, false, false, std::nullopt, true, true)) == 15, "R32: full + real healer, released: avg + 3");
        check(maxPullLevel(pullLevels(13, 6, 12, true, 6, 12, false, false, std::nullopt, false, true)) == 17, "R32: full + real healer: the camp band");
    }

    // ---- S415 R42: the low-healer test per job (RDM / SCH under 35, WHM 12 or under, PLD always; melee tank kept) ----
    {
        using bots::preywin::Tier;
        using bots::preywin::tierOf;
        const auto party = [](const std::uint8_t job, const int level, const int size)
        {
            std::vector<Member> out{ { kWAR, level }, { job, level } };
            while (static_cast<int>(out.size()) < size)
            {
                out.push_back({ kMNK, level });
            }
            return out;
        };
        check(healerLowAt(kRDM, 34) && !healerLowAt(kRDM, 35) && healerLowAt(kSCH, 34) && !healerLowAt(kSCH, 35), "R42: RDM / SCH low under 35");
        check(healerLowAt(kWHM, 12) && !healerLowAt(kWHM, 13), "R42: WHM low at 12 or under (kLowHealerTop)");
        check(healerLowAt(kPLD, 75), "R42: a PLD is never a party's healer on its own");

        // RDM20: low. 5: avg + 1; Full (6 here, PULL_CLOCK_V2): avg + kLowHealerFullOver, Mid, no linking packs.
        const auto r20  = compOf(party(kRDM, 20, 5));
        const auto r20f = compOf(party(kRDM, 20, 6));
        check(r20.lowHealer && r20.meleeTank && healerCapOver(r20, true) == 1 && capWhy(r20, true) == CapWhy::LowHealer, "R42 RDM20 (5): low healer, avg + 1");
        check(healerCapOver(r20f, true) == kLowHealerFullOver && tierOf(6, healerCapOver(r20f, true)) == Tier::Mid, "R42 RDM20 (6): avg + 1, Mid");
        check(lowHealerFull(r20f, false) && !lowHealerFull(r20f, true), "R42 RDM20 (6): linksNone (lowHealerFull), not for an exempt party");
        check(!linkRealHealer(r20f, healerCapOver(r20f, true), false), "R42 RDM20 (6): not a real healer for the link rule");
        check(kLowHealerFullOver == 1 && healerCapTop(healerCapOver(r20f, true), 20, 20) == 21, "R42 RDM20 (6): pulls up to lv21");
        // RDM34: still low. RDM36: a real healer (no cap, Full).
        const auto r34f = compOf(party(kRDM, 34, 6));
        const auto r36f = compOf(party(kRDM, 36, 6));
        check(r34f.lowHealer && healerCapOver(r34f, true) == kLowHealerFullOver && lowHealerFull(r34f, false), "R42 RDM34 (6): low, avg + 1");
        check(healerCapOver(compOf(party(kRDM, 34, 5)), true) == 1, "R42 RDM34 (5): avg + 1");
        check(!r36f.lowHealer && !healerCapOver(r36f, true).has_value() && tierOf(6, healerCapOver(r36f, true)) == Tier::Full,
              "R42 RDM36 (6): a real healer: no cap, Full");
        check(!healerCapOver(compOf(party(kRDM, 36, 5)), true).has_value() && !lowHealerFull(r36f, false), "R42 RDM36 (5): no cap, links allowed");
        // WHM12: low as before R42. WHM13: real.
        const auto w12f = compOf(party(kWHM, 12, 6));
        check(healerCapOver(compOf(party(kWHM, 12, 5)), true) == 1 && healerCapOver(w12f, true) == kLowHealerFullOver && lowHealerFull(w12f, false),
              "R42 WHM12: low (5 and 6: avg + 1)");
        check(!healerCapOver(compOf(party(kWHM, 13, 5)), true).has_value() && !healerCapOver(compOf(party(kWHM, 13, 6)), true).has_value(),
              "R42 WHM13: no cap");
        // No healer: avg + 0, as before.
        check(healerCapOver(compOf(party(kMNK, 20, 6)), true) == 0, "R42 no healer: avg + 0");
        // A real healer beside a low one lifts it; the melee tank condition is kept (a curing PLD tank: no cap).
        check(!healerCapOver(compOf({ { kWAR, 20 }, { kRDM, 20 }, { kWHM, 20 }, { kMNK, 20 } }), true).has_value(), "R42 RDM20 + WHM20: no cap");
        check(healerCapOver(compOf({ { kWAR, 12 }, { kRDM, 20 }, { kWHM, 12 }, { kMNK, 12 } }), true) == 1, "R42 RDM20 + WHM12 (both low): avg + 1");
        check(!healerCapOver(compOf({ { kPLD, 20 }, { kRDM, 20 }, { kMNK, 20 } }), true).has_value(), "R42 PLD20 tank + RDM20: no cap (PLD cures itself)");
        check(healerCapOver(compOf({ { kWAR, 34 }, { kSCH, 34 }, { kMNK, 34 } }), true) == 1 &&
                  !healerCapOver(compOf({ { kWAR, 35 }, { kSCH, 35 }, { kMNK, 35 } }), true).has_value(),
              "R42 SCH34 low, SCH35 not");
        // An away RDM36 does not lift the cap of an RDM20 here.
        check(compOf({ { kWAR, 20 }, { kRDM, 20 }, { kRDM, 36, false } }).lowHealer, "R42 RDM36 away, RDM20 here: low");
        // The log names the healer: a real one first, then the highest.
        check(compOf({ { kWAR, 20 }, { kRDM, 20 }, { kWHM, 13 } }).healerJob == kWHM, "R42 log: WHM13 over RDM20 (real first)");
        check(compOf({ { kWAR, 20 }, { kWHM, 12 }, { kRDM, 20 } }).healerJob == kRDM, "R42 log: RDM20 over WHM12 (both low: highest)");

        // Recruit: an RDM20-only party looks for a healer first and takes only one that is not low (a WHM ranks first in
        // bot_module.cpp pickHealer); no seat is held for it. A party with no healer takes any healer, as before.
        check(healerFirst(r20) && !seatHeldForHealer(r20, 5), "R42 RDM20: healer-first recruit, last seat not held");
        check(healerWanted(r20, kWHM, 20) && healerWanted(r20, kWHM, 13) && !healerWanted(r20, kWHM, 12), "R42 RDM20: wants a WHM13+, not a WHM12");
        check(!healerWanted(r20, kRDM, 22) && !healerWanted(r20, kPLD, 20) && !healerWanted(r20, kWAR, 20), "R42 RDM20: not another low RDM, a PLD or a WAR");
        check(!healerFirst(r36f) && !healerFirst(compOf(party(kWHM, 13, 5))), "R42 RDM36 / WHM13: no healer-first recruit");
        check(healerFirst(compOf(party(kWHM, 12, 5))) && healerFirst(compOf(party(kRDM, 34, 5))), "R42 WHM12 / RDM34: healer-first recruit");
        const auto none = compOf(ghaali);
        check(healerWanted(none, kRDM, 10) && healerWanted(none, kWHM, 10) && !healerWanted(none, kRDM, 2), "R42 no healer: any healer, as before");
        // The head-out hold is for a party with no healer only (unchanged): a low healer goes.
        check(!headOutWaitsForHealer(r20, 0), "R42 RDM20: the healer hold does not apply");
        // R42b: the hunt only runs when the band can hold a healer that is not low (WHM13 first).
        const auto r10 = compOf(party(kRDM, 10, 5));
        check(!healerHuntUseful(r10, 12) && healerHuntUseful(r10, 13), "R42b RDM10: band top 12: no hunt; 13: a WHM13 may join");
        check(healerHuntUseful(compOf(ghaali), 1), "R42b no healer: the hunt always runs (as before)");
        check(!healerHuntUseful(r36f, 99), "R42b a real healer: no hunt");
    }

    // S415 R44: a real player's party follows the composition cap (owner's Valkurm party, 2026-12-06: Pokes THF15 with
    // Amore WAR15, Beryl WAR16, Violet THF16, Zahza WAR15, Kokotori BLM12; no healer; pulled lv15-19 Hill_Lizards).
    // The live pullLevels for 6 here (PULL_CLOCK_V2 fullOk): over from realPlayerExempt, conTop from the tier, conRaise
    // false when exempt. levelOf is the lowest member's level for a real player's party.
    {
        using bots::pullcap::maxPullLevel;
        using bots::preywin::conWindow;
        using bots::preywin::tierOf;
        const auto exp  = [](const int level, const int mob) { return testexp::baseExp(level, mob); };
        const auto live = [&](const Comp& c, const bool waived, const int lowest, const int avg)
        {
            const bool exempt = realPlayerExempt(c, true, waived);
            const auto over   = exempt ? std::nullopt : healerCapOver(c, true);
            const int  conTop = conWindow(tierOf(6, over), avg, exp).hi;
            return bots::pullcap::pullLevels(lowest, 6, avg, true, 6, avg, false, false, healerCapTop(over, avg, avg), false, !over.has_value(), conTop,
                                             !exempt);
        };
        constexpr std::uint8_t kTHF = 6;
        const auto pokes = compOf({ { kTHF, 15 }, { kWAR, 15 }, { kWAR, 16 }, { kTHF, 16 }, { kWAR, 15 }, { kBLM, 12 } });
        check(!pokes.healer && !realPlayerExempt(pokes, true, false), "R44 owner's party (no healer): not exempt");
        const auto capped = live(pokes, false, 12, 15);
        check(maxPullLevel(capped) == 15 && capped.healerCapped, "R44 owner's party: avg+0 window, pulls up to lv15 (lizards 16-19 refused)");
        const auto waived = live(pokes, true, 12, 15);
        check(realPlayerExempt(pokes, true, true) && maxPullLevel(waived) > 15, "R44 'pull anyway': the cap is off (pre-R44 exempt window)");
        check(maxPullLevel(waived) <= 15 + bots::pullcap::kBandOver, "R44 'pull anyway': still under the camp band (conRaise false)");
        // An asked-for mob is pulled at any level (unpullable's level test).
        const int lizard19 = 19 - capped.level;
        check(!bots::pullcap::levelPullable(lizard19, -3, capped.toughest, false) && bots::pullcap::levelPullable(lizard19, -3, capped.toughest, true),
              "R44 Hill_Lizard lv19: refused under the cap, pulled when asked for");
        // Only a low healer (RDM14) with a melee tank: avg + 1, Mid, no linking packs.
        const auto lowRdm = compOf({ { kTHF, 15 }, { kWAR, 15 }, { kWAR, 16 }, { kTHF, 16 }, { kWAR, 15 }, { kRDM, 14 } });
        check(!realPlayerExempt(lowRdm, true, false) && maxPullLevel(live(lowRdm, false, 14, 15)) == 16, "R44 low healer (RDM14): avg+1, lv16");
        check(tierOf(6, healerCapOver(lowRdm, true)) == bots::preywin::Tier::Mid && lowHealerFull(lowRdm, false), "R44 low healer: Mid, no linking packs");
        // A WHM13+: exempt as before R44 (unchanged window).
        const auto whm = compOf({ { kTHF, 15 }, { kWAR, 15 }, { kWAR, 16 }, { kTHF, 16 }, { kWAR, 15 }, { kWHM, 15 } });
        check(realPlayerExempt(whm, true, false), "R44 WHM15: exempt (unchanged)");
        // Pre-R44 for any real player's party: no over, the Full con top, conRaise false.
        const auto pre = bots::pullcap::pullLevels(15, 6, 15, true, 6, 15, false, false, std::nullopt, false, true,
                                                   conWindow(bots::preywin::Tier::Full, 15, exp).hi, false);
        const auto whmNow = live(whm, false, 15, 15);
        check(maxPullLevel(whmNow) == maxPullLevel(pre) && whmNow.level == pre.level && whmNow.toughest == pre.toughest,
              "R44 WHM15: the pre-R44 exempt window");
        // A curing PLD tank beside a low RDM: no cap applies (R25 rule), exempt as before.
        check(realPlayerExempt(compOf({ { kTHF, 15 }, { kPLD, 16 }, { kRDM, 14 }, { kWAR, 15 } }), true, false), "R44 PLD tank + RDM14: exempt");

        // No chain pull under the cap.
        check(!chainPullOk(0) && !chainPullOk(1) && chainPullOk(std::nullopt), "R44 chain pull only without the composition cap");

        // Party chat about healing (R44b: question or request form only; job names only in a request; no past tense).
        check(healAsk("why are you not healing kokotori?") == HealAsk::Heal, "R44 words: 'why ... healing?'");
        check(healAsk("we need a healer") == HealAsk::Healer && healAsk("no healer?") == HealAsk::Healer && healAsk("need a whm") == HealAsk::Healer,
              "R44b words: need a healer / no healer? / need a whm");
        check(healAsk("can someone cure kokotori") == HealAsk::Heal && healAsk("anyone healing?") == HealAsk::Heal, "R44b words: can someone / anyone");
        check(healAsk("no whm in party yet") == HealAsk::Healer, "R44b words: 'no whm' (a request form)");
        check(healAsk("whm") == HealAsk::None && healAsk("rdm cure me") == HealAsk::None && healAsk("i healed up earlier") == HealAsk::None,
              "R44b words: plain job name, statement, past tense: none");
        check(healAsk("kokotori is healing") == HealAsk::None && healAsk("kokotori healing", true) == HealAsk::Heal,
              "R44b words: a statement is not asked; a bot named in it is");
        check(healAsk("heal up?") == HealAsk::None && healAsk("/heal please, anyone") == HealAsk::None && healAsk("need to rest?") == HealAsk::None,
              "R44b words: Rest phrases are not about a healer");
        check(healAsk("nice pull") == HealAsk::None && healAsk("secure the camp?") == HealAsk::None, "R44 words: none (whole words only)");
        check(healAnswerDue(pokes, HealAsk::Heal) && healAnswerDue(pokes, HealAsk::Healer), "R44 no healer: any healing ask is answered");
        check(!healAnswerDue(lowRdm, HealAsk::Heal) && healAnswerDue(lowRdm, HealAsk::Healer), "R44 low healer: only a healer question (not 'cure me')");
        check(!healAnswerDue(whm, HealAsk::Healer) && !healAnswerDue(pokes, HealAsk::None), "R44 real healer / no words: no answer");
        // R44b: the reply from who leads and what will run.
        check(healReplyFor(HealFacts{ true, true, 5, true, false }) == HealReply::Hunt, "R44b reply: bot leads, seat free: hunt");
        check(healReplyFor(HealFacts{ true, true, 6, true, false }) == HealReply::Swap, "R44b reply: bot leads, full: swap offer");
        check(healReplyFor(HealFacts{ true, true, 5, false, false }) == HealReply::NoneNear, "R44b reply: hunt useless: none in range");
        check(healReplyFor(HealFacts{ false, false, 3, true, false }) == HealReply::Invite && healReplyFor(HealFacts{ true, false, 5, true, false }) == HealReply::Invite,
              "R44b reply: a player leads / no recruit row: invite");
        check(healReplyText(HealReply::Hunt, pokes, false) == "No healer yet - I'll look for one.", "R44 reply text: the owner's line");
        check(healReplyText(HealReply::Swap, pokes, false).find("say 'swap for a healer'") != std::string::npos, "R44b swap text names the phrase");
        check(healReplyText(HealReply::NoneNear, lowRdm, false).find("no better healer in range") != std::string::npos, "R44b none-near text");
        check(healReplyText(HealReply::Invite, pokes, false).find("keeping pulls easy") != std::string::npos &&
                  healReplyText(HealReply::Invite, pokes, true).find("keeping pulls easy") == std::string::npos,
              "R44b waived: no 'keeping pulls easy'");
        check(healerBandTop(15, 12, 16, 3) == 18 && healerBandTop(12, 10, 10, 2) == 14 && healerBandTop(10, 255, 0, 3) == 13, "R44b band top (formParties' rule)");
        // R44b: "swap for a healer".
        check(asksHealerSwap("ok swap for a healer") && !asksHealerSwap("swap places") && !asksHealerSwap("healer"), "R44b swap phrase");
        {
            constexpr std::uint8_t kTHFj = 6;
            // Pokes (player), Amore WAR15 leads, Beryl WAR16, Violet THF16 pulls, Zahza WAR15, Kokotori BLM12.
            const std::vector<SwapCand> m{ { kTHFj, 15, false, false, false }, { kWAR, 15, true, true, false }, { kWAR, 16, true, false, false },
                                           { kTHFj, 16, true, false, true },  { kWAR, 15, true, false, false }, { kBLM, 12, true, false, false } };
            check(swapLeaver(m) == 5, "R44b swap: Kokotori BLM12 steps out (lowest; not the player, leader or puller)");
            const std::vector<SwapCand> tank{ { kTHFj, 15, false, false, false }, { kWAR, 15, true, true, false }, { kPLD, 10, true, false, false },
                                              { kRDM, 9, true, false, false }, { kTHFj, 16, true, false, true }, { kBLM, 14, true, false, false } };
            check(swapLeaver(tank) == 5, "R44b swap: never a healer (RDM9, a curing PLD10): BLM14 steps out");
            const std::vector<SwapCand> onlyTank{ { kTHFj, 15, false, false, false }, { kTHFj, 16, true, true, false }, { kWAR, 10, true, false, false },
                                                  { kTHFj, 16, true, false, true }, { kBLM, 14, true, false, false }, { kBLM, 13, true, false, false } };
            check(swapLeaver(onlyTank) == 5, "R44b swap: the only tank (WAR10) stays");
            const std::vector<SwapCand> none{ { kTHFj, 15, false, false, false }, { kWAR, 15, true, true, false }, { kTHFj, 16, true, false, true } };
            check(swapLeaver(none) == -1, "R44b swap: nobody can step out");
        }
        // R44c: the swap ask waits out a fight, lapses after kHealerSwapMs, acts when clear.
        check(swapStep(0, 1000, true) == SwapStep::Wait && swapStep(0, 1000, false) == SwapStep::Act &&
                  swapStep(0, kHealerSwapMs + 1, true) == SwapStep::Lapse && swapStep(0, kHealerSwapMs + 1, false) == SwapStep::Lapse,
              "R44c swap ask: wait / act / lapse");
        // R45: the lapse line names the fight only when the lapsing check saw the party busy.
        check(swapLapseText(true) == "We never got a break to swap for a healer - ask again when we're clear." &&
                  swapLapseText(false) == "The healer swap request expired - ask again when you want it.",
              "R45 swap lapse line: still fighting only when busy");
        // R44c: a swap ask for an RDM10 party whose band tops at 12 cannot find a better healer.
        check(!healerHuntUseful(compOf({ { kWAR, 10 }, { kRDM, 10 }, { kMNK, 10 } }), healerBandTop(10, 9, 11, 1)), "R44c swap: no better healer in range (band top 11)");
        // R44b: "pull anyway" from a non-leader: explicit phrases only, never a question.
        check(playerPullAnyway("pull anyway") && playerPullAnyway("just pull") && playerPullAnyway("pull harder pls") &&
                  playerPullAnyway("go ahead and pull"),
              "R44b non-leader pull anyway: explicit phrases");
        check(!playerPullAnyway("why pull anyway?") && !playerPullAnyway("who will just pull") && !playerPullAnyway("pull anyway?") &&
                  !playerPullAnyway("pull now") && !playerPullAnyway("go now"),
              "R44b non-leader pull anyway: no question, no loose 'now'");
        // R44b: chain guard only for monsters at camp.
        check(chainHolds(0, 1) && !chainHolds(0, 0) && !chainHolds(std::nullopt, 2), "R44b chain guard: at-camp monsters under the cap only");
        check(clockOfferText(true).find("say 'pull anyway' to take harder ones") != std::string::npos &&
                  clockOfferText(false).find("pull anyway") == std::string::npos,
              "R44b Offer line: capped names 'pull anyway'");
        check(clockMoveText("valkurm dunes") == "Nothing we can pull safely here - heading to valkurm dunes.", "R44b move line");
        check(capToldText(pokes) == "No healer here, so I'm keeping pulls easy. Say 'pull anyway' or invite a WHM/RDM.", "R44 cap line");
    }

    // ---- S415 R47: a low healer with a melee tank and 4 or fewer here pulls at avg + 0 (the no-healer cap) ----
    // R47b: the count is the caller's (bot_pull.cpp capSmallCount at camp, partyPreyFit's alive-in-zone for a pick).
    {
        using bots::preywin::Tier;
        using bots::preywin::tierOf;
        // Yseult's party at Fort Ghelsba (41.5.28): WAR13 WAR15 THF10 RDM10, 4 here, avg 12: was lv13, now lv12.
        const std::vector<Member> yseult{ { kWAR, 13 }, { kWAR, 15 }, { kTHF, 10 }, { kRDM, 10 } };
        const auto                y4 = compOf(yseult);
        check(lowHealerSmall(y4, 4), "R47 Yseult (4 here): small low-healer party");
        check(healerCapOver(y4, true) == 1, "R47 Yseult (4 here): healerCapOver keeps its meaning (avg + 1)");
        check(compCapOverHere(y4, 4, true) == 0 && compCapOverHere(y4, 4, false) == 0, "R47 Yseult (4 here): avg + 0 (v2 on and off)");
        check(healerCapTop(compCapOverHere(y4, 4, true), 12, 12) == 12, "R47 Yseult (4 here): top lv12 (the lv13 Neckchopper refused)");
        check(tierOf(4, compCapOverHere(y4, 4, true)) == Tier::Low, "R47 Yseult (4 here): tier Low, as before");
        check(compCapOverHere(y4, 3, true) == 0 && compCapOverHere(y4, 2, true) == 0, "R47 3 / 2 here: avg + 0");
        // 5 here: avg + 1, as before.
        auto five = yseult;
        five.push_back({ kMNK, 12 });
        const auto y5 = compOf(five);
        check(!lowHealerSmall(y5, 5) && compCapOverHere(y5, 5, true) == 1 && compCapOverHere(y5, 5, false) == 1, "R47 5 here: avg + 1 (unchanged)");
        // 6 here: kLowHealerFullOver (1), Mid, linksNone.
        auto six = five;
        six.push_back({ kWAR, 12 });
        const auto y6 = compOf(six);
        check(compCapOverHere(y6, 6, true) == kLowHealerFullOver && tierOf(6, compCapOverHere(y6, 6, true)) == Tier::Mid && lowHealerFull(y6, false),
              "R47 6 here: avg + kLowHealerFullOver (1), Mid, linksNone (unchanged)");
        // R47b item 1: a 6-member party with 2 dead or away picks with avg + 0 (partyPreyFit passes the members that can be
        // at camp, 4), the same over its pull has with 4 at camp; the whole-party comp is what the pick builds.
        check(compCapOverHere(y6, 4, true) == 0 && compCapOverHere(y6, 4, false) == 0, "R47b pick: 6 in party, 2 dead/away (4 can be at camp): avg + 0");
        // A real healer: unchanged (no cap).
        const auto real = compOf({ { kWAR, 13 }, { kWAR, 15 }, { kTHF, 10 }, { kWHM, 13 } });
        check(!compCapOverHere(real, 4, true).has_value() && !lowHealerSmall(real, 4), "R47 WHM13 (4 here): no composition cap (unchanged)");
        const auto rdm35 = compOf({ { kWAR, 36 }, { kWAR, 36 }, { kTHF, 35 }, { kRDM, 35 } });
        check(!compCapOverHere(rdm35, 4, true).has_value(), "R47 RDM35 (4 here): no composition cap (unchanged)");
        // A curing PLD tank beside the RDM10: no melee tank, so no cap (unchanged).
        const auto pld = compOf({ { kPLD, 13 }, { kWAR, 15 }, { kTHF, 10 }, { kRDM, 10 } });
        check(!compCapOverHere(pld, 4, true).has_value() && !lowHealerSmall(pld, 4), "R47 PLD tank + RDM10 (4 here): no cap (unchanged)");
        // No healer: avg + 0, as before (not this rule's reason).
        const auto none = compOf({ { kWAR, 13 }, { kWAR, 15 }, { kTHF, 10 }, { kMNK, 10 } });
        check(compCapOverHere(none, 4, true) == 0 && healerCapOver(none, true) == 0 && !lowHealerSmall(none, 4), "R47 no healer (4 here): avg + 0 (unchanged)");
        // The R26 stall (PULL_CLOCK_V2 off) keys on whether a cap applies, so 1 -> 0 (5 -> 4 here) does not restart it, and
        // its step 1 is one level more from the new base (avg + 1), step 2 the cap off: the same clock as before.
        {
            using namespace bots::pullcap;
            CompStall s;
            check(compStallStep(s, compCapOverHere(y5, 5, false), false, true, 1000) == 0, "R47 stall: starts at 5 here");
            check(compStallStep(s, compCapOverHere(y5, 4, false), false, true, 1000 + kCompDryMs / 2) == 0 && s.since == 1000,
                  "R47 stall: 5 -> 4 here keeps the clock");
            check(compStallStep(s, compCapOverHere(y5, 4, false), false, true, 1000 + kCompDryMs) == 1, "R47 stall: step 1 on the same clock");
            check(compStallOver(compCapOverHere(y4, 4, false), 1, 4, false) == 1 && !compStallOver(compCapOverHere(y4, 4, false), 2, 4, false).has_value(),
                  "R47 stall: step 1 avg + 1, step 2 cap off");
            // R47b item 2: the count is the smoothed present (max over 10 s): 5 seen 4 s ago keeps avg + 1 while the raw
            // count dips to 4; after the window it is 4 (avg + 0). Stale rows are left out without a new sample.
            std::vector<PresentSample> rows;
            smoothPresent(rows, 10'000, 5, 12);
            smoothPresent(rows, 14'000, 4, 12);
            check(smoothedPresentAt(rows, 14'000) == 5 && compCapOverHere(y5, std::max(4, smoothedPresentAt(rows, 14'000)), true) == 1,
                  "R47b smoothed: a 5 -> 4 dip inside 10 s keeps avg + 1");
            check(smoothedPresentAt(rows, 20'000) == 4 && compCapOverHere(y5, std::max(4, smoothedPresentAt(rows, 20'000)), true) == 0,
                  "R47b smoothed: 4 after the window: avg + 0");
            check(smoothedPresentAt(rows, 30'000) == 0 && smoothedPresentAt({}, 1) == 0, "R47b smoothed: stale or empty rows read 0 (the raw count decides)");
        }
        // R47b item 3: the cap line once per top per minute; the suffix only when the R47 rule set the cap.
        {
            std::map<int, std::int64_t> said;
            check(capLineDue(said, 12, 0) && capLineDue(said, 13, 5'000) && !capLineDue(said, 12, 10'000) && !capLineDue(said, 13, 60'000) &&
                      capLineDue(said, 12, 60'000) && capLineDue(said, -1, 61'000),
                  "R47b cap line: once per top per 60 s");
            check(capSmallSuffix(true, 4, 0) == ", 4 here for the cap, 4 or fewer: avg+0" && capSmallSuffix(true, 3, 1) == ", 3 here for the cap, 4 or fewer: avg+0 (stepped 1)" &&
                      capSmallSuffix(false, 4, 0).empty(),
                  "R47b cap line suffix: count and step from the look");
        }
        // R47b item 4: a party with a player is told the R47 reason.
        check(capToldText(y4, true).find("Only a few of us here") == 0 && capToldText(y5) == capToldText(y5, false) &&
                  capToldText(none, true) == capToldText(none),
              "R47b told line: small names the count; no healer keeps its line");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
