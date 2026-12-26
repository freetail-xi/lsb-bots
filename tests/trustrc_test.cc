// QUEST_TRUSTS: the trust walk is reached after the mission is dropped, the registrar
// option is the one the server script reads, and a blocked quest does not stop the mission.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/trustrc_test.cc -o /tmp/trustrc_test && /tmp/trustrc_test

#include "bot_trust_walk.h"

#include <iostream>
#include <string_view>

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

namespace tw = bots::trustwalk;

auto main() -> int
{
    // Solo level 12-16 San d'Oria bot, trust armed, mission already dropped.
    check(tw::idleSwallowedTrust(true, false, false, false, false, true), "empty zone, pool bot: the old idle stand swallowed the walk");
    check(!tw::idleSwallowedTrust(true, false, true, false, false, true), "a player in the zone did not idle");
    check(!tw::idleSwallowedTrust(true, false, false, true, false, true), "town afk did not idle");
    check(!tw::idleSwallowedTrust(true, false, false, false, true, true), "an endgame bot with missions on did not idle");
    check(!tw::idleSwallowedTrust(true, true, false, false, false, true), "a mission still set did not idle");
    check(tw::nationGateSkipsMission(false, false), "no camp hold and no nation run: onMission was not called");
    check(!tw::nationGateSkipsMission(false, true), "nation run still entered onMission");
    check(tw::trustOwnsTick(true, true, false), "armed and free to move: think calls the walk");
    check(tw::idleSwallowedTrust(true, false, false, false, false, true) && tw::trustOwnsTick(true, true, false),
          "the reported bot is called even though the old idle stand swallowed it");
    check(tw::nationGateSkipsMission(false, false) && tw::trustOwnsTick(true, true, false), "the walk does not use the appetite gate");
    check(!tw::trustOwnsTick(false, true, false), "not armed");
    check(!tw::trustOwnsTick(true, false, false), "following or helping keeps the tick");
    check(!tw::trustOwnsTick(true, true, true), "a filler does not walk the trust quest");

    check(tw::trustBlock(12, true, tw::kQuestAvailable, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::None, "first trust, level 12, is offered");
    check(tw::trustBlock(16, true, tw::kQuestAvailable, tw::kQuestCompleted, tw::kQuestAvailable) == tw::Block::None, "another nation already complete is offered");
    check(tw::trustBlock(12, true, tw::kQuestAccepted, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::None, "accepted walks to the teacher");
    check(tw::trustBlock(4, true, tw::kQuestAvailable, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::Level, "under level 5 is not offered");
    check(tw::trustBlock(12, false, tw::kQuestAvailable, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::QuestsDisabled, "trust quests disabled");
    check(tw::trustBlock(12, true, tw::kQuestAvailable, tw::kQuestAccepted, tw::kQuestAvailable) == tw::Block::Registrar,
          "another nation's trust still accepted: the registrar starts no cutscene");
    check(tw::trustBlock(12, true, tw::kQuestCompleted, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::Completed, "already complete is not offered again");

    check(tw::trustStop(tw::Block::None, false, -1) == tw::Stop::Walk, "first stop of a mission may walk");
    check(tw::trustStop(tw::Block::Registrar, false, -1) == tw::Stop::Prerequisite, "a blocked quest does not stop the mission");
    check(tw::trustStop(tw::Block::Level, true, 10) == tw::Stop::Prerequisite, "level blocks before the cooldown");
    check(tw::trustStop(tw::Block::None, true, 5 * 60 * 60) == tw::Stop::Cooldown, "same mission inside 6 hours does not stop again");
    check(tw::trustStop(tw::Block::None, true, tw::kStopCooldownSec) == tw::Stop::Walk, "same mission at 6 hours may stop");
    check(tw::trustStop(tw::Block::None, false, 60) == tw::Stop::Walk, "a different mission is not the cooldown");

    check(tw::registerOption(3500, 3500, 3504) == 2, "Gondebaud 3500 accepts on option 2");
    check(tw::registerOption(3504, 3500, 3504) == 2, "Gondebaud 3504 accepts on option 2");
    check(tw::registerOption(434, 434, 438) == 2, "Clarion Star 434 accepts on option 2");
    check(tw::registerOption(438, 434, 438) == 2, "Clarion Star 438 accepts on option 2");
    check(tw::registerOption(863, 863, 867) == 2, "Wetata 863 accepts on option 2");
    check(tw::registerOption(867, 863, 867) == 2, "Wetata 867 accepts on option 2");
    check(tw::registerOption(3500, 3500, 3504) != 0, "option 0 does not accept San d'Oria");
    check(tw::registerOption(893, 3500, 3504) == 0, "Excenmille 893 does not read the option");
    check(tw::registerOption(980, 434, 438) == 0, "Naji 980 does not read the option");
    check(tw::registerOption(435, 863, 867) == 0, "Kupipi 435 does not read the option");
    check(tw::registerOption(3505, 3500, 3504) == 0, "Gondebaud's refusal cutscene is not an accept");

    check(tw::blockRc(tw::Block::Registrar) == tw::Rc::BlockRegistrar, "registrar block has its own log state");
    check(tw::blockLine(tw::Block::Registrar)[0] != '\0', "registrar block names the reason");
    check(std::string_view(tw::blockLine(tw::Block::Level)).find("trip stopped, quest gate armed") != std::string_view::npos,
          "a quest the registrar will not offer stops the trip and arms the gate");

    check(tw::fightYieldsWalk(false, true), "engaged -> no walk");
    check(tw::fightYieldsWalk(true, false), "under attack -> no walk");
    check(!tw::fightYieldsWalk(false, false), "clear of a fight still walks");

    check(tw::trustArmedBusy(true, 1), "armed bot is busy");
    check(!tw::trustArmedBusy(false, 1), "switch off leaves an armed flag idle");
    check(!tw::trustArmedBusy(true, 0), "an unarmed bot is not busy");

    check(tw::trustWalkWait(tw::WalkGates{ .recruiting = tw::recruitLeaderWaits(true, false) }) == tw::Wait::Recruit,
          "recruit leader with no party waits");
    check(tw::waitHolds(tw::Wait::Recruit, false), "that wait holds while nothing is attacking");
    check(!tw::waitHolds(tw::Wait::Recruit, true), "a fight is not held by the recruit wait");
    check(!tw::recruitLeaderWaits(false, false), "no recruit row does not wait");
    check(tw::trustWalkWait(tw::WalkGates{}) == tw::Wait::None, "no gate still walks");

    check(tw::trustBlock(4, false, tw::kQuestAccepted, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::None,
          "accepted skips the level and ENABLE_TRUST_QUESTS checks");
    check(tw::trustBlock(4, false, tw::kQuestAvailable, tw::kQuestAvailable, tw::kQuestAvailable) == tw::Block::Level,
          "an available quest under level 5 is still not offered");

    check(tw::trustScene(10, 10, 20, 434, 434, 438) == tw::Scene::Register, "registrar option 2 only when the target is the registrar");
    check(tw::trustScene(99, 10, 20, 434, 434, 438) == tw::Scene::Other, "the same csid on another npc is not option 2");
    check(tw::trustScene(20, 10, 20, 980, 434, 438) == tw::Scene::Teacher, "the teacher npc is option 0");

    check(tw::Rc::WaitingFiller != tw::Rc::WaitingFollow, "filler and follow waits log separately");
    check(tw::logsWalkCalled(tw::Rc::WaitingFiller), "after a filler wait, walk called from think logs again");
    check(tw::logsWalkCalled(tw::Rc::WaitingFollow), "after a follow wait, walk called from think logs again");
    check(tw::logsWalkCalled(tw::Rc::WaitingRecruit), "after a recruit wait, walk called from think logs again");
    check(!tw::logsWalkCalled(tw::Rc::Walking), "a walk already under way does not log called again");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
