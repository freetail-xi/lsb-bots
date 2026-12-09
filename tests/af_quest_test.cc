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

    if (bad != 0)
    {
        std::cerr << bad << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
