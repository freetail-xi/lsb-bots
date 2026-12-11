// stateOf's order, and the two reason lines classify() does not build in idle_party_test.cc.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/idle_edges_test.cc -o /tmp/idle_edges_test && /tmp/idle_edges_test

#include "bot_idle_party.h"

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
    using namespace bots::idleparty;

    check(startsWith("toofew:2", "toofew:") && startsWith("away", "away") && !startsWith("away", "away:"), "a prefix, the whole string, and a longer prefix");
    check(!startsWith("", "away") && startsWith("away", ""), "empty text has no prefix; an empty prefix matches");

    // A camp wins over a heading and a recruit. A heading wins over a recruit. Otherwise there is no camp.
    {
        Facts camp;
        camp.hasCamp   = true;
        camp.gathering = false;
        camp.heading   = true;
        camp.recruiting = true;
        check(stateOf(camp) == State::AtCamp, "at a camp, even while the flags for the road and the recruit are set");
        camp.gathering = true;
        check(stateOf(camp) == State::Gathering, "gathering wins over at camp");
        Facts road;
        road.heading    = true;
        road.recruiting = true;
        check(stateOf(road) == State::Heading, "on the road, a recruit flag does not make it forming");
        Facts form;
        form.recruiting = true;
        check(stateOf(form) == State::Forming, "recruiting, no camp and not on the road");
        check(stateOf(Facts{}) == State::NoCamp, "no flags: no camp");
    }

    {
        Facts facts;
        facts.away     = "Fatah";
        facts.awayZone = 0;
        const auto zoning = awayReason(facts);
        check(zoning.reason == "waiting for Fatah to arrive (zoning)" && zoning.category == "waiting for a member", "zone 0 is zoning");
        facts.awayZone = 241;
        check(awayReason(facts).reason == "waiting for Fatah to arrive (zone 241)", "a zone is named by its number");
        facts.away.clear();
        check(awayReason(facts).reason == "waiting for  to arrive (zone 241)", "an empty name is still the away line");
    }

    {
        Facts facts;
        facts.capTop = -1;
        const auto none = nothingReason(facts);
        check(none.reason == "nothing pullable (no cap level)" && none.category == "nothing pullable", "no cap level");
        facts.capTop   = 0;
        facts.shortCap = true;
        facts.compCap  = true;
        facts.linkCap  = true;
        check(nothingReason(facts).reason == "nothing pullable (cap lv0, short/comp/link)", "level 0 and every cap");
        facts.capTop   = 12;
        facts.linkCap  = false;
        facts.compCap  = false;
        check(nothingReason(facts).reason == "nothing pullable (cap lv12, short)", "short alone");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
