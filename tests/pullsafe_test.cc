// PULLSAFE (PULL_SAFE): the pure rules in bot_pull_safe.h, checked against the 41.5.65 wipes (JOB_PULLSAFE_WIPES.md).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/pullsafe_test.cc -o /tmp/pullsafe_test && /tmp/pullsafe_test

#include "bot_pull_safe.h"
#include "bot_prey_window.h"
#include "tests/base_exp_table.h"

#include <iostream>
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

using namespace bots;
using partycomp::Member;

auto exp(const int level, const int mob) -> std::uint32_t
{
    return testexp::baseExp(level, mob);
}

auto conAt(const int level, const int mob) -> SoloCon
{
    return preywin::conOf(level, mob, exp);
}

auto fullTop(const int level) -> int
{
    return preywin::conWindow(preywin::Tier::Full, level, exp).hi;
}

} // namespace

int main()
{
    // ---- Item 2: the healer sets the ceiling ----
    {
        // Gusgen (Avoye): BLM17, WHM14, WAR19, BLM15, WAR17, WAR17, avg 17.
        const std::vector<Member> avoye{ { partycomp::kWHM, 14 }, { 4, 17 }, { 1, 19 }, { 4, 15 }, { 1, 17 }, { 1, 17 } };
        check(pullsafe::mainHealerLevel(avoye) == 14, "Gusgen: the main healer is the WHM14");
        check(pullsafe::ceilingLevel(17, pullsafe::mainHealerLevel(avoye)) == 16, "Gusgen: WHM14 sizes the window as for 16, not 17");
        check(fullTop(pullsafe::ceilingLevel(17, 14)) == fullTop(16), "Gusgen: the Full top is the lv16 party's");
        check(fullTop(16) < 23, "Gusgen: Fly_Agaric lv23 is above the healer's top");
        check(fullTop(17) == 23, "Gusgen: the old top was lv23 (the trace's 'pulls up to lv23')");

        // Valkurm (Dunwin): RDM17, WHM18, THF18, RDM18, THF16, MNK16, avg 17: WHM18 + 2 = 20, the average stays.
        const std::vector<Member> dunwin{ { partycomp::kRDM, 17 }, { partycomp::kWHM, 18 }, { 6, 18 }, { partycomp::kRDM, 18 }, { 6, 16 }, { 2, 16 } };
        check(pullsafe::mainHealerLevel(dunwin) == 18, "Valkurm: the WHM18 is the main healer over the RDM18");
        check(pullsafe::ceilingLevel(17, pullsafe::mainHealerLevel(dunwin)) == 17, "Valkurm: the average (17) is lower than WHM18 + 2");

        // No WHM: the highest RDM or SCH.
        const std::vector<Member> rdms{ { partycomp::kRDM, 15 }, { partycomp::kSCH, 16 }, { partycomp::kPLD, 20 }, { 1, 20 } };
        check(pullsafe::mainHealerLevel(rdms) == 16, "no WHM: the highest RDM / SCH (a PLD is not the main healer)");
        // A WHM wins over a higher RDM.
        const std::vector<Member> both{ { partycomp::kRDM, 20 }, { partycomp::kWHM, 12 } };
        check(pullsafe::mainHealerLevel(both) == 12, "a WHM is the main healer even under a higher RDM");
        // Only members here count (healerHere false: dead or off camp).
        const std::vector<Member> away{ { partycomp::kWHM, 10, false }, { partycomp::kRDM, 18 } };
        check(pullsafe::mainHealerLevel(away) == 18, "a WHM not at camp is not the main healer");
        const std::vector<Member> none{ { 1, 17 }, { 2, 17 } };
        check(!pullsafe::mainHealerLevel(none).has_value(), "no healer: no healer ceiling (the composition cap holds it)");
        check(pullsafe::ceilingLevel(17, std::nullopt) == 17, "no healer: the level is unchanged");
        check(pullsafe::ceilingLevel(17, 30) == 17, "a high healer never raises the level");
        // Review fix: the ceiling lowers the level by at most 2.
        check(pullsafe::ceilingLevel(30, 18) == 28, "avg 30 with a WHM18: sized as for 28 (avg - 2), not 20");
        check(fullTop(pullsafe::ceilingLevel(30, 18)) == fullTop(28), "avg 30 with a WHM18: the lv28 party's Full top");
        check(pullsafe::ceilingLevel(17, 14) == 16, "Gusgen WHM14 / avg 17 stays 16 inside the clamp");
        check(pullsafe::ceilingLevel(20, 15) == 18, "avg 20 with a healer 15: 17 clamps to 18");

        // Review fix: a main healer that just left the count is held 10 s.
        pullsafe::HealerMemo memo;
        check(pullsafe::healerHeld(memo, 14, 1'000) == 14, "hold: the healer seen now");
        check(pullsafe::healerHeld(memo, std::nullopt, 6'000) == 14, "hold: dead 5 s ago, still its level");
        check(pullsafe::healerHeld(memo, std::nullopt, 11'000) == 14, "hold: 10 s, still held");
        check(!pullsafe::healerHeld(memo, std::nullopt, 11'001).has_value(), "hold: released after 10 s");
        pullsafe::HealerMemo fresh;
        check(!pullsafe::healerHeld(fresh, std::nullopt, 5'000).has_value(), "hold: never seen, none");
    }

    // ---- Census of the healer cap: a refused mob between the cut top and the uncut top ----
    {
        check(pullsafe::healerCut(23, 22, 23), "healer cap: lv23 between the cut top 22 and the old top 23");
        check(!pullsafe::healerCut(22, 22, 23), "healer cap: lv22 is pullable");
        check(!pullsafe::healerCut(24, 22, 23), "healer cap: lv24 was above the old top too");
        check(!pullsafe::healerCut(23, 22, 0), "healer cap: no cut, no count");
    }

    // ---- Items 1 and 3: IT pulls need link safety; only row targets above VT ----
    {
        const int avg = 17;
        check(conAt(avg, 23) == SoloCon::IncrediblyTough, "lv23 cons IT to a lv17 party");
        check(conAt(avg, 21) <= SoloCon::VeryTough, "lv21 cons VT or lower to a lv17 party");

        pullsafe::TargetFacts gusgen;
        gusgen.on        = true;
        gusgen.con       = conAt(avg, 23);
        gusgen.tableCamp = true;
        gusgen.rowTarget = true;
        gusgen.linkers   = 2;
        check(pullsafe::refuseOf(gusgen) == pullsafe::Refuse::Link, "Gusgen: Fly_Agaric lv23 IT with 2 linking agarics: refused (link)");
        gusgen.linkers = 0;
        check(pullsafe::refuseOf(gusgen) == pullsafe::Refuse::None, "Gusgen: a lone IT agaric is pullable");

        pullsafe::TargetFacts valkurm;
        valkurm.on        = true;
        valkurm.con       = conAt(avg, 23);
        valkurm.tableCamp = true;
        valkurm.rowTarget = false; // Thread_Leech is not a Snipper / Damselfly
        check(pullsafe::refuseOf(valkurm) == pullsafe::Refuse::OffRow, "Valkurm: Thread_Leech lv23 (not a row target, IT): refused (off-row)");
        valkurm.rowTarget = true;
        valkurm.aggroNear = true; // Goblin_Leecher beside it
        check(pullsafe::refuseOf(valkurm) == pullsafe::Refuse::Aggro, "Valkurm: an IT target with an aggressive mob in link range: refused");

        pullsafe::TargetFacts vt = valkurm;
        vt.con       = conAt(avg, 21);
        vt.rowTarget = false;
        vt.linkers   = 3;
        vt.aggroNear = false;
        check(pullsafe::refuseOf(vt) == pullsafe::Refuse::None, "VT and below of an unlinked family: no off-row, no link rule (as before)");
        vt.aggroNear = true;
        check(pullsafe::refuseOf(vt) == pullsafe::Refuse::Aggro, "WIPES74: VT with an aggressive mob in link range: refused (was pulled)");

        pullsafe::TargetFacts noTable = valkurm;
        noTable.tableCamp = false;
        noTable.rowTarget = false;
        noTable.aggroNear = false;
        check(pullsafe::refuseOf(noTable) == pullsafe::Refuse::None, "not at a table camp: no off-row rule");

        pullsafe::TargetFacts off = gusgen;
        off.on      = false;
        off.linkers = 2;
        check(pullsafe::refuseOf(off) == pullsafe::Refuse::None, "switch off: never refused");
        valkurm.on = false;
        check(pullsafe::refuseOf(valkurm) == pullsafe::Refuse::None, "switch off: off-row not refused");

        check(pullsafe::needsScan(true, conAt(avg, 23)), "an IT target is scanned for links");
        check(!pullsafe::needsScan(true, conAt(avg, 21)), "a VT target is not scanned (no per-candidate cost)");
        check(!pullsafe::needsScan(false, conAt(avg, 23)), "switch off: no scan");
    }

    // ---- The aggressive-neighbour test ----
    {
        partyready::AggroFacts f;
        f.aggressive = true;
        f.level      = 23;
        f.away       = 6.0f;
        check(pullsafe::aggroNearRefuses(f, 8.0f), "an aggressive mob 6 yalms from the target refuses");
        f.away = 9.0f;
        check(!pullsafe::aggroNearRefuses(f, 8.0f), "9 yalms is out of link range");
        f.away    = 6.0f;
        f.tooWeak = true;
        check(!pullsafe::aggroNearRefuses(f, 8.0f), "Too Weak to the puller: it does not aggro");
        f.alwaysAggro = true;
        check(pullsafe::aggroNearRefuses(f, 8.0f), "AlwaysAggro aggroes even Too Weak");
        f.aggressive = false;
        check(!pullsafe::aggroNearRefuses(f, 8.0f), "a passive mob does not refuse");
    }

    // ---- Census ----
    {
        pullsafe::Census c;
        check(!pullsafe::censusDue(c, 1'000), "census: the first look starts the hour");
        c.itPulls = 3;
        pullsafe::noteRefusal(c, pullsafe::Refuse::Link, 10);
        pullsafe::noteRefusal(c, pullsafe::Refuse::Link, 10); // the same mob again: counted once
        pullsafe::noteRefusal(c, pullsafe::Refuse::Aggro, 11);
        pullsafe::noteRefusal(c, pullsafe::Refuse::OffRow, 12);
        pullsafe::noteHealerCut(c, 13);
        pullsafe::noteHealerCut(c, 13);
        check(!pullsafe::censusDue(c, 1'000 + 59 * 60'000), "census: not due before the hour");
        check(pullsafe::censusDue(c, 1'000 + 60 * 60'000), "census: due after an hour");
        check(pullsafe::censusText(c) == "bots: pullsafe hour: it-pulls 3, refused link 2 (T 0, VT 0, IT 2), healer cap 1, off-row 1", "census: the line");
        pullsafe::censusReset(c, 1'000 + 60 * 60'000);
        check(pullsafe::censusText(c) == "bots: pullsafe hour: it-pulls 0, refused link 0 (T 0, VT 0, IT 0), healer cap 0, off-row 0", "census: reset");

        // Review fix: the hour starts when the switch turns on.
        pullsafe::Census w;
        pullsafe::censusSwitch(w, false, 1'000);
        check(w.startMs == 0, "census: off, no hour");
        pullsafe::censusSwitch(w, true, 500'000);
        check(w.startMs == 500'000 && w.on, "census: switched on, the hour starts now");
        w.itPulls = 2;
        pullsafe::censusSwitch(w, true, 600'000);
        check(w.startMs == 500'000 && w.itPulls == 2, "census: staying on keeps the hour");
        pullsafe::censusSwitch(w, false, 700'000);
        pullsafe::censusSwitch(w, true, 800'000);
        check(w.startMs == 800'000 && w.itPulls == 0, "census: off then on starts a new hour");

        // Review fix: it-pulls only the IT pulls the rules judged.
        const auto it = SoloCon::IncrediblyTough;
        check(pullsafe::countsItPull(true, it, false, false, false), "it-pulls: a judged IT pull counts");
        check(!pullsafe::countsItPull(true, it, true, false, false), "it-pulls: pull anyway does not count");
        check(!pullsafe::countsItPull(true, it, false, true, false), "it-pulls: an asked-for mob does not count");
        check(!pullsafe::countsItPull(true, it, false, false, true), "it-pulls: an exempt party does not count");
        check(!pullsafe::countsItPull(true, SoloCon::VeryTough, false, false, false), "it-pulls: VT does not count");
    }

    // ---- WIPEFIX A: no chain pull of a VT+ target (41.5.73 h1, Marcus at Valkurm spot 9) ----
    {
        // Roster: BLM15, WHM18 (Celienne, main healer), THF17, BLM18, WAR17 (tank), RDM16; avg 16, 6 here.
        const std::vector<Member> marcus{ { 4, 15 }, { partycomp::kWHM, 18 }, { 6, 17 }, { 4, 18 }, { 1, 17 }, { partycomp::kRDM, 16 } };
        const auto comp = partycomp::compOf(marcus);
        check(!partycomp::healerCapOver(comp, true).has_value(), "Marcus: the WHM18 is a real healer: no composition cap (Full)");
        check(pullsafe::mainHealerLevel(marcus) == 18 && pullsafe::ceilingLevel(16, 18) == 16, "Marcus: the healer ceiling does not lower avg 16");
        check(fullTop(16) == 22, "Marcus: the Full top is lv22 (the window line), the owner's VT..IT");
        // 03:55:10: Damselfly lv21 left while Snipper lv20 was on the tank at camp (still there at 03:55:46).
        check(conAt(16, 21) == SoloCon::VeryTough && conAt(16, 20) == SoloCon::Tough, "Marcus: at avg 16 Damselfly lv21 is VT, Snipper lv20 Tough");
        check(pullsafe::hardChainHolds(true, conAt(16, 21), 1), "Marcus: no chain pull of the lv21 Damselfly with the Snipper at camp");
        check(!pullsafe::hardChainHolds(true, conAt(16, 21), 0), "Marcus: the camp is clear: the VT+ pull goes");
        check(!pullsafe::hardChainHolds(true, SoloCon::Tough, 1), "chain: a Tough target still chains (as before)");
        check(!pullsafe::hardChainHolds(false, conAt(16, 21), 1), "chain: switch off: the chain pull goes as before");
        // After Celienne died: RDM16 + WAR tank is the composition cap's low branch, lv17 (the post-death line).
        std::vector<Member> after = marcus;
        after[1].healerHere       = false;
        const auto over           = partycomp::healerCapOver(partycomp::compOf(after), true);
        check(over == 1 && *partycomp::healerCapTop(over, 16, 16) == 17, "Marcus: WHM dead, RDM16 + melee tank caps at lv17 (the 03:57:19 line)");
    }

    // ---- WIPEFIX B: the PULL_SAFE link scan counts a roaming mate (41.5.73 h1, Munakumanuka at Sauromugue) ----
    {
        // Diving_Beetle lv27 at avg 22 is VT, a linking family: scanned. Its mate stood ~7 yalms from where the tank held
        // the first (8 from camp) at 04:03:58; at pick time it was off the path by more than its link radius.
        const float radius = 10.0f;
        const float off    = 14.0f; // the mate's distance from the path at pick time
        check(conAt(22, 27) == SoloCon::VeryTough && pullsafe::needsScan(true, conAt(22, 27), true), "Munaku: the lv27 beetle is a scanned VT linking target");
        check(!partyready::linksOnPath(off * off, radius, 0.0f), "Munaku: the snapshot scan misses a mate 14 yalms off the path (the 04:03:26 pass)");
        check(partyready::linksOnPath(off * off, pullsafe::scanRadius(true, radius), 0.0f), "Munaku: the PULL_SAFE scan counts it (radius + roam margin)");
        pullsafe::TargetFacts f;
        f.on          = true;
        f.con         = conAt(22, 27);
        f.familyLinks = true;
        f.linkers     = partyready::linksOnPath(off * off, pullsafe::scanRadius(true, radius), 0.0f) ? 1 : 0;
        check(pullsafe::refuseOf(f) == pullsafe::Refuse::Link, "Munaku: the beetle is refused (a VT pull of a linking family)");
        // The healer ceiling with the DB roster: RDM20, WHM15 (Dorcas), THF22, WAR23 (tank), WAR21, WAR24, avg 22.
        const std::vector<Member> muna{ { partycomp::kRDM, 20 }, { partycomp::kWHM, 15 }, { 6, 22 }, { 1, 23 }, { 1, 21 }, { 1, 24 } };
        check(!partycomp::healerCapOver(partycomp::compOf(muna), true).has_value(), "Munaku: the WHM15 is a real healer: Full");
        check(pullsafe::mainHealerLevel(muna) == 15 && pullsafe::ceilingLevel(22, 15) == 20 && fullTop(20) == 26,
              "Munaku: WHM15 sizes avg 22 as 20: top lv26, lv27 beetles out (live said lv28: see NOTES)");
        check(pullsafe::scanRadius(false, radius) == radius && pullsafe::scanRadius(true, 0.0f) == 0.0f, "scan radius: off or no link radius: unchanged");
        check(!partyready::linksOnPath(30.0f * 30.0f, pullsafe::scanRadius(true, radius), 0.0f), "scan radius: a mate 30 yalms off still does not count");
    }

    // ---- WIPES74 A: an aggressive neighbour of a Tough/VT target of a non-linking family (41.5.74 h2, Liley at Gusgen) ----
    {
        // DB roster: Alrin RDM12, Fehera MNK16, Georgiana BLM16, Isolde WHM18, Liley MNK15, Ned THF14: avg 15, 6 here.
        const int avg = (12 + 16 + 16 + 18 + 15 + 14) / 6;
        check(avg == 15, "Liley: avg 15");
        // 06:45:08 Ned went for Skeleton_Warrior lv16 (Tough); 06:45:44 two Skeleton_Warrior lv16 were on Isolde, 5 apart.
        // Skeleton_Warrior_GM (gusgen_mines/mobs.yaml): aggressive, no `links`: a non-linking family.
        check(conAt(avg, 16) == SoloCon::Tough && conAt(avg, 17) == SoloCon::Tough, "Liley: Skeleton_Warrior lv16-17 is Tough at avg 15");
        pullsafe::TargetFacts skel;
        skel.on          = true;
        skel.con         = conAt(avg, 16);
        skel.familyLinks = false;
        skel.aggroNear   = true; // the second skeleton within link range
        check(!pullsafe::needsScan(true, skel.con, false), "Liley: no link scan for a Tough non-linking family (unchanged)");
        check(pullsafe::needsAggroScan(true, skel.con, false), "Liley: a Tough target gets the aggressive-neighbour check");
        check(pullsafe::refuseOf(skel) == pullsafe::Refuse::Aggro, "Liley: Skeleton lv16 with an aggressive skeleton beside it: refused");
        check(std::string(pullsafe::refuseText(pullsafe::Refuse::Aggro, skel.con, false)) == "a T pull with an aggressive mob in link range",
              "Liley: the skip line names a non-linking family's refusal");
        skel.aggroNear = false;
        skel.linkers   = 2; // a non-linking family's mob party mates are not linkers (unchanged)
        check(pullsafe::refuseOf(skel) == pullsafe::Refuse::None, "Liley: a lone Tough skeleton is pullable; mates of a non-linking family do not refuse");
        skel.aggroNear = true;
        skel.con       = SoloCon::EvenMatch;
        check(pullsafe::refuseOf(skel) == pullsafe::Refuse::None, "Even Match and easier: no aggressive-neighbour check (as before)");
        skel.con = conAt(avg, 16);
        skel.on  = false;
        check(!pullsafe::needsAggroScan(false, SoloCon::Tough, false) && pullsafe::refuseOf(skel) == pullsafe::Refuse::None, "switch off: as before");
    }

    // ---- WIPES74 B: the PULL_SAFE scan is re-run as the puller opens (41.5.74 h2, Genevieve at Carpenters Landing) ----
    {
        // DB roster: Bokuza THF23, Dunus WHM23 (filler), Elaine BLM20, Genevieve RDM23, Soggosiggo WAR24, Vinard WAR20: avg 22.
        const int avg = (23 + 23 + 20 + 23 + 24 + 20) / 6;
        check(avg == 22, "Genevieve: avg 22");
        // 06:58:00 Bokuza picked Diving_Beetle lv28 51 yalms out (IT, a linking family: scanned, passed). 06:58:52 he opened
        // on it, 52 s after the scan; 06:59:55 a lv29 beetle was on the party with it.
        check(conAt(avg, 28) == SoloCon::IncrediblyTough && pullsafe::needsScan(true, conAt(avg, 28), true), "Genevieve: the lv28 beetle is a scanned IT target");
        check(pullsafe::recheckDrops(true, true, 1), "Genevieve: a linking mob on the path at the opening drops the pull");
        check(!pullsafe::recheckDrops(true, true, 0), "Genevieve: still clear at the opening: the pull goes");
        check(!pullsafe::recheckDrops(true, false, 1), "a target the rules did not scan (Even Match, an unlinked VT) is not re-scanned");
        check(!pullsafe::recheckDrops(false, true, 1), "switch off: no re-check");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
