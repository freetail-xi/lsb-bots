// The pull clock's reason names, and which reasons advance it. pull_clock_test.cc steps the clock.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/clock_names_test.cc -o /tmp/clock_names_test && /tmp/clock_names_test

#include "bot_pull_clock.h"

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
    using namespace bots::pullclock;

    check(std::string(nameOf(Reason::Pulled)) == "pulled", "pulled");
    check(std::string(nameOf(Reason::Resting)) == "resting", "resting");
    check(std::string(nameOf(Reason::WaitingMembers)) == "waiting for members", "waiting for members");
    check(std::string(nameOf(Reason::NoPreyInWindow)) == "no prey in the window", "no prey in the window");
    check(std::string(nameOf(Reason::OnlyUnsafe)) == "only unsafe prey", "only unsafe prey");
    check(std::string(nameOf(Reason::NothingUp)) == "nothing up", "nothing up");

    // The clock counts a dry camp. A pull, a rest and a wait for members do not add idle time.
    check(!advances(Reason::Pulled) && !advances(Reason::Resting) && !advances(Reason::WaitingMembers), "a pull, a rest and a wait do not advance");
    check(advances(Reason::NoPreyInWindow) && advances(Reason::OnlyUnsafe) && advances(Reason::NothingUp), "no prey, unsafe prey and nothing up do");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
