// Step choice and the level gate. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/af_quest_test.cc -o /tmp/af_quest_test && /tmp/af_quest_test

#include "bot_artifact.h"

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
    check(bots::afq::stepCount() == 15, "three quests, fifteen steps");
    for (const auto& step : bots::afq::kSteps)
    {
        check(step.job == 2 || step.job == 3 || step.job == 11, "only MNK WHM RNG");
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

    whm.job = 1;
    check(std::strcmp(nameAt(whm), "") == 0, "war is not one of the three");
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

    // Grok merge fix round (agy #6): the pop steps carry their NM level; nothing else does.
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
            else
            {
                check(lv == 0, "no NM level on other steps");
            }
        }
        check(pops == 2, "two pop steps");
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

    if (bad != 0)
    {
        std::cerr << bad << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
