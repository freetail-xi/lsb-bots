// PLAN_ARBITER_A. The owner token, the end rule, and the relabel rule.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/arbiter_test.cc -o /tmp/arbiter_test && /tmp/arbiter_test

#include "bot_arbiter.h"

#include <iostream>
#include <string>
#include <string_view>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

auto hold(const bots::arbiter::PlanKind kind, const std::uint32_t walkId) -> bots::arbiter::Owner
{
    bots::arbiter::Owner owner;
    owner.kind   = kind;
    owner.walkId = walkId;
    return owner;
}

auto ask(const bots::arbiter::PlanKind kind, const std::uint32_t walkId = 0) -> bots::arbiter::Owner
{
    bots::arbiter::Owner owner;
    owner.kind   = kind;
    owner.walkId = walkId;
    return owner;
}

int main()
{
    using bots::arbiter::PlanKind;
    using bots::arbiter::endAllowed;
    using bots::arbiter::kindOf;
    using bots::arbiter::noteFlip;
    using bots::arbiter::orphaned;
    using bots::arbiter::refusedClash;
    using bots::arbiter::relabelFresh;
    using bots::arbiter::soloDeathHardEnd;

    // 1. The inventory labels land on the owner they name. mission and subjob are one.
    {
        const bool mission = kindOf("mission") == PlanKind::Mission && kindOf("subjob") == PlanKind::Mission;
        const bool bag     = kindOf("bag") == PlanKind::Bag;
        const bool party   = kindOf("party") == PlanKind::Party;
        const bool hunt    = kindOf("hunt help") == PlanKind::HuntHelp;
        const bool fish    = kindOf("fish") == PlanKind::Fish && kindOf("fishing") == PlanKind::Fish;
        const bool empty   = kindOf("") == PlanKind::None;
        const bool other   = kindOf("a cure") == PlanKind::Other && kindOf("Regine") == PlanKind::Other;
        check(mission && bag && party && hunt && fish && empty && other, "1 labels",
              "mission/subjob, bag, party, hunt help, fish; empty is none; a local step is other");
    }

    // 2. An end is allowed only for the owner that holds the walk.
    {
        const auto party = hold(PlanKind::Party, 7);
        const bool same  = endAllowed(party, ask(PlanKind::Party));
        const bool miss  = !endAllowed(party, ask(PlanKind::Mission));
        const bool bag   = !endAllowed(party, ask(PlanKind::Bag));
        const bool none  = !endAllowed(party, ask(PlanKind::None));
        const bool held  = !endAllowed(hold(PlanKind::None, 0), ask(PlanKind::Party));
        check(same && miss && bag && none && held, "2 end rule", "party may end a party walk; mission, bag, and none may not");
    }

    // 3. A walk id on the asker has to be that walk. Zero means this kind.
    {
        const auto party = hold(PlanKind::Party, 7);
        const bool any   = endAllowed(party, ask(PlanKind::Party, 0));
        const bool hit   = endAllowed(party, ask(PlanKind::Party, 7));
        const bool miss  = !endAllowed(party, ask(PlanKind::Party, 8));
        check(any && hit && miss, "3 walk id", "kind matches; a different walk id does not");
    }

    // 4. A different owner starts fresh. The same owner keeps the hops. None is not a relabel.
    {
        const bool diff   = relabelFresh(PlanKind::Party, PlanKind::Mission);
        const bool bag    = relabelFresh(PlanKind::Party, PlanKind::Bag);
        const bool same   = !relabelFresh(PlanKind::Mission, PlanKind::Mission);
        const bool sub    = !relabelFresh(PlanKind::Mission, kindOf("subjob"));
        const bool follow = !relabelFresh(PlanKind::Pfollow, PlanKind::Follow) && !relabelFresh(PlanKind::Follow, PlanKind::Pfollow);
        const bool unset  = !relabelFresh(PlanKind::None, PlanKind::Party);
        const bool empty  = !relabelFresh(PlanKind::Party, PlanKind::None);
        check(diff && bag && same && sub && follow && unset && empty, "4 relabel",
              "party to mission or bag is fresh; mission/subjob and pfollow/follow keep the hops");
    }

    // 5. Clearing the owner's state leaves an orphan only while that owner still holds the walk.
    {
        bots::arbiter::OwnerLive live;
        live.mission = true;
        live.party   = true;
        const bool partyGone = orphaned(PlanKind::Party, live) == false;
        live.party           = false;
        const bool partyOrphan = orphaned(PlanKind::Party, live);
        const bool missionKept = !orphaned(PlanKind::Mission, live);
        live.mission           = false;
        const bool missionOrphan = orphaned(PlanKind::Mission, live);
        const bool follow        = !orphaned(PlanKind::Follow, live);
        const bool bag           = orphaned(PlanKind::Bag, live);
        check(partyGone && partyOrphan && missionKept && missionOrphan && follow && bag, "5 orphan",
              "a party walk with no meet is an orphan; a mission walk is not; follow is not tracked");
    }

    // 6. A solo homepoint ends the walk whoever holds it. A bot already in a party does not.
    {
        const bool bag     = soloDeathHardEnd(false, PlanKind::Bag);
        const bool glass   = soloDeathHardEnd(false, PlanKind::Hourglass);
        const bool mission = soloDeathHardEnd(false, PlanKind::Mission);
        const bool party   = soloDeathHardEnd(false, PlanKind::Party);
        const bool grouped = !soloDeathHardEnd(true, PlanKind::Bag);
        check(bag && glass && mission && party && grouped, "6 death",
              "solo homepoint ends bag, hourglass, mission, and party; a party member does not");
    }

    // 7. A refused end is a clash only while the other owner still needs the walk.
    {
        const bool liveFarm = refusedClash(PlanKind::Mission, PlanKind::Farm, true);
        const bool goneFarm = !refusedClash(PlanKind::Mission, PlanKind::Farm, false);
        const bool own      = !refusedClash(PlanKind::Mission, PlanKind::Mission, true);
        const bool family   = !refusedClash(PlanKind::Pfollow, PlanKind::Follow, true);
        const bool none     = !refusedClash(PlanKind::Mission, PlanKind::None, true);
        check(liveFarm && goneFarm && own && family && none, "7 clash",
              "mission vs a live farm is a clash; a gone farm, the same family, and none are silent");
    }

    // 8. The fourth fresh restart in a minute keeps the walk. A new minute starts the count over.
    {
        bots::arbiter::FlipClock clock;
        const bool first  = !noteFlip(clock, 1000);
        const bool second = !noteFlip(clock, 2000);
        const bool third  = !noteFlip(clock, 3000);
        const bool fourth = noteFlip(clock, 4000);
        const bool fifth  = noteFlip(clock, 5000);
        const bool later  = !noteFlip(clock, 1000 + 60000);
        check(first && second && third && fourth && fifth && later, "8 flip",
              "three restarts land; the fourth and fifth keep the walk; a minute later counts again");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
