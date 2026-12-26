// HUNTHELP_FIX: a mistyped NM name, initials, an ambiguous name, and an honest follow-camp reply.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/hunt_fix_test.cc -o /tmp/hunt_fix_test && /tmp/hunt_fix_test

#include "bot_harem_data.h"
#include "bot_hunthelp_fix.h"
#include "bot_order_help.h"
#include "bot_solo_pick.h"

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
    check(matchedName(huntNmMatch("help with jej", kRonfaure, real), real) == "Jaggedy-Eared Jack", "help is a hunt cue, so help with jej is Jaggedy-Eared Jack");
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

    constexpr std::uint16_t kDangruf = 191;
    bool                    aliasesLive = true;
    for (const auto& alias : kHuntAliases)
    {
        const auto named = std::ranges::any_of(real, [&](const HuntNmView& nm) { return nm.name == alias.name; });
        if (!named)
        {
            aliasesLive = false;
            std::cerr << "FAIL alias " << alias.alias << " -> " << alias.name << "\n";
        }
        const auto line = std::string("hunt ") + std::string(alias.alias);
        if (matchedName(huntNmMatch(line, kJeuno, real), real) != alias.name)
        {
            aliasesLive = false;
            std::cerr << "FAIL hunt " << alias.alias << " from Jeuno\n";
        }
    }
    check(aliasesLive, "every alias names a real NM and resolves from Jeuno on a hunt cue");
    check(matchedName(huntNmMatch("can anyone help me hunt JEJ", kJeuno, real), real) == "Jaggedy-Eared Jack", "hunt JEJ from Jeuno is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("can anyone help me hunt JEJ", kRonfaure, real), real) == "Jaggedy-Eared Jack", "hunt JEJ from West Ronfaure is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("can anyone help me hunt JEJ", kDangruf, real), real) == "Jaggedy-Eared Jack", "hunt JEJ from Dangruf Wadi is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("help JEJ? ??", kJeuno, real), real) == "Jaggedy-Eared Jack", "JEJ? ?? with a help line is Jaggedy-Eared Jack");
    // The owner's linkshell line of Dec 15 08:15, typed in West Ronfaure and answered by a Sage two zones away.
    check(matchedName(huntNmMatch("Can someone help me hunt JeJ?", kRonfaure, real), real) == "Jaggedy-Eared Jack", "the owner's JeJ line from West Ronfaure is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("can someone help me hunt jej?", kRonfaure, real), real) == "Jaggedy-Eared Jack", "the folded JeJ line from West Ronfaure is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("can someone help me hunt jej?", kJeuno, real), real) == "Jaggedy-Eared Jack", "the folded JeJ line from another zone is Jaggedy-Eared Jack");
    check(huntBareAlias("JEJ? ??") == "Jaggedy-Eared Jack", "a bare JEJ follow-up is the alias");
    check(huntNmMatch("JEJ? ??", kJeuno, real).kind == HuntNmKind::None, "JEJ? ?? with no hunt cue is not a match on its own");
    check(huntNmMatch("wts jej", kRonfaure, real).kind == HuntNmKind::None, "wts jej has no hunt cue");
    check(huntNmMatch("help me kill it", kRonfaure, real).kind == HuntNmKind::None, "help me kill it names no NM");
    check(matchedName(huntNmMatch("Anyone want to help me camp Jaggedy Earred Jack?", kJeuno, real), real) == "Jaggedy-Eared Jack",
          "Jaggedy Earred Jack with a camp ask is Jaggedy-Eared Jack");
    check(huntNmMatch("kb", 127, real).kind == HuntNmKind::None && huntNmMatch("ve", 103, real).kind == HuntNmKind::None, "two-letter aliases need a hunt cue");
    check(matchedName(huntNmMatch("hunt kb", kJeuno, real), real) == "King Behemoth", "hunt kb is King Behemoth");
    check(matchedName(huntNmMatch("pop ve", kJeuno, real), real) == "Valkurm Emperor", "pop ve is Valkurm Emperor");
    check(huntNmMatch("can anyone help me? i've no idea where to go", kJeuno, real).kind == HuntNmKind::None, "i've is not the Valkurm Emperor");
    check(huntNmMatch("we've got to camp here a bit", kRonfaure, real).kind == HuntNmKind::None, "we've is not the Valkurm Emperor");
    check(huntNmMatch("i've got to kill some crabs first", kRonfaure, real).kind == HuntNmKind::None, "i've plus kill is not an NM");
    check(huntNmMatch("help adam with his ah stuff", kJeuno, real).kind == HuntNmKind::None, "help adam with his ah stuff is not Adamantoise");
    check(huntNmMatch("ran out of kb", 127, real).kind == HuntNmKind::None, "ran out of kb has no hunt cue");
    check(huntNmMatch("help with ran out of kb", 127, real).kind == HuntNmKind::None, "the synthetic help with prefix is not a cue for kb");
    check(huntNmMatch("help me with bts", kRonfaure, real).kind == HuntNmKind::None, "help me with bts names no NM");
    check(matchedName(huntNmMatch("help me hunt JEJ", kJeuno, real), real) == "Jaggedy-Eared Jack", "help me hunt JEJ is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("anyone want to help me camp kb?", kJeuno, real), real) == "King Behemoth", "help me camp kb is King Behemoth");
    check(matchedName(huntNmMatch("Can someone please help me slay Jaggedy Earred Jack", kJeuno, real), real) == "Jaggedy-Eared Jack",
          "slay plus the full name is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("lfm to help hunt JeJ", kJeuno, real), real) == "Jaggedy-Eared Jack", "lfm to help hunt JeJ is Jaggedy-Eared Jack");

    const auto switched = huntRetargetAnswer(true, false, true, "Jaggedy-Eared Jack", HuntTravel::OnMyWay);
    check(switched.kind == HuntRetargetKind::Switch && switched.line == "ok, Jaggedy-Eared Jack then", "a follow row plus an NM switches");
    const auto same = huntRetargetAnswer(false, true, true, "Jaggedy-Eared Jack", HuntTravel::InviteSent);
    check(same.kind == HuntRetargetKind::Status && same.line == "invite sent", "the same NM answers with the state");
    check(huntRetargetAnswer(false, false, false, "", HuntTravel::OnMyWay).kind == HuntRetargetKind::Silence, "no match stays quiet");

    check(huntOfferLine("Jaggedy-Eared Jack", true, false, false, false).find("inviting you") != std::string::npos, "an invite that will go says inviting you");
    const auto partyLine = huntOfferLine("Jaggedy-Eared Jack", false, true, false, false);
    check(partyLine.find("you're in a party") != std::string::npos && partyLine.find("inviting you") == std::string::npos,
          "a player who is already in a party is told to invite or leave it");
    const auto laterLine = huntOfferLine("Jaggedy-Eared Jack", false, false, false, false);
    check(laterLine.find("invite coming in a moment") != std::string::npos && laterLine.find("inviting you") == std::string::npos,
          "a held invite says it is coming, and does not say inviting you");
    const auto refusedLine = huntOfferLine("Jaggedy-Eared Jack", false, false, true, false);
    check(refusedLine.find("you refused invites") != std::string::npos && refusedLine.find("invite coming") == std::string::npos,
          "a solo player who refused invites hears that");
    const auto withLine = huntOfferLine("Jaggedy-Eared Jack", false, false, false, true);
    check(withLine.find("you're with me") != std::string::npos && withLine.find("you're in a party") == std::string::npos &&
              withLine.find("invite coming") == std::string::npos,
          "a sage already in the party does not tell them to leave it");
    check(!huntAskerInOtherParty(true, true) && huntAskerInOtherParty(true, false) && !huntAskerInOtherParty(false, false),
          "inParty is a party this helper is not already in");
    check(huntTooLowLine(18).find("only level 18") != std::string::npos && huntTooLowLine(18).find("too low") != std::string::npos,
          "a sage below the NM says so");
    check(!huntSteerFree(true, false, false, false) && !huntSteerFree(false, true, false, false) && !huntSteerFree(false, false, true, false) &&
              !huntSteerFree(false, false, false, true) && huntSteerFree(false, false, false, false),
          "sageFree refuses filler, subhelp, a taken helper, and an open subhelp window");

    check(helperTakesInvite(true, false, false) && helperTakesInvite(false, true, false) && !helperTakesInvite(false, false, true),
          "the helped player and a co-helper are accepted; another bot is not");
    check(helperTakesInvite(false, false, false), "another real player is not a bot invite");

    check(huntGraceStep(1, 600, false, false, false, false) == HuntGrace::Keep, "zoning for 1s keeps the row");
    check(huntGraceStep(601, 600, false, false, false, false) == HuntGrace::PlayerGone, "10 min + 1s ends as player gone");
    check(huntGraceStep(1, 600, true, false, false, false) == HuntGrace::Logout, "a deleted session ends as logout");
    check(huntGraceStep(0, 600, false, true, false, true) == HuntGrace::LeftParty, "back, and not in the party, ends as left the party");
    check(huntGraceStep(601, 600, false, true, true, true) == HuntGrace::Keep, "a player who reappears in any zone keeps the help");

    const auto campJej = huntPartyLine("are you going to help me camp JeJ?", kRonfaure, real, true);
    check(campJej.kind == HuntPartyKind::Nm && campJej.name == "Jaggedy-Eared Jack", "help me camp JeJ in West Ronfaure is taken as Jaggedy-Eared Jack");
    const auto huntJej = huntPartyLine("can you help me hunt JeJ", kRonfaure, real, true);
    check(huntJej.kind == HuntPartyKind::Nm && huntJej.name == "Jaggedy-Eared Jack", "help me hunt JeJ in West Ronfaure is taken as Jaggedy-Eared Jack");
    check(huntPartyLine("what's the plan?", kRonfaure, real, true).kind == HuntPartyKind::Status, "what's the plan is a status answer while the row is live");
    check(huntPartyLine("are you coming?", kRonfaure, real, true).kind == HuntPartyKind::Status, "are you coming is a status answer while the row is live");
    check(huntPartyLine("pull", kRonfaure, real, true).kind == HuntPartyKind::Pass, "an ordinary pull order still reaches planOrder");
    check(huntPartyLine("pull the pelican", kRonfaure, real, true).kind == HuntPartyKind::Pass, "pull the pelican stays with the party brain");
    check(huntPartyLine("kill it, I've got hate", kRonfaure, real, true).kind == HuntPartyKind::Pass, "kill it, I've got hate stays with the party brain");
    check(huntPartyLine("camp here", kRonfaure, real, true).kind == HuntPartyKind::Pass, "camp here names no NM and stays with the party brain");
    check(huntPartyLine("are you coming here?", kRonfaure, real, true).kind == HuntPartyKind::Status, "are you coming here is still a status answer");
    check(huntComingFollow("are you coming here?") && !huntComingFollow("what's the plan?"), "coming here still follows; the plan question does not");
    check(huntPartyLine("what's the plan?", kRonfaure, real, false).kind == HuntPartyKind::Pass, "what's the plan with no row is not taken");
    check(huntPartyLine("Jaggedy Earred Jxck", 100, pair, true).kind == HuntPartyKind::Pass, "a bare ambiguous name with no hunt intent stays with the party brain");
    const auto ambiguous = huntPartyLine("camp Jaggedy Earred Jxck", 100, pair, true);
    check(ambiguous.kind == HuntPartyKind::Ask && !ambiguous.ask.empty(), "an ambiguous party name with a camp cue asks which NM");
    check(huntPlanLine("Valkurm Dunes", "Jaggedy-Eared Jack", "West Ronfaure", false, false) == "heading to you in Valkurm Dunes, then Jaggedy-Eared Jack in West Ronfaure",
          "the plan line names both zones");
    check(huntPlanLine("West Ronfaure", "Jaggedy-Eared Jack", "West Ronfaure", false, true).find("heading to you") == std::string::npos,
          "the plan line does not say heading to you when already next to them");

    const auto followSay = huntHelpingLine(HuntSay{ "Alder", "", "the linkshell", "", "", HuntSayState::Follow });
    const auto nmSay     = huntHelpingLine(HuntSay{ "Alder", "Jaggedy-Eared Jack", "the linkshell", "West Ronfaure", "", HuntSayState::Heading });
    const auto waitSay   = huntHelpingLine(HuntSay{ "Alder", "Jaggedy-Eared Jack", "the linkshell", "", "", HuntSayState::Waiting });
    const auto campSay   = huntHelpingLine(HuntSay{ "Alder", "Jaggedy-Eared Jack", "the linkshell", "West Ronfaure", "", HuntSayState::Camping });
    const auto recentSay = huntHelpingLine(HuntSay{ "Alder", "Jaggedy-Eared Jack", "the linkshell", "", "player gone", HuntSayState::Recent });
    check(followSay.find("whatever they are doing") != std::string::npos, "a follow row tells the model to ask what");
    check(nmSay.find("heading to West Ronfaure") != std::string::npos && nmSay.find("Jaggedy-Eared Jack") != std::string::npos, "an NM row says where it is heading");
    check(waitSay.find("waiting for Alder to zone in") != std::string::npos, "a zoning row says it is waiting");
    check(campSay.find("camping Jaggedy-Eared Jack") != std::string::npos, "a camped row names the NM");
    check(recentSay.find("You helped Alder with Jaggedy-Eared Jack") != std::string::npos && recentSay.find("player gone") != std::string::npos,
          "a closed row keeps one recent line");
    check(followSay.find(" with that") == std::string::npos && nmSay.find(" with that") == std::string::npos && waitSay.find(" with that") == std::string::npos &&
              campSay.find(" with that") == std::string::npos && recentSay.find(" with that") == std::string::npos,
          "a help line never says with that");
    check(huntWhyInvite("JEJ", "the linkshell") == "you asked for help with JEJ in the linkshell", "why did you invite me uses the words they typed");
    check(huntZeroJobSay(0, "You were just asked to pull, but you can't right now (not enough MP).").find("on it") == std::string::npos &&
              huntZeroJobSay(1, "anything").empty(),
          "zero jobs does not say on it; a real job keeps its confirm");
    check(huntInviteWhy(HuntInviteHold::ZoneLine) == "on a zone line" && huntInviteWhy(HuntInviteHold::FullParty) == "you are in a full party" &&
              huntInviteWhy(HuntInviteHold::Refused) == "you refused invites" &&
              huntInviteWhy(HuntInviteHold::InParty).find("you're in a party") != std::string::npos,
          "an invite that never went out names the reason, including a party that is not full");
    check(huntLeftParty(true, false, true, -1, false) == false && huntLeftParty(true, false, false, 1, false) == false &&
              huntLeftParty(true, false, false, 10, false) && huntLeftParty(true, false, false, -1, false) && !huntLeftParty(true, false, false, -1, true),
          "zoning, the first 10s after a reappear, and the helper's party reload do not end as left the party");
    check(huntMarkBackAt(true, false) && huntMarkBackAt(false, true) && !huntMarkBackAt(false, false),
          "backAt is stamped when the player is seen zoning and when they reappear");
    check(huntGraceMinutes(0) == 0 && huntGraceMinutes(10) == 10 && huntGraceMinutes(60) == 60 && huntGraceMinutes(10000) == 60,
          "the zone grace is clamped to an hour");
    check(!huntRetargetFits(18, 70) && huntRetargetFits(75, 70) && huntRetargetFits(18, 0), "a retarget above the group stays put");
    const auto promised = huntSafeChat("jej camps are tough. i'll help you, but no extra favours.", false);
    check(promised.find("tough") != std::string::npos && promised.find("help") == std::string::npos, "a free-chat promise is dropped and the rest is kept");
    check(huntSafeChat("i'll help you", false).empty() && huntSafeChat("on my way", false).empty() && huntSafeChat("inviting you", false).empty() &&
              huntSafeChat("see you there", false).empty(),
          "a line that only promises help is dropped");
    check(huntSafeChat("i'll help you", true).find("help") != std::string::npos, "a live help row may say it will help");
    check(huntInviteAsk("invite my ass to party if you're going to help me hunt") && !huntInviteAsk("why did you invite me"),
          "an invite-me request is not the why-did-you-invite question");

    check(huntNmMatch("colin needs help with his ah stuff", kJeuno, real).kind == HuntNmKind::None, "colin needs help with his ah stuff is not an NM");
    check(huntNmMatch("help with colin needs help with his ah stuff", kJeuno, real).kind == HuntNmKind::None,
          "the synthetic help with prefix does not make colin Cargo Crab Colin");
    check(huntNmMatch("can you help me? i'm with adam", kJeuno, real).kind == HuntNmKind::None, "i'm with adam is not Adamantoise");
    check(huntNmMatch("help with can you help me? i'm with adam", kJeuno, real).kind == HuntNmKind::None,
          "the synthetic prefix does not make i'm with adam Adamantoise");
    check(matchedName(huntNmMatch("help with adam", kJeuno, real), real) == "Adamantoise", "help with adam is still Adamantoise");
    check(matchedName(huntNmMatch("defeat aspi", kJeuno, real), real) == "Aspidochelone", "defeat aspi is Aspidochelone");
    check(matchedName(huntNmMatch("beat aspi", kJeuno, real), real) == "Aspidochelone", "beat aspi is Aspidochelone");
    check(matchedName(huntNmMatch("farming aspi", kJeuno, real), real) == "Aspidochelone", "farming aspi is Aspidochelone");
    check(matchedName(huntNmMatch("take down aspi", kJeuno, real), real) == "Aspidochelone", "take down aspi is Aspidochelone");

    check(huntBareFollowName("jej", kRonfaure, real) == "Jaggedy-Eared Jack", "a bare alias is a which-NM reply");
    check(huntBareFollowName("Jaggedy-Eared Jack", kRonfaure, real) == "Jaggedy-Eared Jack", "a bare full name is a which-NM reply");
    check(huntBareFollowName("the jaggedy eared jack", kRonfaure, real) == "Jaggedy-Eared Jack", "a bare full name may carry the");
    check(huntBareFollowName("camp jej", kRonfaure, real).empty() && huntBareFollowName("pull the pelican", kRonfaure, real).empty(),
          "a hunt sentence is not a bare which-NM reply");
    check(huntWhichOpen(0) && huntWhichOpen(119) && !huntWhichOpen(120) && !huntWhichOpen(-1), "which NM stays open for two minutes");

    check(huntNeedsNm("lfg whm 15") && huntNeedsNm("lfm dunes") && huntNeedsNm("looking for a crafter") && huntNeedsNm("trying to kill time") &&
              huntNeedsNm("beat the clock"),
          "lfm, lfg, looking for, kill and beat need an NM");
    check(!huntNeedsNm("need help") && !huntNeedsNm("help me with the quest"), "a plain help line is not one of those");
    check(!huntLooseFollow(true, false) && huntLooseFollow(true, true) && huntLooseFollow(false, false),
          "a loose line with no NM does not open a follow row");
    check(huntNmMatch("lfg whm 15", kJeuno, real).kind == HuntNmKind::None && huntNmMatch("trying to kill time", kRonfaure, real).kind == HuntNmKind::None &&
              huntNmMatch("looking for tele holla", kJeuno, real).kind == HuntNmKind::None,
          "generic lfm lines name no NM");
    check(huntChatRetargets(true, true) && !huntChatRetargets(false, true) && !huntChatRetargets(true, false),
          "a live row that names an NM is a retarget");

    check(huntModelChat(true, "inviting you", false) == "inviting you" && huntModelChat(true, "on my way", false) == "on my way",
          "a canned tell or callout is not filtered");
    check(huntModelChat(false, "inviting you", false).empty() && huntModelChat(false, "on my way", false).empty(),
          "the same words from the model are dropped");

    check(huntInviteReply(false, true, false, false, false).empty(), "invite me with no helper yet falls through");
    check(huntInviteReply(true, false, true, false, false) == "you're with me", "already grouped with the lead is not you're in a party");
    check(std::string(huntInviteReply(true, true, false, false, false)).find("you're in a party") != std::string::npos,
          "a different party still hears the party line");
    check(huntInviteReply(true, false, false, true, false) == "you refused invites" && huntInviteReply(true, false, false, false, true) == "on a zone line" &&
              huntInviteReply(true, false, false, false, false) == "inviting you",
          "a live row invites, or says why it cannot");
    check(huntShoutKey("Alder", "lfm to help hunt JeJ") == "h|Alder|lfm to help hunt JeJ", "a handled shout key is h|speaker|text");

    // HUNTHELP polish (AGY_FIXCHECK2 items 3 to 9).

    // 3. The zone-reload grace is a wait. No leaveParty, no second invite, no "with another player".
    check(huntRegroupWait(true, true, false, false), "joined, out of the party list, inside the grace: the helper waits");
    check(!huntRegroupWait(false, true, false, false), "switch off never waits");
    check(!huntRegroupWait(true, true, true, false) && !huntRegroupWait(true, false, false, false) && !huntRegroupWait(true, true, false, true),
          "together, never joined, or really left is not the wait");
    const bool zoningLeft = huntLeftParty(true, false, true, 0, false);
    check(!zoningLeft && huntRegroupWait(true, true, false, zoningLeft), "two helpers, the player zones: both wait and keep the party");
    const bool reloadLeft = huntLeftParty(true, false, false, 3, false);
    check(!reloadLeft && huntRegroupWait(true, true, false, reloadLeft), "3s after they are seen again the list is still loading: wait");
    const bool gapLeft = huntLeftParty(true, false, false, -1, true);
    check(!gapLeft && huntRegroupWait(true, true, false, gapLeft), "the helper's own party reload is the same wait");
    const bool goneLeft = huntLeftParty(true, false, false, 10, false);
    check(goneLeft && !huntRegroupWait(true, true, false, goneLeft), "10s after they are back and still out of the party is a real leave");

    // 5. The synthetic "help with" prefix names a strict alias only when the alias is the whole line.
    check(huntNmMatch("help with colin can anyone help me with that", kJeuno, real).kind == HuntNmKind::None,
          "colin, can anyone help me with that? is not Cargo Crab Colin");
    check(huntNmMatch("colin, can anyone help me with that?", kJeuno, real).kind == HuntNmKind::None, "the same line without the prefix is not an NM either");
    check(huntNmMatch("help with adam need help please", kJeuno, real).kind == HuntNmKind::None, "adam, need help please is not Adamantoise");
    check(huntNmMatch("help with lizzy can you help me", kJeuno, real).kind == HuntNmKind::None, "lizzy, can you help me is not Leaping Lizzy");
    check(matchedName(huntNmMatch("help with adam please", kJeuno, real), real) == "Adamantoise", "a bare alias may still carry please");
    check(matchedName(huntNmMatch("help with colin can anyone help me camp that", kJeuno, real), real) == "Cargo Crab Colin",
          "a real hunt cue in the player's words still names the alias");
    check(huntBareTail("please") && huntBareTail("the") && !huntBareTail("help") && !huntBareTail("can") && !huntBareTail("anyone") && !huntBareTail("need"),
          "request words are not part of a bare name");

    // 6. A model-named NM for a player who already has a row is a retarget, with the level check.
    check(huntChatRetargets(true, true), "a live row plus the model's NM name is a retarget");
    check(!huntChatRetargets(false, true), "no row, or the switch off, still starts help from the model's name");
    check(!huntRetargetFits(18, 85) && huntRetargetAnswer(false, false, true, "Aspidochelone", HuntTravel::OnMyWay).kind == HuntRetargetKind::Switch,
          "the switch the model asks for is refused by level before it happens");

    // 7. A bare party answer to "which NM?" passes noteHuntChat's party gate.
    check(!orderHelpRequest("eastern shadow", true) && huntBareFollowName("eastern shadow", kJeuno, real) == "Eastern Shadow",
          "Eastern Shadow is a bare name, and not a help phrase");
    check(huntPartyGate(true, false, true, true), "a bare name that answers an open which NM passes the party gate");
    check(!huntPartyGate(true, false, false, true), "the same name with no question open stays with planOrder");
    check(!huntPartyGate(true, false, true, false), "an ordinary party line while a question is open stays with planOrder");
    check(huntPartyGate(true, true, false, false), "a party help request passes as before");
    check(!huntPartyGate(true, false, false, false), "party help me stays the attack");
    check(huntPartyGate(false, false, false, false), "say, shout and tell are not gated");

    // 8. A bare full name retargets only while "which NM?" is open.
    check(huntBareFollowName("Serket", kRonfaure, real) == "Serket" && huntBareAlias("Serket").empty(), "Serket alone is a bare full name, not an alias");
    check(!huntBareTakes(true, false, false), "Serket on a live row with no question open is left for the party brain");
    check(huntBareTakes(true, true, false) && huntBareTakes(false, true, false), "an open which NM takes a bare full name, row or no row");
    check(huntBareTakes(true, false, true), "a bare alias still switches a live row");
    check(!huntBareTakes(false, false, true) && !huntBareTakes(false, false, false), "no row and no question takes nothing");

    // 9. slay / defeat / take down need an NM, like kill and beat.
    check(huntNeedsNm("we need to defeat the timer") && huntNeedsNm("take down that wall") && huntNeedsNm("slay them all"),
          "slay, defeat and take down need an NM");
    check(huntNmMatch("we need to defeat the timer", kJeuno, real).kind == HuntNmKind::None &&
              !huntLooseFollow(huntNeedsNm("we need to defeat the timer"), false),
          "we need to defeat the timer opens no follow row");
    check(huntNmMatch("take down that wall", kJeuno, real).kind == HuntNmKind::None && !huntLooseFollow(huntNeedsNm("take down that wall"), false),
          "take down that wall opens no follow row");
    const bool slayJack = huntNmMatch("Can someone please help me slay Jaggedy Earred Jack", kJeuno, real).kind == HuntNmKind::One;
    check(slayJack && huntLooseFollow(huntNeedsNm("Can someone please help me slay Jaggedy Earred Jack"), slayJack), "slay plus a real NM still starts help");
    check(!huntNeedsNm("stake down the tent") && !huntNeedsNm("my mistake down there") && !huntNeedsNm("defeated already"),
          "take down and defeat are whole words");

    // 10. "this NM here" counts as named. A place does too. The timer and the wall still do not.
    check(huntWantsHere("can anyone help me defeat this NM here?"), "defeat this NM here counts as named");
    check(huntWantsHere("help me slay this NM here"), "slay this NM here counts as named");
    check(huntWantsHere("help me take down this NM here"), "take down this NM here counts as named");
    check(huntWantsHere("looking for help with this NM here"), "looking for help with this NM here counts as named");
    check(huntWantsHere("help me slay this one here"), "this one here counts as named");
    check(huntWantsHere("can someone help me kill this") && huntWantsHere("farm this please"), "kill this and farm this count");
    check(!huntWantsHere("we need to defeat the timer") && !huntWantsHere("take down that wall"), "the timer and the wall are not an NM here");
    check(!huntWantsHere("help with this quest"), "this quest is not an NM here");
    check(huntLooseFollow(true, huntWantsHere("help me slay this NM here")), "slay this NM here is not blocked");
    check(!huntLooseFollow(true, huntWantsHere("we need to defeat the timer")), "we need to defeat the timer still does not");
    check(!huntLooseFollow(true, huntWantsHere("take down that wall")), "take down that wall still does not");

    const std::string_view zones[] = { "west ronfaure", "east ronfaure", "qufim island" };
    check(huntDescribedAsk("help me slay the rabbit NM in Ronfaure", zones), "rabbit NM in Ronfaure names a target");
    check(huntNamesPlace("help me slay the rabbits in Ronfaure", zones), "ronfaure is a place word");
    check(huntDescribedAsk("help me slay the rabbits in Ronfaure", zones) &&
              huntLooseFollow(huntNeedsNm("help me slay the rabbits in Ronfaure"), huntDescribedAsk("help me slay the rabbits in Ronfaure", zones)),
          "a place still reaches the model");
    check(!huntDescribedAsk("we need to defeat the timer", zones) && !huntDescribedAsk("take down that wall", zones),
          "the timer and the wall have no target words");
    check(!huntNamesPlace("help me slay crabs in qufim", zones), "a place word shorter than 7 letters does not count");
    check(!huntLooseFollow(huntNeedsNm("we need to defeat the timer"), huntDescribedAsk("we need to defeat the timer", zones)),
          "we need to defeat the timer opens no model ask");

    // 11. The 20s break-up waits on a live hunt row. A co-helper in the lead's party counts as joined.
    // A brought slot clears only after 30s out of the party with no invite pending.
    check(huntHoldPlayerGone(true, true), "a live hunt row skips the 20s break-up");
    check(!huntHoldPlayerGone(true, false), "no hunt row still breaks up at 20s");
    check(!huntHoldPlayerGone(false, true), "switch off is the old break-up");
    check(huntCohelperJoined(true, false, false, true), "a co-helper in the lead's party counts as joined");
    check(!huntCohelperJoined(true, true, false, true), "the lead is not a co-helper");
    check(!huntCohelperJoined(true, false, true, true), "already with the player: the ordinary together path");
    check(!huntCohelperJoined(true, false, false, false), "not in the lead's party: do not pretend");
    check(!huntCohelperJoined(false, false, false, true), "switch off: the co-helper is not stamped");
    check(!huntBroughtRelease(true, false, 60), "still in the party: keep the brought slot");
    check(!huntBroughtRelease(false, true, 60), "invite still pending: keep the brought slot");
    check(!huntBroughtRelease(false, false, 29) && !huntBroughtRelease(false, false, -1), "under 30s, or no fill time: one re-invite bound");
    check(huntBroughtRelease(false, false, 30), "out of the party, no invite, 30s: the lead may invite again");

    // HUNTHELP5. The owner's two linkshell lines, the gerund asks, and the lines that must stay chat.
    check(huntExtraAsk("anyone up for helping me hunt JeJ?"), "up for helping me hunt is an ask");
    check(matchedName(huntNmMatch("anyone up for helping me hunt JeJ?", kJeuno, real), real) == "Jaggedy-Eared Jack",
          "anyone up for helping me hunt JeJ is Jaggedy-Eared Jack");
    check(matchedName(huntNmMatch("anyone up for helping me hunt JeJ?", kRonfaure, real), real) == "Jaggedy-Eared Jack",
          "the same JeJ line from West Ronfaure is Jaggedy-Eared Jack");
    check(huntExtraAsk("anyone able to help me with Jaggedy Earred Jack?"), "able to help is an ask");
    check(matchedName(huntNmMatch("anyone able to help me with Jaggedy Earred Jack?", kJeuno, real), real) == "Jaggedy-Eared Jack",
          "anyone able to help me with Jaggedy Earred Jack is Jaggedy-Eared Jack");
    check(!huntExtraAsk("up for helping") && !huntExtraAsk("able to help") && huntExtraAsk("can someone help") && huntExtraAsk("LF help") &&
              huntExtraAsk("anyone up for to help me kill JeJ") && huntExtraAsk("helping me hunt JeJ"),
          "a bare offer is not an ask; can someone help, LF help, and a real gerund are");
    check(!huntExtraAsk("thanks for helping") && !huntExtraAsk("i was helping my friend") && !huntExtraAsk("not able to help") &&
              !huntExtraAsk("anyone up for a party") && !huntExtraAsk("we need to defeat the timer") &&
              !huntExtraAsk("colin needs help with his ah stuff") && !huntExtraAsk("can you help me? i'm with adam"),
          "chit-chat and the old negatives are not asks");
    check(!huntExtraAsk("I'm up for helping anyone tonight") && !huntExtraAsk("I'm up for helping you hunt JeJ") &&
              !huntExtraAsk("I am able to help you hunt JeJ"),
          "an offer is not an ask, even when it names the NM");
    check(!huntExtraAsk("sorry, wasn't able to help") && !huntExtraAsk("I'm not up for helping you hunt JeJ") &&
              !huntExtraAsk("no one is able to help you hunt JeJ") && !huntExtraAsk("thanks for helping me with JeJ") &&
              !huntExtraAsk("thx for helping me hunt") && !huntExtraAsk("ty for helping me kill JeJ"),
          "a refusal or a thanks does not start the hunt");
    check(huntClassicAsk("sorry, wasn't able to help me kill JeJ") && huntLineDeclined("sorry, wasn't able to help me kill JeJ"),
          "a refusal can still contain help me kill");
    check(!huntClassicAsk("ty for helping me kill JeJ") && huntNeedsNm("ty for helping me kill JeJ") &&
              huntLineDeclined("ty for helping me kill JeJ"),
          "thanks plus kill is declined before the loose kill word");
    check(huntClassicAsk("can't someone help me hunt JeJ") && !huntLineDeclined("can't someone help me hunt JeJ"),
          "can't someone help is still an ask");
    check(!huntLineDeclined("i have no potions, can someone help me hunt JeJ") && huntLineDeclined("no one is able to help you hunt JeJ"),
          "no potions is not a refusal, and no one is");
    check(!huntLineDeclined("i wasn't sure, can someone help me hunt JeJ"), "wasn't sure is not a refusal of the ask");
    check(huntExtraAsk("anyone up for helping me with crafting?") && huntExtraAsk("helping me with crafting"),
          "the crafting lines are still ask-shaped");
    check(!huntClassicAsk("anyone up for helping me with crafting?") && !huntClassicAsk("helping me with crafting"),
          "those lines are not the older help list");
    check(!huntExtraRowOk(true, false, false), "an extra ask with no NM does not open a follow");
    check(huntExtraRowOk(true, false, true), "an extra ask that names an NM still opens");
    check(huntFollowCue("helping me with the quest") && huntFollowCue("escort me to Jeuno") && huntFollowCue("help with the mission") &&
              huntFollowCue("helping me with bastok 2 3"),
          "a quest, escort, or mission is a follow cue");
    check(!huntFollowCue("helping me with crafting") && !huntFollowCue("anyone up for helping me with crafting?"),
          "crafting is not a follow cue");
    check(!huntFollowCue("anyone up for helping me with conquest") && !huntFollowCue("anyone up for helping me with a request") &&
              !huntFollowCue("helping me with permission") && !huntFollowCue("helping me with frank"),
          "quest, mission, and rank are whole words");
    check(huntExtraRowOk(true, true, false) && huntExtraRowOk(false, false, false), "a classic ask, and the switch off, are not this gate");
    check(huntNmMatch("thanks for helping", kJeuno, real).kind == HuntNmKind::None && huntNmMatch("not able to help", kRonfaure, real).kind == HuntNmKind::None &&
              huntNmMatch("anyone up for a party", kJeuno, real).kind == HuntNmKind::None,
          "those lines still name no NM");
    check(orderHelpRequest("anyone up for helping me hunt JeJ?", true), "the gerund is a party request when the switch is on");
    check(!orderHelpRequest("anyone up for helping me hunt JeJ?", false), "switch off leaves helping me hunt with the party brain");
    check(!orderHelpRequest("thanks for helping", true) && !orderHelpRequest("not able to help", true), "chit-chat is still not a party request");

    // A placeholder question gets a fixed line. The NM's name when it is up.
    check(huntCampQuestion("are you hunting the place holder?") == HuntCampQ::Placeholder, "place holder is a placeholder question");
    check(huntCampQuestion("are you hunting the place holder") == HuntCampQ::Placeholder, "the same question still matches after the question mark is folded away");
    check(huntCampQuestion("ph?") == HuntCampQ::Placeholder && huntCampQuestion("ph") == HuntCampQ::None, "a bare PH is a question only with the mark");
    check(huntCampQuestion("are you hunting the placeholder?") == HuntCampQ::Placeholder, "placeholder is the same question");
    check(huntCampQuestion("hunting the ph?") == HuntCampQ::Placeholder, "PH is a placeholder question");
    check(huntCampQuestion("is it up?") == HuntCampQ::UpWhere && huntCampQuestion("where is it?") == HuntCampQ::UpWhere, "is it up and where is it");
    check(huntCampQuestion("is the ph up") == HuntCampQ::UpWhere, "is the ph up asks whether it is up");
    check(huntCampQuestion("is it up to you?") == HuntCampQ::None && huntCampQuestion("pull the hare") == HuntCampQ::None &&
              huntCampQuestion("the placeholder is a forest hare") == HuntCampQ::None &&
              huntCampQuestion("stop killing the placeholder") == HuntCampQ::None && huntCampQuestion("pull the ph") == HuntCampQ::None &&
              huntCampQuestion("camp the ph") == HuntCampQ::None && huntCampQuestion("we are on the ph") == HuntCampQ::None &&
              huntCampQuestion("the placeholders are down") == HuntCampQ::None && huntCampQuestion("those are not the placeholders") == HuntCampQ::None,
          "up to you, a pull, a statement, and an order are not camp questions");
    check(huntCampQuestion("are the placeholders up") == HuntCampQ::UpWhere, "are the placeholders up still asks");
    static_assert(kHuntCampNear == 25.0f);
    check(!huntCampAt(true, false, false, false, false).ph && !huntCampAt(true, false, false, false, false).nm, "walking in is not on the camp");
    check(!huntCampAt(false, false, true, false, true).ph && !huntCampAt(false, true, false, true, true).nm, "another zone is not the camp");
    check(huntCampAt(true, false, true, false, false).ph && !huntCampAt(true, false, true, false, false).nm, "engaged on a placeholder");
    check(huntCampAt(true, false, false, false, true).ph, "within camp range on placeholders");
    check(huntCampAt(true, true, false, false, true).nm && !huntCampAt(true, true, false, false, true).ph, "at the camp with the NM up");
    check(!huntCampAt(true, true, false, false, false).nm && !huntCampAt(true, true, false, false, false).ph, "the NM is up and the helper is not there yet");
    check(huntCampAt(true, true, true, false, false).nm && !huntCampAt(true, true, true, false, false).ph,
          "still on a placeholder while the NM is up");
    check(!orderHelpRequest("can someone help me kill it", true) && !orderHelpRequest("helping me kill it", true) &&
              !orderHelpRequest("up for helping me kill it", true) && !orderHelpRequest("can someone help me?", true) &&
              !orderHelpRequest("anyone able to help me here", true),
          "a current-mob plea stays the attack");
    check(orderHelpRequest("can someone help me hunt JeJ", true) && orderHelpRequest("anyone able to help me with Jaggedy Earred Jack?", true),
          "a hunt or an NM after can someone help / able to help is a party request");
    check(orderHelpRequest("helping me kill JeJ", true), "helping me kill a named NM is a request");
    check(huntCampAnswer(HuntCampQ::Placeholder, "Forest Hare", "Jaggedy-Eared Jack", false) == "Yes, killing the Forest Hares, it pops from one of them",
          "on the placeholders the answer names them");
    check(huntCampAnswer(HuntCampQ::UpWhere, "Forest Hare", "Jaggedy-Eared Jack", false) == "Not up yet, we're on the placeholders",
          "is it up, and it is not, says so");
    check(huntCampAnswer(HuntCampQ::UpWhere, "Forest Hare", "Jaggedy-Eared Jack", true) == "Yes, Jaggedy-Eared Jack is up" &&
              huntCampAnswer(HuntCampQ::Placeholder, "Forest Hare", "Jaggedy-Eared Jack", true) == "Yes, Jaggedy-Eared Jack is up",
          "when the NM is up the answer names it");
    check(huntCampAnswer(HuntCampQ::None, "Forest Hare", "Jaggedy-Eared Jack", false).empty(), "a line that is not the question stays empty");
    check(huntPhPlural("Orcish Grunt, Orcish Neckchopper") == "Orcish Grunts", "a placeholder list uses the first name");

    // A JP bot does not answer an English linkshell line. Bots do not reply to another bot's "jp only".
    check(huntJpLinkshellQuiet(true, true), "an English linkshell line is not answered");
    check(!huntJpLinkshellQuiet(false, true), "a tell is not the linkshell silence");
    check(!huntJpLinkshellQuiet(true, false), "a Japanese linkshell line is not this silence");
    check(huntJpOnlyLine("jp only") && huntJpOnlyLine("JP only!"), "jp only is the fixed line");
    check(!huntJpOnlyLine("What is jp?") && !huntJpOnlyLine("I do not understand those strange words. What is jp?"),
          "a question about the words is not the fixed line");
    check(huntIgnoreJpOnly(true, "jp only") && !huntIgnoreJpOnly(false, "jp only") && !huntIgnoreJpOnly(true, "What is jp?"),
          "only another bot's jp only is ignored");

    // A helper's two-hour waits for Tough or worse, or a member in red HP.
    static_assert(kHuntTwoHourCon == static_cast<std::uint8_t>(SoloCon::Tough));
    check(!huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::TooWeak), false) && !huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::EvenMatch), false),
          "a weak NM or an even match keeps the two-hour");
    check(huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::Tough), false) && huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::VeryTough), false) &&
              huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::IncrediblyTough), false),
          "Tough or above spends the two-hour");
    check(huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::TooWeak), true), "a member in red HP spends the two-hour");
    check(huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::TooWeak), false, true), "several awake linked mobs spend the two-hour");
    check(!huntHelperTwoHour(static_cast<std::uint8_t>(SoloCon::EvenMatch), false, false), "without red HP or linked mobs an even match waits");
    check(kHuntRedHp == 25, "red HP is under 25 percent");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
