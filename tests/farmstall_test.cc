// Farm-walk stall decision. Switch off keeps the party-only rule.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/farmstall_test.cc -o /tmp/farmstall_test && /tmp/farmstall_test

#include "bot_stall.h"

#include <iostream>
#include <string>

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

    check(!walkStallArms(false, "farm", 60), "switch off: a farm walk does not arm");
    check(walkStallArms(false, "party", 60) && walkStallArms(false, "camp", 60), "switch off: a party walk still arms");
    check(!walkStallArms(false, "shop", 60) && !walkStallArms(true, "shop", 60), "a shop walk does not arm");
    check(walkStallArms(true, "farm", 60), "switch on: a farm walk arms");
    check(!walkStallArms(true, "farm", 0) && !walkStallArms(true, "party", 0), "a fallback of 0 arms nothing");

    check(!walkStallLine(false, true, "farm"), "switch off: within 5 of a line still counts as arrival for a farm walk");
    check(walkStallLine(false, true, "party") && walkStallLine(true, true, "party"), "a party line stand is not arrival");
    check(walkStallLine(true, true, "farm"), "switch on: a farm line stand is not arrival");
    check(!walkStallLine(true, false, "farm") && !walkStallLine(false, false, "party"), "not a line stand: within 5 can still be arrival");

    check(walkStallResets(false, false, false, false, true) == stallResets(false, false, false, true), "switch off: walking still resets");
    check(walkStallResets(false, true, true, false, false) == stallResets(true, true, false, false), "switch off: a party line stand does not reset");
    check(walkStallResets(false, false, true, false, false) == stallResets(false, true, false, false), "switch off: within 5 of a non-party stand resets");
    check(!walkStallResets(true, false, false, false, true), "in the join pocket, a shuffle is not progress");
    check(walkStallResets(true, false, false, true, false), "in the join pocket, closing on the line is progress");
    check(walkStallResets(false, false, false, false, true), "outside the pocket, walking resets");

    check(farmJoinPocket(true, true, true, 0.0f), "standing on the joined plan's start");
    check(farmJoinPocket(true, true, true, kDeadEndNear), "still inside the pocket");
    check(!farmJoinPocket(true, true, true, kDeadEndNear + 0.1f), "left the pocket");
    check(!farmJoinPocket(false, true, true, 0.0f), "switch off: the pocket rule is off");
    check(!farmJoinPocket(true, false, true, 0.0f), "not a farm walk");
    check(!farmJoinPocket(true, true, false, 0.0f), "not a joined route");
    check(!farmJoinPocket(true, true, true, -1.0f), "no join start");

    check(farmStallDone(false, true, true, false, true) == FarmStallDone::None, "switch off: no farm stall action");
    check(farmStallDone(true, false, true, false, true) == FarmStallDone::None, "not a farm walk: no farm stall action");
    check(farmStallDone(true, true, false, false, true) == FarmStallDone::None, "the clock is not due");
    check(farmStallDone(true, true, true, false, true) == FarmStallDone::Retry, "first stall takes another line");
    check(farmStallDone(true, true, true, true, true) == FarmStallDone::Fail, "the retry already happened: fail");
    check(farmStallDone(true, true, true, false, false) == FarmStallDone::Fail, "no other line: fail on the first stall");

    check(farmStallLine("z302", "Konschtat Highlands") == "farmstall: z302 in Konschtat Highlands", "census line");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
