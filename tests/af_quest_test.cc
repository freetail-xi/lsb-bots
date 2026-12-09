// Step choice and the level gate. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/af_quest_test.cc -o /tmp/af_quest_test && /tmp/af_quest_test

#include "bot_artifact.h"
#include "bot_quest_group.h"

#include <cstring>
#include <iostream>
#include <string>

namespace
{

auto fail(const std::string& line) -> void
{
    std::cerr << "FAIL " << line << "\n";
}

auto nameAt(const bots::afq::Snap& snap) -> const char*
{
    const auto index = bots::afq::findStep(snap);
    if (index < 0)
    {
        return "";
    }
    return bots::afq::kSteps[static_cast<std::size_t>(index)].name;
}

auto hold(bots::afq::Snap& snap, const uint16_t item, const uint32_t count) -> void
{
    snap.hold[snap.nHold++] = { item, count };
}

} // namespace

int main()
{
    int bad = 0;
    const auto check = [&](const bool ok, const char* msg) {
        if (!ok)
        {
            fail(msg);
            ++bad;
        }
    };

    check(bots::afq::kFactBase == 6000, "fact base");
    check(bots::afq::stepCount() == 38, "seven quests, thirty-eight steps");
    for (const auto& step : bots::afq::kSteps)
    {
        check(step.job == 1 || step.job == 2 || step.job == 3 || step.job == 6 || step.job == 8 || step.job == 10 || step.job == 11,
              "WAR MNK WHM THF DRK BRD RNG");
    }

    bots::afq::Snap whm{};
    whm.job      = 3;
    whm.level    = 39;
    whm.gate     = 40;
    whm.unlocked = true;
    whm.status   = 0;
    whm.prog     = 0;
    check(std::strcmp(nameAt(whm), "") == 0, "whm below the gate does not accept");

    whm.level = 40;
    check(std::strcmp(nameAt(whm), "whm accept") == 0, "whm at the gate accepts");
    whm.unlocked = false;
    check(std::strcmp(nameAt(whm), "whm accept") == 0, "a starting job does not need the unlock bit");

    whm.job = 4;
    check(std::strcmp(nameAt(whm), "") == 0, "blm is not walked");
    whm.job = 3;

    whm.status = 2;
    check(std::strcmp(nameAt(whm), "") == 0, "a completed quest matches nothing");

    whm.status = 1;
    whm.level  = 20;
    hold(whm, 1096, 1);
    check(std::strcmp(nameAt(whm), "whm trade") == 0, "a held pass is traded, even under the gate");

    bots::afq::Snap fight = whm;
    fight.nHold           = 0;
    fight.mobUp           = true;
    check(std::strcmp(nameAt(fight), "marchelute") == 0, "no pass and the nm up is the fight");
    fight.mobUp = false;
    check(std::strcmp(nameAt(fight), "valkurm pop") == 0, "no pass and the nm down is the pop");

    bots::afq::Snap mnk{};
    mnk.job      = 2;
    mnk.level    = 50;
    mnk.gate     = 40;
    mnk.unlocked = true;
    mnk.status   = 1;
    mnk.mobUp    = false;
    check(std::strcmp(nameAt(mnk), "gusgen pickaxe") == 0, "the pop is the step even with no pickaxe");
    mnk.mobUp = true;
    check(std::strcmp(nameAt(mnk), "wandering ghost") == 0, "the ghost up is the fight");
    hold(mnk, 13122, 1);
    check(std::strcmp(nameAt(mnk), "mnk trade") == 0, "the pendant is turned in");

    bots::afq::Snap rng{};
    rng.job    = 11;
    rng.level  = 40;
    rng.gate   = 40;
    rng.status = 0;
    check(std::strcmp(nameAt(rng), "") == 0, "ranger does not start locked");
    rng.unlocked = true;
    check(std::strcmp(nameAt(rng), "rng accept") == 0, "ranger at the gate, unlocked, accepts");

    rng.status = 1;
    rng.prog   = 0;
    rng.level  = 15;
    check(std::strcmp(nameAt(rng), "rng perchond") == 0, "accepted ranger under the gate still talks to perchond");
    rng.prog = 1;
    check(std::strcmp(nameAt(rng), "rng glittersand") == 0, "prog 1 without sand is the farm");
    hold(rng, 1107, 1);
    check(std::strcmp(nameAt(rng), "rng sand trade") == 0, "prog 1 with sand is the trade");
    rng.nHold = 0;
    rng.prog  = 2;
    check(std::strcmp(nameAt(rng), "rng alexius") == 0, "prog 2 is alexius");
    rng.prog = 3;
    check(std::strcmp(nameAt(rng), "rng qm") == 0, "prog 3 is the jugner ???");
    rng.prog = 4;
    check(std::strcmp(nameAt(rng), "rng finish") == 0, "prog 4 is the finish");

    // Pop steps carry their NM level. A fight step does not, even when the group fight records one.
    {
        int pops = 0;
        for (const auto& step : bots::afq::kSteps)
        {
            const int lv = bots::afq::popNmLevel(step);
            if (std::strcmp(step.name, "valkurm pop") == 0)
            {
                check(lv == 41, "valkurm pop is Marchelute lv 41");
                ++pops;
            }
            else if (std::strcmp(step.name, "gusgen pickaxe") == 0)
            {
                check(lv == 45, "gusgen pickaxe is Wandering Ghost lv 45");
                ++pops;
            }
            else if (std::strcmp(step.name, "tros pop") == 0)
            {
                check(lv == 44, "tros pop is Tros lv 44");
                ++pops;
            }
            else if (std::strcmp(step.name, "war pop") == 0)
            {
                check(lv == 45, "war pop is Gavotvut lv 45");
                ++pops;
            }
            else if (std::strcmp(step.name, "drk cherry") == 0)
            {
                check(lv == 45, "drk cherry is Vaa Huja lv 45");
                ++pops;
            }
            else
            {
                check(lv == 0, "no pop level on other steps");
            }
        }
        check(pops == 5, "five pop steps");
        check(bots::afq::ladderMinutes(1) == 5 && bots::afq::ladderMinutes(2) == 10 && bots::afq::ladderMinutes(3) == 20 &&
                  bots::afq::ladderMinutes(4) == 40 && bots::afq::ladderMinutes(9) == 40 && bots::afq::ladderMinutes(0) == 5,
              "5/10/20/40 ladder");
    }

    // Grok merge fix round (agy #12): a WHM 2-hour wait survives a switch to WAR (no quest) and back.
    {
        uint8_t hold = 3;
        long    until = 7200;
        uint8_t park  = 0;
        long    parkUntil = 0;
        check(bots::afq::waiting(hold, until, park, parkUntil, uint8_t{ 3 }, 100L), "WHM waits");
        check(!bots::afq::waiting(hold, until, park, parkUntil, uint8_t{ 1 }, 100L), "WAR does not wait on WHM's clock");
        bots::afq::retarget(hold, until, park, parkUntil, uint8_t{ 1 }, 100L);
        until = 100 + 3600; // WAR: no quest, an hour
        check(hold == 1 && park == 3 && parkUntil == 7200, "WHM wait parked");
        check(bots::afq::waiting(hold, until, park, parkUntil, uint8_t{ 3 }, 200L), "back on WHM: still waiting");
        check(!bots::afq::waiting(hold, until, park, parkUntil, uint8_t{ 2 }, 200L), "MNK free");
        check(!bots::afq::waiting(hold, until, park, parkUntil, uint8_t{ 3 }, 7300L), "WHM free after its two hours");
        // Retarget to the parked job restores its clock.
        bots::afq::retarget(hold, until, park, parkUntil, uint8_t{ 3 }, 300L);
        check(hold == 3 && until == 7200 && park == 1 && parkUntil == 3700, "WHM clock live again, WAR parked");
        // Same job: nothing moves.
        bots::afq::retarget(hold, until, park, parkUntil, uint8_t{ 3 }, 400L);
        check(hold == 3 && until == 7200, "same job keeps its clock");
        // An expired wait is not parked.
        uint8_t h2 = 2;
        long    u2 = 50;
        uint8_t p2 = 0;
        long    pu2 = 0;
        bots::afq::retarget(h2, u2, p2, pu2, uint8_t{ 11 }, 100L);
        check(h2 == 11 && u2 == 0 && p2 == 0, "expired wait dropped, not parked");
    }

    // BRD Painful Memory. The bracelet gates the pop. Tros up is the fight.
    {
        bots::afq::Snap brd{};
        brd.job      = 10;
        brd.level    = 40;
        brd.gate     = 40;
        brd.status   = 0;
        brd.unlocked = false;
        check(std::strcmp(nameAt(brd), "") == 0, "bard does not start locked");
        brd.unlocked = true;
        check(std::strcmp(nameAt(brd), "") == 0, "bard without Path of the Bard does not accept");
        brd.prior = true;
        check(std::strcmp(nameAt(brd), "brd accept") == 0, "bard at the gate, unlocked, path done, accepts");
        brd.status = 1;
        brd.prog   = 0;
        check(std::strcmp(nameAt(brd), "") == 0, "no bracelet, no pop");
        brd.ki[brd.nKi++] = 228;
        check(std::strcmp(nameAt(brd), "tros pop") == 0, "bracelet and tros down is the pop");
        brd.mobUp = true;
        check(std::strcmp(nameAt(brd), "tros") == 0, "tros up is the fight");
        brd.mobUp = false;
        brd.prog  = 1;
        check(std::strcmp(nameAt(brd), "brd finish") == 0, "prog 1 is the waters cutscene");
    }

    // THF. The stew step is the trade, with or without the bowl in hand.
    {
        bots::afq::Snap thf{};
        thf.job    = 6;
        thf.level  = 40;
        thf.gate   = 40;
        thf.status = 0;
        check(std::strcmp(nameAt(thf), "thf accept") == 0, "thief accepts");
        thf.status = 1;
        thf.prog   = 0;
        check(std::strcmp(nameAt(thf), "") == 0, "harnek wants the letter");
        thf.ki[thf.nKi++] = 183;
        check(std::strcmp(nameAt(thf), "thf harnek") == 0, "the letter goes to harnek");
        thf.nKi  = 0;
        thf.prog = 1;
        check(std::strcmp(nameAt(thf), "thf elfriede") == 0, "prog 1 is elfriede");
        thf.prog = 2;
        check(std::strcmp(nameAt(thf), "thf stew") == 0, "prog 2 without the stew is still the trade");
        hold(thf, 4569, 1);
        check(std::strcmp(nameAt(thf), "thf stew") == 0, "prog 2 with the stew is the trade");
        thf.prog = 3;
        check(std::strcmp(nameAt(thf), "thf finish") == 0, "prog 3 is the finish");
    }

    // WAR. Both orcs down and nmKilled below 3 is the pop. The grip key item is turned in before another pop.
    {
        bots::afq::Snap war{};
        war.job    = 1;
        war.level  = 40;
        war.gate   = 40;
        war.status = 0;
        check(std::strcmp(nameAt(war), "war accept") == 0, "warrior accepts");
        war.status = 1;
        war.killed = 0;
        check(std::strcmp(nameAt(war), "war pop") == 0, "both orcs down, neither killed, is the pop");
        war.killed = 1;
        check(std::strcmp(nameAt(war), "war pop") == 0, "one kill bit, both down, is still the pop");
        war.killed = 2;
        check(std::strcmp(nameAt(war), "war pop") == 0, "two kill bits, both down, is still the pop");
        war.mobUp = true;
        check(std::strcmp(nameAt(war), "gavotvut") == 0, "an orc up with a partial mask is the fight");
        war.killed = 0;
        check(std::strcmp(nameAt(war), "gavotvut") == 0, "an orc up is the fight");
        war.killed = 3;
        check(std::strcmp(nameAt(war), "") == 0, "both kill bits and an orc still up is not another fight");
        war.mobUp  = false;
        check(std::strcmp(nameAt(war), "war flap ki") == 0, "both dead is the key item click");
        war.prog   = 1;
        war.killed = 0;
        war.mobUp  = true;
        war.dayDue = false;
        check(std::strcmp(nameAt(war), "") == 0, "prog 1 does not return to the pop or the fight");
        war.mobUp  = false;
        check(std::strcmp(nameAt(war), "") == 0, "prog 1 with both down is not the pop");
        war.prog   = 0;
        war.killed = 3;
        war.dayDue = true;
        war.ki[war.nKi++] = 208;
        check(std::strcmp(nameAt(war), "war grip") == 0, "the grip is turned in to phara");
        war.nKi    = 0;
        war.prog   = 1;
        war.dayDue = false;
        check(std::strcmp(nameAt(war), "") == 0, "the sword waits for the next day");
        war.dayDue = true;
        check(std::strcmp(nameAt(war), "war sword") == 0, "the next day phara gives the sword");
        war.prog = 2;
        war.ki[war.nKi++] = 209;
        check(std::strcmp(nameAt(war), "war naji") == 0, "yasin's sword goes to naji");
    }

    // DRK. The formula key item finishes. The cherry trade is only while Vaa Huja is down.
    {
        bots::afq::Snap drk{};
        drk.job      = 8;
        drk.level    = 40;
        drk.gate     = 40;
        drk.unlocked = true;
        drk.status   = 0;
        check(std::strcmp(nameAt(drk), "drk accept") == 0, "dark knight accepts");
        drk.status = 1;
        drk.prog   = 0;
        check(std::strcmp(nameAt(drk), "drk letter") == 0, "prog 0 is mighty fist");
        drk.prog = 1;
        check(std::strcmp(nameAt(drk), "drk cochal") == 0, "prog 1 is cochal");
        drk.prog = 2;
        check(std::strcmp(nameAt(drk), "drk cherry") == 0, "prog 2 and the nm down is the cherry");
        drk.mobUp = true;
        check(std::strcmp(nameAt(drk), "vaa huja") == 0, "vaa huja up is the fight");
        drk.mobUp = false;
        drk.prog  = 3;
        check(std::strcmp(nameAt(drk), "drk formula") == 0, "prog 3 is the formula click");
        drk.ki[drk.nKi++] = 235;
        check(std::strcmp(nameAt(drk), "drk finish") == 0, "the formula is turned in");
    }

    // Party size and level. Solo needs the NM + 2. A QUEST_GROUPS fight wants 3 within 3 of that line.
    {
        check(bots::afq::partyMayFight(1, false, 46, 44), "solo 46 takes tros 44");
        check(!bots::afq::partyMayFight(1, false, 45, 44), "solo 45 does not take tros 44");
        check(bots::afq::partyMayFight(2, false, 41, 44), "a pair at 41 takes tros");
        check(!bots::afq::partyMayFight(2, false, 40, 44), "a pair at 40 does not take tros");
        check(bots::afq::partyMayFight(3, true, 39, 44), "three with a healer at 39 take tros");
        check(!bots::afq::partyMayFight(3, false, 40, 44), "three without a healer at 40 do not");
        check(bots::afq::partyMayFight(3, false, 41, 44), "three at 41 take tros");
        check(bots::afq::groupMayTake(3, 43, 44), "three at 43 may form for tros");
        check(!bots::afq::groupMayTake(3, 42, 44), "three at 42 may not form for tros");
        check(!bots::afq::groupMayTake(2, 50, 44), "two do not form a fight group");
        check(bots::afq::groupMayTake(3, 44, 45), "three at 44 may form for gavotvut");
        check(!bots::afq::groupMayTake(3, 43, 45), "three at 43 may not form for gavotvut");
        for (const int nm : { 44, 45 })
        {
            for (const int size : { 1, 2, 3 })
            {
                for (const int level : { 38, 40, 43, 46, 50 })
                {
                    for (const bool healer : { false, true })
                    {
                        const bool may = bots::afq::partyMayFight(size, healer, level, nm);
                        const bool refused = bots::questgroup::bossFightRefused(true, false, false, size, healer, level, nm);
                        check(may == !refused, "partyMayFight matches the quest-group fight rule");
                    }
                }
            }
            const int need = nm + 2;
            check(bots::afq::groupMayTake(3, 43, nm) == bots::questgroup::groupCanTake(bots::questgroup::GateKind::Fight, 3, 43, need),
                  "groupMayTake matches the fight gate");
        }
        check(bots::afq::gateFact(10) != 0xFFFF && bots::afq::gateFact(1) != bots::afq::gateFact(10), "bard and warrior gates differ");
        check(bots::afq::gateFact(3) == 0xFFFF, "white mage has no group gate");
        check(bots::afq::gateFact(2) == 0xFFFF && bots::afq::gateFact(6) == 0xFFFF && bots::afq::gateFact(11) == 0xFFFF,
              "monk, thief and ranger have no group gate");
        const auto drkGate = bots::afq::gateFact(8);
        const auto* drkStep = bots::afq::stepAt(drkGate);
        check(drkStep != nullptr && drkStep->job == 8 && drkStep->group, "dark knight gate is its first group step");
        check(bots::afq::gateFact(8) != bots::afq::gateFact(10), "dark knight and bard gates differ");
    }

    // judgedLevel, and the fact-index edges. A pop and a group fight carry the NM level. Anything else is 0.
    {
        int judged = 0;
        for (const auto& step : bots::afq::kSteps)
        {
            const int level = bots::afq::judgedLevel(step);
            const bool pop = step.kind == bots::afq::Kind::Npc && step.mob == bots::afq::Mob::Down && step.nmLevel > 0;
            const bool groupFight = step.group && step.kind == bots::afq::Kind::Nm && step.nmLevel > 0;
            if (pop || groupFight)
            {
                check(level == step.nmLevel, step.name);
                ++judged;
            }
            else
            {
                check(level == 0, step.name);
            }
        }
        check(judged == 8, "five pops and three group fights are judged ahead of the walk");
        const auto last = static_cast<uint16_t>(bots::afq::kFactBase + bots::afq::stepCount() - 1);
        check(bots::afq::stepAt(0) == nullptr && bots::afq::stepAt(5999) == nullptr, "below the fact base");
        check(bots::afq::stepAt(bots::afq::kFactBase) == &bots::afq::kSteps[0], "first step");
        check(bots::afq::stepAt(last) == &bots::afq::kSteps[bots::afq::stepCount() - 1], "last step");
        check(bots::afq::stepAt(static_cast<uint16_t>(last + 1)) == nullptr && bots::afq::stepAt(0xFFFF) == nullptr, "past the table");
        check(bots::afq::isAfGate(bots::afq::kFactBase) && bots::afq::isAfGate(last), "facts in the table are artifact gates");
        check(!bots::afq::isAfGate(5999) && !bots::afq::isAfGate(0xFFFF) && !bots::afq::isAfGate(static_cast<uint16_t>(last + 1)),
              "outside the table is not an artifact gate");
    }

    if (bad != 0)
    {
        std::cerr << bad << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
