// PLAN_ARBITER_B. Fight ownership, the walker skip table, the idle-stand token, the pair census.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/arbiterb_test.cc -o /tmp/arbiterb_test && /tmp/arbiterb_test

#include "bot_arbiter.h"

#include <iostream>
#include <string>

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

auto engaged() -> bots::arbiter::FightIn
{
    bots::arbiter::FightIn in;
    in.engaged = true;
    return in;
}

int main()
{
    using bots::arbiter::FightHold;
    using bots::arbiter::FightIn;
    using bots::arbiter::PlanKind;
    using bots::arbiter::Walker;
    using bots::arbiter::advanceFightHold;
    using bots::arbiter::idleExempt;
    using bots::arbiter::kFightHoldMs;
    using bots::arbiter::kPairCap;
    using bots::arbiter::midZoneLine;
    using bots::arbiter::skippedInFight;
    using bots::arbiter::skippedSet;

    // 1. Under attack, engaged, or a party fight owns the bot. None of them does not.
    {
        FightHold hold;
        FightIn   hit;
        hit.underAttack = true;
        hit.striking    = true;
        FightIn party;
        party.partyFight = true;
        party.striking   = true;
        FightIn swing    = engaged();
        swing.striking   = true;
        FightHold quiet;
        const bool attacked = advanceFightHold(hold, hit, 0);
        const bool joined   = advanceFightHold(hold, party, 0);
        const bool fighting = advanceFightHold(hold, swing, 0);
        const bool calm     = !advanceFightHold(quiet, FightIn{}, 0);
        check(attacked && joined && fighting && calm, "1 fight inputs",
              "under attack, engaged, and a party fight own the bot; a calm tick does not");
    }

    // 2. A ride or a zone line does not own the bot. The line window is the route's cross.
    {
        FightHold hold;
        FightIn   ride = engaged();
        ride.crossing  = true;
        ride.striking  = true;
        const bool onRide = !advanceFightHold(hold, ride, 0);
        const bool near   = midZoneLine(0.0f) && midZoneLine(40.0f);
        const bool far    = !midZoneLine(-1.0f) && !midZoneLine(40.1f);
        ride.crossing     = false;
        const bool landed = advanceFightHold(hold, ride, 1000);
        check(onRide && near && far && landed, "2 crossing", "a crossing does not pause; past the line window is not a crossing");
    }

    // 3. Five minutes without a hit lets the walk go, and the window does not start over.
    {
        FightHold hold;
        FightIn   stuck = engaged();
        const bool start = advanceFightHold(hold, stuck, 0);
        const bool still = advanceFightHold(hold, stuck, kFightHoldMs - 1);
        const bool drop  = !advanceFightHold(hold, stuck, kFightHoldMs);
        const bool again = !advanceFightHold(hold, stuck, kFightHoldMs + 1);
        stuck.striking   = true;
        const bool swing = advanceFightHold(hold, stuck, kFightHoldMs + 2);
        FightHold later;
        stuck.striking = true;
        const bool fresh = advanceFightHold(later, stuck, 0);
        stuck.striking   = false;
        const bool held  = advanceFightHold(later, stuck, kFightHoldMs - 1);
        const bool fifth = !advanceFightHold(later, stuck, kFightHoldMs);
        check(start && still && drop && again && swing && fresh && held && fifth, "3 five minutes",
              "a stuck engage drops at five minutes and stays dropped until a hit; a hit starts the window over");
    }

    // 4. The switch off skips nothing. On, with a fight, each walker is skipped or kept.
    {
        const bool offEmpty  = skippedSet(false, true).empty();
        const bool calmEmpty = skippedSet(true, false).empty();
        const auto skipped   = skippedSet(true, true);
        bool       each      = skipped.size() == 23;
        bool       kept      = !skippedInFight(Walker::RaiseErrand) && !skippedInFight(Walker::RealFollow) && !skippedInFight(Walker::Orders) &&
                        !skippedInFight(Walker::Pull) && !skippedInFight(Walker::CallForHelp);
        bool walks = skippedInFight(Walker::HuntHelp) && skippedInFight(Walker::Subhelp) && skippedInFight(Walker::RoleHold) &&
                     skippedInFight(Walker::WalkHome) && skippedInFight(Walker::Hourglass) && skippedInFight(Walker::Bags) &&
                     skippedInFight(Walker::Goals) && skippedInFight(Walker::Subjob) && skippedInFight(Walker::Chocobo) &&
                     skippedInFight(Walker::Outpost) && skippedInFight(Walker::JobUnlock) && skippedInFight(Walker::Artifact) &&
                     skippedInFight(Walker::LimitBreak) && skippedInFight(Walker::CoreSpell) && skippedInFight(Walker::TrustWalk) &&
                     skippedInFight(Walker::Mission) && skippedInFight(Walker::HaremSteer) && skippedInFight(Walker::HeadOut) &&
                     skippedInFight(Walker::RecruitYank) && skippedInFight(Walker::PartyMeet) && skippedInFight(Walker::PartySwap) &&
                     skippedInFight(Walker::LeaderCamp) && skippedInFight(Walker::MembersHeadOut);
        for (const auto walker : skipped)
        {
            if (!skippedInFight(walker))
            {
                each = false;
            }
        }
        check(offEmpty && calmEmpty && each && kept && walks, "4 skip table",
              "switch off is an empty table; a fight skips the walkers and keeps raise, follow, orders, pull, and call for help");
    }

    // 5. Idle stand exempts a live owner other than none or idle. An orphan is not exempt.
    {
        const bool mission = idleExempt(PlanKind::Mission, false);
        const bool follow  = idleExempt(PlanKind::Follow, false);
        const bool other   = idleExempt(PlanKind::Other, false);
        const bool none    = !idleExempt(PlanKind::None, false);
        const bool idle    = !idleExempt(PlanKind::Idle, false);
        const bool orphan  = !idleExempt(PlanKind::Party, true) && !idleExempt(PlanKind::Mission, true);
        check(mission && follow && other && none && idle && orphan, "5 idle token",
              "a live mission, follow, or other owner is exempt; none, idle, and an orphan are not");
    }

    // 6. The pair set dedupes, caps, and clears. The top line is asker to holder by count.
    {
        bots::arbiter::RefusedPairs pairs;
        pairs.note(1, PlanKind::Mission, PlanKind::Farm);
        pairs.note(1, PlanKind::Mission, PlanKind::Farm);
        const bool deduped = pairs.distinct() == 1 && pairs.countOf(1, PlanKind::Mission, PlanKind::Farm) == 2;
        pairs.note(2, PlanKind::Mission, PlanKind::Farm);
        pairs.note(3, PlanKind::Party, PlanKind::Bag);
        const auto top = pairs.top(5);
        const bool order = top.size() == 2 && top[0].asker == PlanKind::Mission && top[0].holder == PlanKind::Farm && top[0].count == 3 &&
                           top[1].count == 1;
        const bool text = pairs.formatTop(5) == "mission->farm x3, party->bag x1";
        for (int i = 0; i < kPairCap; ++i)
        {
            pairs.note(static_cast<std::uint32_t>(1000 + i), PlanKind::Bag, PlanKind::Shop);
        }
        const int atCap = pairs.distinct();
        pairs.note(999999, PlanKind::Fish, PlanKind::Craft);
        const bool capped = atCap == kPairCap && pairs.distinct() == kPairCap && pairs.countOf(999999, PlanKind::Fish, PlanKind::Craft) == 0;
        pairs.note(1, PlanKind::Mission, PlanKind::Farm);
        const bool still = pairs.countOf(1, PlanKind::Mission, PlanKind::Farm) == 3;
        pairs.clear();
        const bool cleared = pairs.distinct() == 0 && pairs.formatTop(5) == "none" && pairs.countOf(1, PlanKind::Mission, PlanKind::Farm) == 0;
        check(deduped && order && text && capped && still && cleared, "6 census pairs",
              "one triple counts twice; the cap drops a new pair; an old pair still counts; clear empties the hour");
    }

    // 7. A fresh mission with no walk, and fishing in place, are not stood. A leftover follow record is.
    {
        using bots::arbiter::IdleBusy;
        using bots::arbiter::standExempt;
        using bots::arbiter::tokenExempt;
        IdleBusy mission;
        mission.mission = true;
        IdleBusy fishing;
        fishing.activity = true;
        IdleBusy calm;
        const bool freshMission = standExempt(mission);
        const bool fishingStays = standExempt(fishing);
        const bool idleStands   = !standExempt(calm);
        const bool leftover     = !tokenExempt(PlanKind::Follow, false, false) && !tokenExempt(PlanKind::Camp, false, false) &&
                              !tokenExempt(PlanKind::Recruit, false, false) && !tokenExempt(PlanKind::Starter, false, false);
        const bool liveFollow = tokenExempt(PlanKind::Follow, false, true);
        const bool liveMission = tokenExempt(PlanKind::Mission, false, false);
        IdleBusy withToken;
        withToken.token = liveFollow;
        const bool tokenKeeps = standExempt(withToken);
        check(freshMission && fishingStays && idleStands && leftover && liveFollow && liveMission && tokenKeeps, "7 stand flags",
              "a fresh mission and fishing are exempt with no walk; a leftover follow, camp, recruit, or starter record is not");
    }

    // 8. Enmity alone is not a strike. A nearby mob, a swing at a live target, or lost HP is.
    {
        using bots::arbiter::StrikeIn;
        using bots::arbiter::isStrike;
        using bots::arbiter::kStrikeYalms;
        using bots::arbiter::strikeInRange;
        StrikeIn hate;
        hate.enmity = true;
        StrikeIn near;
        near.mobOnBotNear = true;
        StrikeIn swing;
        swing.attackAnim = true;
        swing.targetLive = true;
        StrikeIn deadSwing;
        deadSwing.attackAnim = true;
        StrikeIn hurt;
        hurt.lostHp = true;
        const bool rules = !isStrike(hate) && isStrike(near) && isStrike(swing) && !isStrike(deadSwing) && isStrike(hurt);
        const bool range = strikeInRange(0.0f) && strikeInRange(kStrikeYalms - 0.1f) && !strikeInRange(kStrikeYalms) && !strikeInRange(-1.0f);
        check(rules && range, "8 strike", "enmity alone is not a strike; a mob inside 25 yalms, a live swing, or lost HP is");
    }

    // 9. The release edge adds the paused time to both deadlines. An unset deadline stays unset.
    {
        using bots::arbiter::addPaused;
        const bool shifted = addPaused(1000, 5000) == 6000 && addPaused(90'000, 12'000) == 102'000;
        const bool unset   = addPaused(0, 5000) == 0 && addPaused(1000, 0) == 1000 && addPaused(-1, 5000) == -1;
        check(shifted && unset, "9 deadlines", "fight time is added to returnUntil and the outing deadline; an unset clock is left");
    }

    // 10. Turning A off clears the pair set and the refused count.
    {
        using bots::arbiter::clearRefusedHour;
        bots::arbiter::RefusedPairs pairs;
        std::uint32_t               refused = 4;
        pairs.note(7, PlanKind::Mission, PlanKind::Farm);
        pairs.note(8, PlanKind::Party, PlanKind::Bag);
        clearRefusedHour(refused, pairs);
        const bool cleared = refused == 0 && pairs.distinct() == 0 && pairs.countOf(7, PlanKind::Mission, PlanKind::Farm) == 0 &&
                             pairs.formatTop(5) == "none";
        check(cleared, "10 A off", "the pair set and the refused count are empty after A turns off");
    }

    // 11. Logout erases the fight row. Clocks release only when that row was holding.
    {
        using bots::arbiter::closeFightRow;
        const auto holding = closeFightRow(true, true);
        const auto calm    = closeFightRow(true, false);
        const auto absent  = closeFightRow(false, true);
        const bool rules   = holding.eraseRow && holding.releaseClocks && calm.eraseRow && !calm.releaseClocks && !absent.eraseRow &&
                           !absent.releaseClocks;
        check(rules, "11 logout row", "an open fight row is erased; held clocks release only while the pause was holding");
    }

    // 12. The route yield stays for follow and camp. A crossing, and a walker the pause owns, do not yield again.
    {
        using bots::arbiter::memberInFightRange;
        using bots::arbiter::routeYieldStops;
        const bool off        = routeYieldStops(false, true, "mission");
        const bool crossing   = !routeYieldStops(true, true, "follow") && !routeYieldStops(true, true, "camp");
        const bool followCamp = routeYieldStops(true, false, "follow") && routeYieldStops(true, false, "pfollow") && routeYieldStops(true, false, "camp");
        const bool owned      = !routeYieldStops(true, false, "mission") && !routeYieldStops(true, false, "trust") && !routeYieldStops(true, false, "party") &&
                           !routeYieldStops(true, false, "recruit") && !routeYieldStops(true, false, "starter");
        const bool near = memberInFightRange(0.0f) && memberInFightRange(39.9f) && !memberInFightRange(40.0f) && !memberInFightRange(300.0f);
        check(off && crossing && followCamp && owned && near, "12 yield and range",
              "B off yields; a crossing does not; follow and camp still stop; a far party member is outside the fight range");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
