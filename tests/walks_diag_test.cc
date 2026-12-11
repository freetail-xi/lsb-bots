// The three walk/camp log decisions (JOB_WALKS). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/walks_diag_test.cc -o /tmp/walks_diag_test && /tmp/walks_diag_test

#include "bot_camp_reach.h"
#include "bot_idle_party.h"
#include "bot_party_local.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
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
    using bots::partylocal::landingDetour;
    // 41.5.31 Lynara: a party trip, door refused, the refused door goes to La Theine (102), the hop is Valkurm (103) -> Konschtat (108).
    check(landingDetour(true, true, true, 102, 108, 103), "detour: Valkurm -> Konschtat with the La Theine door refused");
    check(!landingDetour(true, true, true, 102, 102, 103), "detour: the hop is the refused door's own zone: not a detour");
    check(!landingDetour(true, true, false, 102, 108, 103), "detour: door open: not a detour");
    check(!landingDetour(false, true, true, 102, 108, 103), "detour: PARTY_LOCAL_FIRST off: the line is not said");
    check(!landingDetour(true, false, true, 102, 108, 103), "detour: not a party trip");
    check(!landingDetour(true, true, true, 0, 108, 103), "detour: no refused door recorded");
    check(!landingDetour(true, true, true, 102, 0, 103), "detour: first hop is not a zone line");
    check(!landingDetour(true, true, true, 100, 101, 104), "detour: a road outside Valkurm and Konschtat is not logged");
    // Selbina (248) -> Valkurm (103) -> La Theine (102). The arrival door is Selbina. Ordinary onward walk.
    check(!landingDetour(true, true, true, 248, 102, 103), "detour: Selbina -> Valkurm -> La Theine gets no clause");
    // West Ronfaure (100) -> La Theine (102) -> Valkurm (103). Entering Valkurm is not the detour pair.
    check(!landingDetour(true, true, true, 100, 103, 102), "detour: La Theine -> Valkurm gets no clause");
    check(!landingDetour(true, true, true, 103, 106, 108), "detour: leaving Konschtat for North Gustaberg is not the Valkurm pair");
    // The reverse pair. The planner never installs it (z304 is dead); the predicate still names it.
    check(landingDetour(true, true, true, 106, 103, 108), "detour: Konschtat -> Valkurm with another door refused");

    using bots::partylocal::valkurmDeadSkip;
    check(valkurmDeadSkip(108, 103), "dead: Konschtat -> Valkurm is the dropped line");
    check(!valkurmDeadSkip(103, 108), "dead: Valkurm -> Konschtat is a real road");
    using bots::partylocal::valkurmDeadClause;
    check(valkurmDeadClause("Konschtat Highlands", "Ghelsba Outpost") == ", Valkurm line dead (from Konschtat Highlands to Ghelsba Outpost)",
          "dead: the clause names the walk's from and to");

    using bots::partylocal::detourRole;
    check(detourRole(true, "Amise") == "leader", "role: the leader");
    check(detourRole(false, "Amise") == "member Amise", "role: a member names the leader");
    check(detourRole(false, "") == "member", "role: a member with no loaded leader name");

    using bots::idleparty::campField;
    check(campField(true, 140, true, 140, 140) == "140", "camp field: a pull prints its zone");
    check(campField(false, 0, true, 140, 103) == "heading to 140, from 103", "camp field: heading, still in another zone");
    check(campField(false, 0, true, 140, 140) == "heading to 140, in it", "camp field: heading, already in the camp zone");
    check(campField(false, 0, true, 140, 103).find("none") == std::string::npos, "camp field: a heading line does not say none");
    check(campField(false, 0, true, 0, 103) == "heading", "camp field: heading with no stored zone");
    check(campField(false, 0, false, 0, 103) == "none", "camp field: no pull and not heading");
    check(campField(false, 0, false, 140, 140) == "none", "camp field: a stored zone without the heading flag stays none");

    using bots::campreach::beyondCrowdClause;
    check(beyondCrowdClause(0, 0) == "0 camping, 0 already walking there", "crowd: empty zone");
    check(beyondCrowdClause(4, 11) == "4 camping, 11 already walking there", "crowd: camping and walking are both said");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
