// Which walk labels arm the stall clock. line_stall_test.cc covers the learned penalty, not this list.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/stall_label_test.cc -o /tmp/stall_label_test && /tmp/stall_label_test

#include "bot_stall.h"

#include <iostream>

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

} // namespace

int main()
{
    using namespace bots;

    check(partyWalkLabel("pfollow") && partyWalkLabel("follow") && partyWalkLabel("recruit"), "follow and a recruit yank");
    check(partyWalkLabel("camp") && partyWalkLabel("party") && partyWalkLabel("starter"), "a camp walk, the meet, and the starter yank");
    check(!partyWalkLabel("") && !partyWalkLabel("shop") && !partyWalkLabel("PFOLLOW"), "empty, a shop, and the wrong case do not");
    check(!partyWalkLabel("camp ") && !partyWalkLabel("follow2") && !partyWalkLabel("partyfollow"), "a longer label is not one of these");

    // An instant hop ends the same set, including a "follow" walk started while MOVE_PARTY was off.
    check(dropsPartyRoute("follow") && dropsPartyRoute("pfollow") && dropsPartyRoute("starter"), "a follow walk is dropped with the other party routes");
    check(dropsPartyRoute("camp") && dropsPartyRoute("party") && dropsPartyRoute("recruit"), "camp, the meet, and a recruit yank are dropped");
    check(!dropsPartyRoute("shop") && !dropsPartyRoute("mission") && !dropsPartyRoute(""), "a shop, a mission, and no walk are left in place");

    // MOVE_FALLBACK_SECONDS 0 arms nothing. A party label arms while the fallback is on.
    check(!stallArms("camp", 0) && !stallArms("follow", 0), "a fallback of 0 arms nothing");
    check(stallArms("camp", 1) && !stallArms("shop", 60), "a party label arms, a shop label does not");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
