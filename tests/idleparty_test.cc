// IDLEPARTY: subhelp dry-job end and camp refusal (SUBHELP_FIX), the cohesion head-out hold (PARTY_COHESION), the
// no-healer far-camp hold (NO_HEALER_NEAR) and the idle line's per-state minutes. Numbers from the 41.5.76/41.5.77 logs.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/idleparty_test.cc -o /tmp/idleparty-t && /tmp/idleparty-t

#include "bot_cohesion.h"
#include "bot_idle_party.h"
#include "bot_party_comp.h"
#include "bot_subhelp.h"

#include <iostream>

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

} // namespace

int main()
{
    using bots::subhelp::GiveUp;
    using bots::subhelp::yieldEnd;
    // 1a. Grak's Bloody Robe job: "nothing to kill for 30 min: 4 kills, 0 items, 48 min".
    check(yieldEnd(true, 48, 4, 0) == GiveUp::NoItems, "Grak 48 min, 4 kills, 0 items ends");
    check(yieldEnd(true, 20, 4, 0) == GiveUp::NoItems, "0 items ends at 20 min");
    check(yieldEnd(true, 19, 4, 0) == GiveUp::None, "0 items runs before 20 min");
    // Yvette's Damselfly Worm job ran the whole hour: under 1 item per 10 kills ends it at 30 min.
    check(yieldEnd(true, 30, 31, 3) == GiveUp::LowYield, "3 items for 31 kills at 30 min ends");
    check(yieldEnd(true, 60, 20, 2) == GiveUp::None, "1 item per 10 kills keeps going");
    check(yieldEnd(true, 29, 31, 1) == GiveUp::None, "the yield rule waits for 30 min");
    check(yieldEnd(false, 48, 4, 0) == GiveUp::None, "switch off: Grak's job is not ended by the yield rule");
    check(yieldEnd(false, 119, 100, 0) == GiveUp::None, "switch off: never");
    check(std::string(bots::subhelp::giveUpText(GiveUp::NoItems)) == "no item in 20 min", "dry reason text");
    check(std::string(bots::subhelp::giveUpText(GiveUp::LowYield)) == "under 1 item per 10 kills in 30 min", "yield reason text");

    // Fix round 3: farm minutes pause while the spawn window is closed (a night-only drop) or a respawn is pending.
    {
        using bots::subhelp::farmStep;
        constexpr std::int64_t kMin = 60'000;
        std::int64_t farm = 0;
        for (int i = 0; i < 6 * 60; ++i) // 6 h of 10 s samples waiting for night: nothing counts
        {
            farm = farmStep(farm, 10'000, true, true, false);
        }
        check(farm == 0 && yieldEnd(true, farm / kMin, 0, 0) == GiveUp::None, "night-only window: waiting is not farm time");
        farm = farmStep(farm, 10 * kMin, true, false, true);
        check(farm == 0, "a pending respawn is not farm time");
        farm = farmStep(farm, 10 * kMin, false, false, false);
        check(farm == 0, "the walk to the farm zone is not farm time");
        for (int i = 0; i < 20 * 6; ++i) // 20 min of spawns up in the farm zone
        {
            farm = farmStep(farm, 10'000, true, false, false);
        }
        check(yieldEnd(true, farm / kMin, 4, 0) == GiveUp::NoItems, "20 farm minutes with the spawn up, 0 items: ends");
        check(farmStep(0, 30 * kMin, true, false, false) == bots::subhelp::kFarmStepCapMs, "one step adds at most a minute");
    }

    // 1b. Grak's subhelp party took camp 184 (.76): a party with a helper on a job never takes a party camp.
    check(bots::subhelp::campRefused(true, true, false), "helper's party: no camp");
    check(!bots::subhelp::campRefused(true, false, false), "a 4-bot forming party with one needy member (no helper on a job) camps");
    check(!bots::subhelp::campRefused(true, true, true), "a real player's party keeps its camp");
    check(!bots::subhelp::campRefused(false, true, false), "switch off: unchanged");

    // 2. A member on the head-out walk (Meina, Reiru to Gusgen) is held like one at camp.
    {
        bots::cohesion::DriftFacts f;
        f.on      = true;
        f.heading = true;
        f.kind    = bots::cohesion::Drift::Shop;
        check(bots::cohesion::driftBlocked(f), "heading member: no shop errand");
        f.kind = bots::cohesion::Drift::Zone;
        check(bots::cohesion::driftBlocked(f), "heading member: no zone errand");
        f.realPlayer = true;
        check(!bots::cohesion::driftBlocked(f), "a real player's party: unchanged");
        f.realPlayer = false;
        f.helper     = true;
        check(!bots::cohesion::driftBlocked(f), "a helper: unchanged");
        f.helper = false;
        f.on     = false;
        check(!bots::cohesion::driftBlocked(f), "PARTY_COHESION off: unchanged");
        bots::cohesion::DriftFacts idle;
        idle.on = true;
        check(!bots::cohesion::driftBlocked(idle), "not camped, not heading: free");
    }

    // 3. Fumira's party (3, no healer, Yuuho joined from Southern San d'Oria) to the wiki fallback Gusgen Mines.
    {
        bots::partycomp::Comp none;
        bots::partycomp::Comp healer;
        healer.healer = true;
        using bots::partycomp::noHealerFarHold;
        check(noHealerFarHold(true, none, true, false, 5), "no healer, 5 zone lines from a member: hold");
        check(noHealerFarHold(true, none, true, false, -1), "no healer, out of walking reach: hold");
        check(!noHealerFarHold(true, none, true, false, 2), "no healer, 2 zone lines: goes");
        check(!noHealerFarHold(true, none, true, false, 0), "no healer, camp in this zone: goes");
        check(!noHealerFarHold(true, healer, true, false, 5), "a healer: goes");
        check(!noHealerFarHold(true, none, false, false, 5), "full party: no seat to wait on, goes");
        check(!noHealerFarHold(true, none, true, true, 5), "exempt (farm, let's go, player, camped): goes");
        check(!noHealerFarHold(false, none, true, false, 5), "switch off: goes");
        check(noHealerFarHold(true, none, true, false, 5, 29), "held 29 min: still holds");
        check(!noHealerFarHold(true, none, true, false, 5, 30), "held 30 min: its own cap, goes as before");
    }

    // 4. Fatira's "idle 43 min" was mostly recruiting and walking: minutes per state, reset on a change.
    {
        using namespace bots::idleparty;
        constexpr std::int64_t kMin = 60'000;
        PhaseClock c;
        c = stepPhase(c, State::Forming, 0, 0);
        c = stepPhase(c, State::Forming, 0, 30 * kMin);
        check(phaseMinutes(c, 30 * kMin) == 30, "30 min recruiting");
        c = stepPhase(c, State::Heading, 0, 30 * kMin);
        check(phaseMinutes(c, 43 * kMin) == 13, "heading resets: 13 min of 43");
        c = stepPhase(c, State::Heading, 40 * kMin, 43 * kMin);
        check(phaseMinutes(c, 43 * kMin) == 3, "a pull restarts the state minutes too");
        Facts f;
        f.hasCamp   = true;
        f.gathering = true;
        check(phaseOf(f) == State::AtCamp, "gathering counts as at camp");
        check(phaseMinutes(PhaseClock{}, 5 * kMin) == 0, "not sampled: 0");

        // SMALLFIX: Grak's back-to-back subhelp jobs, "72 min in state: subjob help farm".
        PhaseClock g;
        g = stepPhase(g, State::Subhelp, 0, 0, 1000);
        g = stepPhase(g, State::Subhelp, 0, 40 * kMin, 1000);
        check(phaseMinutes(g, 40 * kMin) == 40, "one subhelp job: 40 min");
        g = stepPhase(g, State::Subhelp, 0, 41 * kMin, 41 * kMin);
        check(phaseMinutes(g, 72 * kMin) == 31, "a new subhelp job restarts the state minutes");
        g = stepPhase(g, State::Subhelp, 0, 72 * kMin, 0);
        check(phaseMinutes(g, 75 * kMin) == 3, "a subhelp job that ends restarts them too");
        PhaseClock n;
        n = stepPhase(n, State::Forming, 0, 0);
        n = stepPhase(n, State::Forming, 0, 30 * kMin);
        check(phaseMinutes(n, 30 * kMin) == 30, "no job key: unchanged");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
