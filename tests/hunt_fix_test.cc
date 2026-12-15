// HUNTHELP_FIX: a mistyped NM name, initials, an ambiguous name, and an honest follow-camp reply.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/hunt_fix_test.cc -o /tmp/hunt_fix_test && /tmp/hunt_fix_test

#include "bot_harem_data.h"
#include "bot_hunthelp_fix.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        ++gPassed;
        return;
    }
    ++gFailed;
    std::cerr << "FAIL " << name << "\n";
}

auto realViews() -> std::vector<bots::HuntNmView>
{
    std::vector<bots::HuntNmView> views;
    views.reserve(bots::harem::kNms.size());
    for (const auto& nm : bots::harem::kNms)
    {
        views.push_back(bots::HuntNmView{ nm.name, nm.zone });
    }
    return views;
}

auto matchedName(const bots::HuntNmMatch& hit, const std::vector<bots::HuntNmView>& views) -> std::string
{
    if (hit.kind != bots::HuntNmKind::One || hit.index < 0 || static_cast<std::size_t>(hit.index) >= views.size())
    {
        return {};
    }
    return std::string(views[static_cast<std::size_t>(hit.index)].name);
}

} // namespace

int main()
{
    using namespace bots;

    const auto real = realViews();
    constexpr std::uint16_t kRonfaure = 100; // West Ronfaure, Jaggedy-Eared Jack
    constexpr std::uint16_t kJeuno    = 245;

    check(huntFixDistance("jaggedyearedjack", "jaggedyearredjack", 2) == 1, "one extra r is distance 1");
    check(huntFixFold("Jaggedy-Eared Jack") == "jaggedyearedjack", "hyphen, case and spaces fold away");
    check(huntFixFold("Orc's Head") == "orcshead", "an apostrophe folds away");
    check(huntFixCap(3) == 0 && huntFixCap(5) == 0, "a name of 5 letters or fewer is exact");
    check(huntFixCap(6) == 1 && huntFixCap(9) == 1, "a name of 6 to 9 letters allows one typo");
    check(huntFixCap(10) == 2 && huntFixCap(16) == 2, "a name of 10 or more letters allows two typos");

    check(matchedName(huntNmMatch("Jaggedy Earred Jack", kJeuno, real), real) == "Jaggedy-Eared Jack",
          "Jaggedy Earred Jack from Jeuno is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("jaggedy eared jack", kJeuno, real), real) == "Jaggedy-Eared Jack",
          "jaggedy eared jack is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("help with jaggedy-eared jack", kRonfaure, real), real) == "Jaggedy-Eared Jack",
          "the hyphenated name matches");
    check(matchedName(huntNmMatch("camp jej", kRonfaure, real), real) == "Jaggedy-Eared Jack", "camp jej in West Ronfaure is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("nm jej", kRonfaure, real), real) == "Jaggedy-Eared Jack", "an nm cue allows the three-letter initials");
    check(huntNmMatch("JEJ", kRonfaure, real).kind == HuntNmKind::None, "JEJ alone is too short for initials");
    check(huntNmMatch("help with jej", kRonfaure, real).kind == HuntNmKind::None, "jej without a camp or nm cue does not match");
    check(huntNmMatch("JEJ", kJeuno, real).kind == HuntNmKind::None, "JEJ outside the NM's zone does not match on initials");
    check(matchedName(huntNmMatch("King Behemoth", 127, real), real) == "King Behemoth", "King Behemoth is the longer name");
    check(matchedName(huntNmMatch("help with king behemoth", kJeuno, real), real) == "King Behemoth",
          "King Behemoth from another zone is still the longer name");
    check(matchedName(huntNmMatch("Behemoth", 127, real), real) == "Behemoth", "Behemoth alone is Behemoth");

    check(huntNmMatch("one", 213, real).kind == HuntNmKind::None && huntNmMatch("use", 213, real).kind == HuntNmKind::None, "one and use are not Ose");
    check(huntNmMatch("nuke", 111, real).kind == HuntNmKind::None, "nuke is not Nue");
    check(huntNmMatch("taxi", 212, real).kind == HuntNmKind::None, "taxi is not Taxim");
    check(huntNmMatch("ship", 167, real).kind == HuntNmKind::None && huntNmMatch("shit", 167, real).kind == HuntNmKind::None, "ship and shit are not Shii");
    check(huntNmMatch("unit", 153, real).kind == HuntNmKind::None, "unit is not Unut");
    check(huntNmMatch("mages", 167, real).kind == HuntNmKind::None && huntNmMatch("mines", 167, real).kind == HuntNmKind::None, "mages and mines are not Manes");
    check(huntNmMatch("bash", 120, real).kind == HuntNmKind::None, "bash is not Bashe");
    check(huntNmMatch("help me with this one", 213, real).kind == HuntNmKind::None, "this one is not an NM name");
    check(huntNmMatch("wts", 176, real).kind == HuntNmKind::None, "wts is not initials");
    check(huntNmMatch("loo", kRonfaure, real).kind == HuntNmKind::None && huntNmMatch("ser", 4, real).kind == HuntNmKind::None, "loo and ser are not initials");
    check(huntNmMatch("ttt", kRonfaure, real).kind == HuntNmKind::None && huntNmMatch("ccc", kRonfaure, real).kind == HuntNmKind::None, "ttt and ccc are not initials");

    check(huntNmMatch("help with rabbits", kRonfaure, real).kind == HuntNmKind::None, "rabbits is not an NM");
    check(huntNmMatch("help with the weather", kRonfaure, real).kind == HuntNmKind::None, "the weather is not an NM");
    check(huntNmMatch("beetle", kRonfaure, real).kind == HuntNmKind::None, "beetle alone is not Fungus Beetle");
    check(huntNmMatch("forest hare", kRonfaure, real).kind == HuntNmKind::None, "a placeholder is not the NM");
    check(matchedName(huntNmMatch("Fungus Beetle", kRonfaure, real), real) == "Fungus Beetle", "the other West Ronfaure NM still matches exactly");

    const HuntNmView pair[] = {
        { "Jaggedy-Eared Jack", 100 },
        { "Jaggedy-Eared Jock", 100 },
        { "Leaping Lizzy", 107 },
    };
    const auto both = huntNmMatch("Jaggedy Earred Jxck", 100, pair);
    check(both.kind == HuntNmKind::Ask, "two names at the same distance ask");
    check(both.ask.find("Jaggedy-Eared Jack") != std::string::npos && both.ask.find("Jaggedy-Eared Jock") != std::string::npos && both.ask.find('?') != std::string::npos,
          "the question names both");
    check(matchedName(huntNmMatch("Jaggedy Earred Jxck", 100, std::span<const HuntNmView>(pair, 1)), { pair[0] }) == "Jaggedy-Eared Jack",
          "one name in the owner's zone is taken");

    const HuntNmView split[] = {
        { "Jaggedy-Eared Jack", 100 },
        { "Jaggedy-Eared Jock", 200 },
    };
    check(matchedName(huntNmMatch("Jaggedy Earred Jxck", 100, split), { split[0], split[1] }) == "Jaggedy-Eared Jack",
          "the owner's zone wins a tie");
    check(matchedName(huntNmMatch("Jaggedy Earred Jxck", 200, split), { split[0], split[1] }) == "Jaggedy-Eared Jock",
          "the other zone wins when the owner is standing there");
    check(huntNmMatch("camp jej", 100, split).kind == HuntNmKind::One &&
              matchedName(huntNmMatch("camp jej", 100, split), { split[0], split[1] }) == "Jaggedy-Eared Jack",
          "initials stay in the owner's zone");

    const auto far = huntNmMatch("qqqqqqqqqqqqqqqq", 100, real);
    check(far.kind == HuntNmKind::None, "a long miss does not match");

    const auto pull = huntFollowPlan(HuntPullBlock::None, "Forest Hare");
    check(pull.place && pull.claim && pull.say.empty(), "a hare in range sets the camp and the puller");
    const auto none = huntFollowPlan(HuntPullBlock::Range, "Forest Hare");
    check(!none.place && !none.claim && none.say == "no Forest Hare in range", "no Forest Hare in range, and no camp claim");
    const auto con = huntFollowPlan(HuntPullBlock::Con, "Forest Hare");
    check(!con.place && !con.claim && con.say == "Forest Hare is outside the level window", "con outside the window is one honest line");
    const auto empty = huntFollowPlan(HuntPullBlock::Range, "");
    check(!empty.claim && empty.say == "nothing in range", "an unnamed camp with nothing close does not say camp set");
    check(huntFollowReach(40.0f) == 40.0f && huntFollowReach(200.0f) == kHuntFollowPull, "the leash does not outrun a normal pull");

    check(!followLeaderSkipsAway(false, true, false, true, true), "switch off does not skip a zoning member");
    check(!followLeaderSkipsAway(true, true, false, true, true), "a zoning member still holds with the fix on");
    check(followLeaderSkipsAway(true, true, true, true, true), "a follow-camp leader in another zone does not stall");
    check(!followLeaderSkipsAway(true, true, true, true, false), "another member in another zone still holds");
    check(zoningMemberIsAway(true, false) && !zoningMemberIsAway(false, false), "only the fix marks a null zone so the leader skip cannot drop it");
    check(!zoningMemberIsAway(true, true), "a member who has a zone is not the zoning hold");

    check(followCampEndsOnNewPuller(true, 1, 2), "Kost pull ends the helper's follow camp");
    check(!followCampEndsOnNewPuller(true, 1, 1), "naming the helper again keeps the follow camp");
    check(!followCampEndsOnNewPuller(false, 1, 2), "a normal camp is not a follow hand-off");
    struct Row
    {
        std::uint32_t puller{};
        bool          followCamp{};
        float         followReach{};
    };
    std::vector<Row> camps;
    camps.push_back(Row{ 1, true, 40.0f });
    if (followCampEndsOnNewPuller(camps.front().followCamp, camps.front().puller, 2))
    {
        camps.clear();
        camps.push_back(Row{ 2, false, 0.0f });
    }
    std::erase_if(camps, [](const Row& row) { return row.followCamp && row.puller == 1; });
    check(std::ranges::none_of(camps, [](const Row& row) { return row.followCamp; }),
          "after Kost pull and the helper ending, no follow camp remains");

    const bool ownBots = orderAddressesFollowHelper(false, false);
    check(!absentHelperHoldsOrder(false, ownBots), "follow me to the player's own bots passes through while the helper is zoning");
    check(absentHelperHoldsOrder(false, orderAddressesFollowHelper(true, false)), "an order to the only bot still waits while they zone");
    check(absentHelperHoldsOrder(false, orderAddressesFollowHelper(false, true)), "an order that names the zoning helper waits");
    check(!absentHelperHoldsOrder(true, true), "a helper who is here is not the zoning hold");

    check(!followNmTakesHeard(false) && followNmTakesHeard(true), "which-nm keeps the line; a switch takes it");
    check(followOrderBreaksCamp(true) && !followOrderBreaksCamp(false), "follow breaks the camp only in the player's party");
    check(stopPullClaimsStopped(true) && !stopPullClaimsStopped(false), "stopped pulling only when the helper was the puller");
    check(followPlayerAway(false, false, 0.0f, 20.0f), "a missing player holds the follow pull");
    check(followPlayerAway(true, false, 0.0f, 20.0f), "a player in another zone holds the follow pull");
    check(followPlayerAway(true, true, 21.0f, 20.0f) && !followPlayerAway(true, true, 20.0f, 20.0f), "drift is the player against the camp");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
