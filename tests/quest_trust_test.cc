// QUEST_TRUSTS: which trusts to call, the slot count, and the forbidden cases.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/quest_trust_test.cc -o /tmp/quest_trust_test && /tmp/quest_trust_test

#include "bot_trust_pick.h"

#include <iostream>
#include <string>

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

namespace tp = bots::trustpick;

auto main() -> int
{
    check(tp::trustCap(false, false) == 3, "no RoV key items: 3 trusts");
    check(tp::trustCap(true, false) == 4, "Rhapsody in White: 4");
    check(tp::trustCap(true, true) == 5, "White and Crimson: 5");
    check(tp::trustCap(false, true) == 3, "Crimson without White stays at 3");

    check(tp::starterSpell(0) == 899 && tp::roleOf(899) == tp::Role::Tank, "San d'Oria starter is Excenmille, a tank");
    check(tp::starterSpell(1) == 897 && tp::roleOf(897) == tp::Role::Tank, "Bastok starter is Naji, a tank");
    check(tp::starterSpell(2) == 898 && tp::roleOf(898) == tp::Role::Healer, "Windurst starter is Kupipi, a healer");
    check(std::string(tp::starterName(2)) == "Trust: Windurst", "Windurst quest name");

    check(tp::battlefieldAllows(32, 140), "save the children allows trusts");
    check(!tp::battlefieldAllows(1, 140), "an unknown battlefield does not");

    check(tp::denied(false, false, false, true, false, true, true, false, false, false, 3) == tp::Deny::CastingOff, "casting off");
    check(tp::denied(true, true, false, true, false, true, true, false, false, false, 3) == tp::Deny::RealPlayer, "a real player in the party");
    check(tp::denied(true, false, true, true, false, true, true, false, false, false, 3) == tp::Deny::Alliance, "an alliance");
    check(tp::denied(true, false, false, false, false, true, true, false, false, false, 3) == tp::Deny::Zone, "the zone forbids trusts");
    check(tp::denied(true, false, false, true, true, false, true, false, false, false, 3) == tp::Deny::Battlefield, "this battlefield forbids trusts");
    check(tp::denied(true, false, false, true, true, true, true, false, false, false, 3) == tp::Deny::None, "save the children, zone allows, leader");
    check(tp::denied(true, false, false, true, false, false, false, false, false, false, 3) == tp::Deny::NotLeader, "not the leader");
    check(tp::denied(true, false, false, true, false, false, true, true, false, false, 3) == tp::Deny::Seeking, "seeking a party");
    check(tp::denied(true, false, false, true, false, false, true, false, true, false, 3) == tp::Deny::Enmity, "already in a fight");
    check(tp::denied(true, false, false, true, false, false, true, false, false, true, 3) == tp::Deny::PartyDelay, "someone just joined");
    check(tp::denied(true, false, false, true, false, false, true, false, false, false, 0) == tp::Deny::NoRoom, "the party is full");

    {
        const std::vector<tp::Known> known{
            { 901, tp::Role::Other },
            { 897, tp::Role::Tank },
            { 898, tp::Role::Healer },
            { 899, tp::Role::Tank },
            { 898, tp::Role::Healer },
        };
        const auto ids = tp::pick(known, 3, 5);
        check(ids.size() == 3 && ids[0] == 898 && ids[1] == 897 && ids[2] == 899, "healer, then tanks, duplicate dropped");
        const auto one = tp::pick(known, 3, 1);
        check(one.size() == 1 && one[0] == 898, "one free seat takes the healer");
        check(tp::pick(known, 0, 5).empty(), "cap 0 calls nobody");
        check(tp::pick({}, 3, 3).empty(), "no spells: nobody to call");
    }

    check(std::string(tp::nameOf(912)) == "Naja Salaheem", "cipher trust Naja is named");
    check(std::string(tp::nameOf(922)) == "Lehko Habhoka", "cipher trust Lehko is named");
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
