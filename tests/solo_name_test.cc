// The death-book key and the engage-kept labels. solo_pick_test.cc calls the gates, not these two.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/solo_name_test.cc -o /tmp/solo_name_test && /tmp/solo_name_test

#include "bot_solo_pick.h"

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

    // Spaces, underscores and hyphens are the same break. The whole name is kept, not the species.
    check(soloDeathName("Onyx Quadav") == "onyx quadav", "a packet name");
    check(soloDeathName("Onyx_Quadav") == soloDeathName("onyx-quadav"), "a script name and a hyphenated name match");
    check(soloDeathName("  Onyx__Quadav  ") == "onyx quadav", "breaks at either end collapse to one space");
    check(soloDeathName("Amethyst Quadav") != soloDeathName("Onyx Quadav"), "an Amethyst Quadav is not an Onyx Quadav");
    check(soloDeathName("Onyx") == "onyx" && soloDeathName("Onyx") != "onyx quadav", "the species alone is not the whole name");
    check(soloDeathName("").empty() && soloDeathName("___").empty() && soloDeathName("A") == "a", "empty, only breaks, and one letter");

    check(std::string(engageKeptLabel(EngageKept::Off)) == "switch off", "switch off");
    check(std::string(engageKeptLabel(EngageKept::Party)) == "party", "party");
    check(std::string(engageKeptLabel(EngageKept::Ordered)) == "ordered", "ordered");
    check(std::string(engageKeptLabel(EngageKept::NotChosen)) == "not chosen", "not chosen");
    check(std::string(engageKeptLabel(EngageKept::OnBot)) == "on the bot", "on the bot");
    check(std::string(engageKeptLabel(EngageKept::Helping)) == "help", "help");
    check(std::string(engageKeptLabel(EngageKept::Scripted)) == "mission", "mission");
    check(std::string(engageKeptLabel(EngageKept::Company)) == "company", "company");
    check(std::string(engageKeptLabel(EngageKept::Farm)) == "farm", "farm");
    check(std::string(engageKeptLabel(EngageKept::Weak)) == "even or easier", "even or easier");
    check(std::string(engageKeptLabel(EngageKept::Road)) == "lvl18", "lvl18");
    check(std::string(engageKeptLabel(EngageKept::Refused)).empty(), "a refused fight has no kept label");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
