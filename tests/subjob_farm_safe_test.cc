// SUBJOB_FARM_SAFE. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/subjob_farm_safe_test.cc -o /tmp/subjob_farm_safe_test && /tmp/subjob_farm_safe_test

#include "bot_quest_group.h"
#include "bot_solo_pick.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

auto conAt(const bots::SoloCon con) -> std::uint8_t
{
    return static_cast<std::uint8_t>(con);
}

} // namespace

auto main() -> int
{
    using bots::EngageKept;
    using bots::FarmMiss;
    using bots::FarmSpotRisk;
    using bots::SoloCon;
    using bots::ToughPickFacts;
    using bots::farmMissOf;
    using bots::farmRetakeReady;
    using bots::farmStartAllowed;
    using bots::noMpBail;
    using bots::noMpBailApplies;
    using bots::runnerEvenEngageRefused;
    using bots::runnerPackLinks;
    using bots::runnerPackRisk;
    using bots::soloMpText;
    using bots::subjobFarmMissText;
    using bots::subjobPackWaitAsks;
    using bots::toughPickKept;
    namespace qg = bots::questgroup;

    // noMpBail: unpartied, an MP pool, MP < 10, HP < 50, mob HP > 50.
    check(noMpBail(true, true, 9, 49, 51), "bail at the open edge");
    check(noMpBail(true, true, 0, 0, 100), "bail when empty against a healthy mob");
    check(!noMpBail(true, true, 10, 49, 51), "10% MP is not a bail");
    check(!noMpBail(true, true, 9, 50, 51), "50% HP is not a bail");
    check(!noMpBail(true, true, 9, 49, 50), "mob at 50% is not a bail");
    check(!noMpBail(false, true, 9, 49, 51), "a party does not bail");
    check(!noMpBail(true, false, 9, 49, 51), "no MP pool does not bail");
    check(!noMpBail(true, true, 9, 49, 49), "a hurt mob is not a bail");

    // A runner target with a same-family mob beside it now is a link risk. Spawn proximity is not.
    check(runnerPackLinks(true, true, true, true), "same family within range now links");
    check(runnerPackRisk(true, true, true, true) == FarmSpotRisk::Links, "that answer is Links");
    check(!runnerPackLinks(true, true, true, false), "same family only at the spawn, apart now, does not link");
    check(runnerPackRisk(true, true, true, false) == FarmSpotRisk::Ok, "apart now is Ok");
    check(!runnerPackLinks(false, true, true, true), "switch off is not a link risk");
    check(runnerPackRisk(false, true, true, true) == FarmSpotRisk::Ok, "switch off keeps the old Ok");
    check(!runnerPackLinks(true, false, true, true), "a party is not this risk");
    check(!runnerPackLinks(true, true, false, true), "a different family beside it is not a pack");

    ToughPickFacts subjob;
    subjob.safe          = true;
    subjob.focus         = true;
    subjob.scripted      = true;
    subjob.subjobErrand  = true;
    subjob.con           = conAt(SoloCon::Tough);
    subjob.mobLevel      = 21;
    subjob.botLevel      = 18;
    subjob.subjobFarmSafe = false;
    check(toughPickKept(subjob) == EngageKept::Scripted, "switch off keeps a Tough subjob errand");
    check(std::string(bots::engageKeptNote(subjob, "pick")) == "subjob errand", "switch off still says subjob errand");

    subjob.subjobFarmSafe = true;
    check(toughPickKept(subjob) == EngageKept::Refused, "switch on refuses Tough unpartied");
    subjob.allowTough = true;
    check(toughPickKept(subjob) == EngageKept::Scripted, "allowTough keeps a Tough subjob errand");
    subjob.allowTough = false;

    subjob.con      = conAt(SoloCon::EvenMatch);
    subjob.mobLevel = 18;
    subjob.botLevel = 18;
    check(toughPickKept(subjob) == EngageKept::Scripted, "Even Match at the bot's level stays scripted");

    subjob.mobLevel = 21;
    check(toughPickKept(subjob) == EngageKept::Refused, "Even Match above the bot is refused, the road rule");

    subjob.con           = conAt(SoloCon::Tough);
    subjob.mobLevel      = 21;
    subjob.party         = true;
    check(toughPickKept(subjob) == EngageKept::Party, "a party still keeps Tough");

    subjob.party = false;
    subjob.onBot = true;
    check(toughPickKept(subjob) == EngageKept::OnBot, "a mob already on the bot is still fought");

    ToughPickFacts farm;
    farm.safe           = true;
    farm.focus          = true;
    farm.farm           = true;
    farm.con            = conAt(SoloCon::Tough);
    farm.mobLevel       = 21;
    farm.botLevel       = 20;
    farm.subjobFarmSafe = false;
    check(toughPickKept(farm) == EngageKept::Farm, "switch off keeps a Tough farm");
    farm.subjobFarmSafe = true;
    check(toughPickKept(farm) == EngageKept::Farm, "switch on keeps a Tough craft farm");
    farm.subjobItemFarm = true;
    check(toughPickKept(farm) == EngageKept::Refused, "switch on refuses a Tough subjob item farm");
    farm.allowTough = true;
    check(toughPickKept(farm) == EngageKept::Farm, "allowTough keeps a Tough subjob item farm");

    ToughPickFacts battle;
    battle.safe           = true;
    battle.focus          = true;
    battle.scripted       = true;
    battle.subjobFarmSafe = true;
    battle.con            = conAt(SoloCon::Tough);
    battle.mobLevel       = 21;
    battle.botLevel       = 18;
    check(toughPickKept(battle) == EngageKept::Scripted, "a battlefield, hourglass, job or limit-break runner keeps Tough");

    ToughPickFacts nation;
    nation.safe           = true;
    nation.focus          = true;
    nation.scripted       = true;
    nation.tripOwned      = true;
    nation.subjobFarmSafe = true;
    nation.con            = conAt(SoloCon::Tough);
    nation.mobLevel       = 21;
    nation.botLevel       = 18;
    check(toughPickKept(nation) == EngageKept::Scripted, "a nation NM keeps Tough");
    nation.con = conAt(SoloCon::IncrediblyTough);
    check(toughPickKept(nation) == EngageKept::Refused, "a nation NM still refuses Incredibly Tough");

    ToughPickFacts offSafe;
    offSafe.safe           = false;
    offSafe.focus          = true;
    offSafe.scripted       = true;
    offSafe.subjobErrand   = true;
    offSafe.con            = conAt(SoloCon::Tough);
    offSafe.mobLevel       = 21;
    offSafe.botLevel       = 18;
    offSafe.subjobFarmSafe = true;
    check(toughPickKept(offSafe) == EngageKept::Refused, "the cap holds with SAFE_SOLO_PICKS off");

    offSafe.scripted = false;
    check(toughPickKept(offSafe) == EngageKept::Off, "a plain Tough hunt stays the old keep when SAFE_SOLO_PICKS is off");

    check(soloMpText(true, 0, 100) == "-", "no MP pool logs mp -");
    check(soloMpText(true, 200, 9) == "9%", "a pool still logs the percent");
    check(soloMpText(false, 0, 100) == "100%", "switch off keeps the old percent");

    check(noMpBailApplies(true, true, true, true), "a subjob trip may bail");
    check(noMpBailApplies(false, false, true, true), "an unpartied fight that is not a mission may bail");
    check(!noMpBailApplies(false, true, true, true), "a nation mission does not bail");
    check(!noMpBailApplies(true, true, true, false), "a pet target does not bail");
    check(!noMpBailApplies(true, true, false, true), "a party does not take the bail");
    check(!noMpBailApplies(false, true, true, true) && !noMpBailApplies(false, false, true, false), "a mission trip and a pet stay the old fight");

    check(runnerEvenEngageRefused(true, true, true, true, false, conAt(SoloCon::Tough)), "even-only refuses a Tough subjob runner");
    check(!runnerEvenEngageRefused(true, true, true, false, false, conAt(SoloCon::Tough)), "even-only off keeps the Tough subjob runner");
    check(!runnerEvenEngageRefused(true, false, true, true, false, conAt(SoloCon::Tough)), "a job or limit-break runner is not the even-only refuse");
    check(!runnerEvenEngageRefused(false, false, true, true, false, conAt(SoloCon::Tough)), "a nation mission is not the even-only refuse");
    check(!runnerEvenEngageRefused(true, true, true, true, true, conAt(SoloCon::Tough)), "allowTough keeps Tough under even-only");
    check(!runnerEvenEngageRefused(true, true, false, true, false, conAt(SoloCon::Tough)), "a party keeps Tough under even-only");

    check(!farmStartAllowed(true), "a full bag does not start a farm");
    check(farmStartAllowed(false), "a bag with room starts a farm");
    check(!farmRetakeReady(59, true), "the same item waits out 60 s");
    check(farmRetakeReady(60, true), "the same item is free after 60 s");
    check(farmRetakeReady(0, false), "a different item is not on that cooldown");

    check(farmMissOf(true, false) == FarmMiss::Pack, "a pack miss is a pack");
    check(farmMissOf(false, true) == FarmMiss::EvenOnly, "an even-only miss is even-only");
    check(farmMissOf(false, false) == FarmMiss::Empty, "nothing loaded is no source");
    check(std::string(subjobFarmMissText(FarmMiss::Pack)) == "linking pack", "the pack line says linking pack");
    check(std::string(subjobFarmMissText(FarmMiss::EvenOnly)) == "even match only", "the even-only line says even match only");
    check(!subjobPackWaitAsks(1), "one linking-pack wait does not ask yet");
    check(subjobPackWaitAsks(2), "two linking-pack waits ask or level");

    check(qg::subjobFarmWindowKeeps(false, true, false, qg::kTough, true, false), "not a subjob farm: Tough stays in the window");
    check(!qg::subjobFarmWindowKeeps(true, false, false, qg::kTough, true, false), "subjob even-only caps Tough out of the window");
    check(qg::subjobFarmWindowKeeps(true, false, false, qg::kTough, true, true), "allowTough keeps Tough in the window");
    check(qg::subjobFarmWindowKeeps(true, true, false, qg::kTough, false, false), "even-only off: Tough stays in the window");
    check(!qg::subjobFarmWindowKeeps(true, true, false, qg::kVeryTough, false, false), "safe picks still cap Very Tough");
    check(qg::subjobFarmWindowKeeps(true, true, true, qg::kVeryTough, true, false), "a party keeps the old window");
    check(qg::subjobFarmWindowKeeps(true, false, false, qg::kVeryTough, false, false), "both farm switches off: the old window");

    if (gFailed != 0)
    {
        std::cerr << gFailed << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
