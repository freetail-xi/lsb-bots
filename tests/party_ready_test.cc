// S415 R23: the ready check before every pull, arrivals and the new-camp settle, healer pacing, and the linking-pack
// rule (bot_party_ready.h). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_ready_test.cc -o /tmp/party_ready_test && /tmp/party_ready_test

#include "bot_party_ready.h"

#include <cstdint>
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
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots::partyready;

constexpr std::int64_t kSec = 1000;

auto member(const char* name, const bool healer, const bool tank, const int hpp, const int mpp) -> ReadyMember
{
    ReadyMember m;
    m.name   = name;
    m.healer = healer;
    m.tank   = tank;
    m.hpp    = hpp;
    m.mpp    = mpp;
    return m;
}

// Durzon's party as the log shows it: Durzon (healer), Neborenobero (puller), Arois (tank), Ririka.
auto durzon(const int healerMP, const int tankHP) -> std::vector<ReadyMember>
{
    return { member("Durzon", true, false, 100, healerMP), member("Neborenobero", false, false, 100, 100), member("Arois", false, true, tankHP, 0),
             member("Ririka", false, false, 100, 0) };
}

} // namespace

auto main() -> int
{
    // ---- ready check: the bars ----
    check(readyCheck(durzon(100, 100), 0).hold == Hold::None, "all full: ready");
    check(readyCheck(durzon(60, 80), 0).hold == Hold::None, "healer 60% MP, tank 80% HP: ready (the floors)");
    {
        const auto v = readyCheck(durzon(59, 100), 0);
        check(v.hold == Hold::HealerMP && v.who == 0 && v.value == 59, "healer 59% MP: waits on the healer, with the bar");
    }
    {
        const auto v = readyCheck(durzon(22, 100), 0);
        check(v.hold == Hold::HealerMP && v.value == 22, "evidence 09:58:31: Durzon at 22% MP holds the pull (it went out on the projection)");
    }
    {
        const auto v = readyCheck(durzon(100, 79), 0);
        check(v.hold == Hold::TankHP && v.who == 2 && v.value == 79, "tank 79% HP: waits on the tank");
    }
    check(readyCheck(durzon(40, 40), 0).hold == Hold::HealerMP, "healer MP is judged before the tank's HP");
    check(kneels(Hold::HealerMP) && kneels(Hold::TankHP), "MP and HP holds kneel the party");
    check(!kneels(Hold::Settling) && !kneels(Hold::NewCamp) && !kneels(Hold::NotAtCamp) && !kneels(Hold::Dead), "other holds do not kneel");
    {
        auto party = durzon(100, 100);
        party.push_back(member("Flane", true, false, 100, 30)); // a second healer (RDM) counts too
        const auto v = readyCheck(party, 0);
        check(v.hold == Hold::HealerMP && v.who == 4, "every healer present is held to the floor, not only the party's healer");
    }
    {
        auto party      = durzon(100, 100);
        party[1].hasMP  = false;
        party[1].healer = true;
        party[1].mpp    = 0;
        check(readyCheck(party, 0).hold == Hold::None, "a 'healer' with no MP pool is not held on MP");
    }
    {
        auto party = durzon(100, 100);
        party[3].mpp = 5; // a non-healer's MP does not hold the ready check
        check(readyCheck(party, 0).hold == Hold::None, "a melee's MP is not the ready check's");
    }

    // ---- ready check: order ----
    {
        auto party    = durzon(10, 10);
        party[1].dead = true;
        party[2].weak = true;
        check(readyCheck(party, 45 * kSec).hold == Hold::Dead, "a death first");
        party[1].dead = false;
        check(readyCheck(party, 45 * kSec).hold == Hold::Weak, "then weakness");
        party[2].weak = false;
        const auto v  = readyCheck(party, 45 * kSec);
        check(v.hold == Hold::NewCamp && v.left == 45 * kSec, "then a new camp settling");
        party[3].settle = -1;
        // S415 R36b: the healer's MP before a member not back at camp (an off-camp low healer is a HealerMP hold).
        check(readyCheck(party, 0).hold == Hold::HealerMP, "then the healer's MP (R36b: before not at camp)");
        party[0].mpp = 100;
        check(readyCheck(party, 0).hold == Hold::NotAtCamp && readyCheck(party, 0).who == 3, "then a member not back at camp");
        party[3].settle = 12 * kSec;
        const auto s    = readyCheck(party, 0);
        check(s.hold == Hold::Settling && s.who == 3 && s.left == 12 * kSec, "then a member settling, with the time left");
        party[3].settle = 0;
        check(readyCheck(party, 0).hold == Hold::TankHP, "then the tank's HP");
    }

    // ---- arrivals ----
    {
        Arrival a; // never seen: away
        check(settleLeft(a, 0) == -1, "a member never seen at camp is not back yet");
        noteArrival(a, false, false, 1 * kSec);
        check(settleLeft(a, 1 * kSec) == -1, "in the zone but not at camp: still not back");
        noteArrival(a, false, true, 2 * kSec);
        check(settleLeft(a, 2 * kSec) == kSettleMs, "at camp: settles 30 s");
        check(settleLeft(a, 2 * kSec + kSettleMs - 1) == 1 && settleLeft(a, 2 * kSec + kSettleMs) == 0, "settled 30 s after arriving");
        noteArrival(a, false, false, 40 * kSec);
        check(settleLeft(a, 40 * kSec) == 0, "stepping out of the gather range (a puller on a pull, a chase) is not a new arrival");
        noteArrival(a, false, true, 41 * kSec);
        check(settleLeft(a, 41 * kSec) == 0, "and back in range is not either");
        noteArrival(a, true, false, 50 * kSec); // died
        check(settleLeft(a, 50 * kSec) == -1, "a death makes it away");
        noteArrival(a, true, false, 60 * kSec); // homepointed, other zone
        noteArrival(a, false, false, 61 * kSec); // zoned back in at the line
        check(settleLeft(a, 61 * kSec) == -1, "zoned back in, still walking: not back");
        noteArrival(a, false, true, 90 * kSec);
        check(settleLeft(a, 95 * kSec) == 25 * kSec, "evidence 10:14:03: back from homepoint 5 s ago, 25 s left (the R19 rest ended 1 s after)");
        settleNow(a, 96 * kSec);
        check(settleLeft(a, 96 * kSec) == 0, "the cap settles it");
        Arrival b;
        settleNow(b, 10 * kSec);
        check(settleLeft(b, 10 * kSec) == 0, "the cap settles one still on the way too");
    }

    // ---- new camp ----
    {
        check(campGathered(0, 2, 6, 5 * kSec) == 0, "2 of 6 at the new camp: not gathered");
        check(campGathered(0, 3, 6, 5 * kSec) == 5 * kSec, "3 of 6 (half): gathered now");
        check(campGathered(7 * kSec, 6, 6, 9 * kSec) == 7 * kSec, "kept once set");
        check(campGathered(0, 1, 1, 3 * kSec) == 3 * kSec && campGathered(0, 1, 0, 3 * kSec) == 3 * kSec, "a party of one gathers with itself");
        check(campGathered(0, 2, 5, 1) == 0 && campGathered(0, 3, 5, 1) == 1, "five: three is half");
        check(campLeft(0, 100 * kSec) == kNewCampSettleMs, "not gathered: the full 45 s");
        check(campLeft(10 * kSec, 10 * kSec) == 45 * kSec && campLeft(10 * kSec, 55 * kSec) == 0, "45 s after the gather");
        // Olympe: camps 10:01:24, gathered 10:01:25, pulled at once. Now the first pull waits until 10:02:10.
        check(campLeft(25 * kSec, 25 * kSec) > 0 && campLeft(25 * kSec, 70 * kSec) == 0, "evidence Olympe: no pull in the first 45 s at the new camp");
    }

    // ---- cap ----
    {
        check(readyClock(0, 5 * kSec) == 5 * kSec && readyClock(3 * kSec, 5 * kSec) == 3 * kSec, "the cap clock starts once");
        check(!readyCapped(0, 999 * kSec), "no clock: not capped");
        check(!readyCapped(1, 1 + kReadyCapMs - 1) && readyCapped(1, 1 + kReadyCapMs), "capped at 5 min");
    }

    // ---- healer dry ----
    {
        check(!healerDry(15, 9, 8), "15% MP with a Cure's worth: not dry");
        check(healerDry(14, 30, 8), "under 15%: dry");
        check(healerDry(20, 7, 8), "short of the cheapest Cure: dry");
        check(!healerDry(50, 4, 0), "no Cure known: the percent alone");
        check(healerDry(0, 0, 8), "evidence: 0% MP ('skips Cure (no MP)'): dry");
    }

    // ---- cure pacing ----
    {
        check(cureNeed(55, 90, false) == 45, "old: half the missing HP at 50% or more (Cure II at lv11 for a 45 gap)");
        check(cureNeed(40, 100, false) == 70, "old: 70% of it below 50%");
        check(cureNeed(55, 90, true) == 1, "paced: the cheapest Cure at 50% or more");
        check(cureNeed(90, 10, true) == 1 && cureNeed(100, 0, true) == 0, "paced: a 10% gap is a Cure I");
        check(cureNeed(40, 100, true) == 70, "paced: under 50% the old choice");
        check(lowPace(true, true, 10) && lowPace(true, true, 29), "paced: switch on, the main healer, under 30");
        check(!lowPace(false, true, 10) && !lowPace(true, false, 10) && !lowPace(true, true, 30), "not paced: switch off, not the main healer, 30+");
        check(enfeebleOk(false, 0) && !enfeebleOk(true, 69) && enfeebleOk(true, 70), "paced enfeebles wait for 70% MP");
    }

    // ---- linking packs ----
    {
        check(linkRule(3, 0, 13, 20) == LinkRule::Ok, "no linker: ok");
        check(linkRule(5, 1, 13, 16) == LinkRule::Short, "five present, a linker: skipped");
        check(linkRule(4, 2, 10, 11) == LinkRule::Short, "four present: skipped");
        // S415 R24: a full party is refused only a pack over half of those present, or a mob above top - 2.
        // Olympe: six present, avg 11, top pull 16; Night_Bats lv13 with one linker (a pack of 2, 13 <= 14): taken now.
        check(linkRule(6, 1, 13, 16) == LinkRule::Ok, "R24 Olympe: a full party takes Night_Bats lv13 x2 (2 <= 3, lv13 <= lv14)");
        check(linkRule(6, 1, 12, 25) == LinkRule::Ok, "a full party avg 20 (top lv25) takes two lv12");
        check(linkRule(6, 2, 12, 25) == LinkRule::Ok, "R24: and three (3 <= 6/2): no level x count arithmetic");
        check(linkRule(6, 3, 12, 25) == LinkRule::Pack, "R24: not four (4 > 3)");
        check(linkRule(6, 2, 20, 16) == LinkRule::High, "R24: a pack above top - 2 (lv20 > lv14)");
        check(linkRule(6, 1, 14, 16) == LinkRule::Ok && linkRule(6, 1, 15, 16) == LinkRule::High, "R24: the level edge: top - 2 ok, top - 1 not");
        check(linkRule(7, 3, 5, 10) == LinkRule::Pack && linkRule(8, 3, 5, 10) == LinkRule::Ok, "R24: half of present, rounded down (7 -> 3, 8 -> 4)");
        check(linkRule(6, 3, 30, 10) == LinkRule::Pack, "R24: the pack rule comes before the level rule");
        check(linkRule(6, 1, 9, 16) == LinkRule::Ok, "R24: the old band edge (2 x lv9 = 18 > 16) no longer refuses");
        check(linkRule(5, 1, 13, 16, true) == LinkRule::Ok && linkRule(6, 5, 40, 16, true) == LinkRule::Ok, "R24: lifted: the rule is off");
        check(linkRule(7, 1, 5, 10) == LinkRule::Ok, "an alliance-sized count is a full party");
    }

    // ---- S415 R24: the link stall (item 1) ----
    {
        LinkStall st;
        check(!linkStallStep(st, false, false, 1 * kSec) && st.since == 0, "nothing refused, nothing pullable: no clock");
        check(!linkStallStep(st, false, true, 10 * kSec) && st.since == 10 * kSec, "a link skip with nothing pullable starts the clock");
        check(!linkStallStep(st, false, false, 100 * kSec) && st.since == 10 * kSec, "the refused mob briefly missing keeps the clock");
        check(!linkStallStep(st, false, true, 10 * kSec + kLinkLiftMs - 1) && !st.lifted, "not before 4 min");
        check(linkStallStep(st, false, true, 10 * kSec + kLinkLiftMs) && st.lifted, "4 min with nothing pullable: the rule lifts");
        check(!linkStallStep(st, false, true, 10 * kSec + kLinkLiftMs + 1) && st.lifted, "the lift fires once (logged once) and holds");
        check(!linkStallStep(st, true, false, 999 * kSec) && st.lifted, "a pull after the lift keeps it (until the camp moves)");
        LinkStall b;
        linkStallStep(b, false, true, 1 * kSec);
        check(!linkStallStep(b, true, false, 2 * kSec) && b.since == 0, "something pullable stops the clock");
        check(!linkStallStep(b, false, true, 3 * kSec) && !linkStallStep(b, false, true, 3 * kSec + kLinkLiftMs - 1) && !b.lifted,
              "a new clock from the next skip");
        st = LinkStall{};
        check(!st.lifted && st.since == 0, "a camp move resets the stall (caller: linkStall = {})");
    }

    // ---- S415 R24: the camp rule (item 2, item 5) ----
    {
        check(campRuleHolds(true, true, false, false), "camped, leader near: the camp rule");
        check(campRuleHolds(true, false, true, false), "R24: the leading puller 20+ y out on its pull: still the camp rule");
        check(!campRuleHolds(true, false, false, false), "a leader (not the puller) away from camp: no camp rule");
        check(!campRuleHolds(false, true, true, false), "no camp in this zone (or a city): no camp rule");
        check(!campRuleHolds(true, true, true, true), "R24: an assist order (bot.assistId) beats the camp rule");
    }

    // ---- S415 R24: the ready cap is cleared (item 3) ----
    {
        Arrival a;
        check(!noteArrival(a, true, false, 1 * kSec), "never seen and gone: not newly away");
        check(!noteArrival(a, false, true, 2 * kSec) && !a.away, "arrives: not away");
        check(!noteArrival(a, false, false, 3 * kSec), "steps out of the gather range alive: not away");
        check(noteArrival(a, true, false, 4 * kSec) && a.away, "dies: newly away (clears readyCapped)");
        check(!noteArrival(a, true, false, 5 * kSec), "still dead: not newly again");
        noteArrival(a, false, true, 6 * kSec);
        check(noteArrival(a, true, false, 7 * kSec), "homepoints after coming back: newly away again");
        settleNow(a, 8 * kSec);
        check(noteArrival(a, true, false, 9 * kSec), "a member counted settled by the cap who then dies: newly away");
        check(campMoved(true, 0.0f) && campMoved(false, 10.5f), "another zone or more than 10 y: the camp moved (clears readyCapped)");
        check(!campMoved(false, 10.0f) && !campMoved(false, 3.0f), "a nudge of 10 y or less: the same camp (cap kept)");
    }

    // ---- S415 R24: the healer-dry abort (item 4) ----
    {
        check(dryAborts(false, true, true), "a dry healer kneeling at camp ends the pull");
        check(!dryAborts(true, true, true), "R24: not on the first pull after a capped hold (would undo the cap)");
        check(!dryAborts(false, false, true), "R24: a healer that cannot rest there (beyond 6 y of camp) does not count");
        check(!dryAborts(false, true, false), "not dry: no abort");
        check(kKneelSpread == 6.0f, "the kneel spread is bot_ai.cpp's kCampSpread (6 y)");
    }

    // ---- S415 R24: the mission hold (item 6) ----
    {
        check(extendTo<std::int64_t>(0, 30) == 30, "no backoff: the hold sets the next check");
        check(extendTo<std::int64_t>(2400, 30) == 2400, "R24: a 40-min backoff is not cut back to the check gap");
        check(extendTo<std::int64_t>(20, 30) == 30, "a shorter one is pushed out");
    }

    // ---- S415 R26 items 2+5: the ready cap only on soft holds; dead and weak never waived; one clock per hold ----
    {
        check(softHold(Hold::NewCamp) && softHold(Hold::NotAtCamp) && softHold(Hold::Settling) && softHold(Hold::HealerMP) && softHold(Hold::TankHP),
              "R26: new camp, not at camp, settling, healer MP, tank HP are capped");
        check(!softHold(Hold::Dead) && !softHold(Hold::Weak) && !softHold(Hold::None), "R26: dead and weak are never capped");
        check(memberHoldCapped(MemberHold::Away, false, false), "R26: a bot away (alive, another zone): capped and waived at 5 min");
        check(!memberHoldCapped(MemberHold::Dead, false, false), "R26: a dead healer: waited on, never waived");
        check(!memberHoldCapped(MemberHold::Weak, false, false), "R26: the puller weakened: waited on, never waived");
        check(!memberHoldCapped(MemberHold::Away, false, true), "R26: a real player away: never waived");
        check(!memberHoldCapped(MemberHold::Away, true, false), "R26: a party with a real player: absent bots waited on as before R25");
        check(!memberHoldCapped(MemberHold::Dead, true, false), "R26: a party with a real player: dead members waited on");

        std::int64_t since = 0;
        std::string  key;
        const std::int64_t t0 = 50 * kSec;
        check(!readyHoldStep(since, key, "mp:Ann", t0) && since == t0, "R26: healer MP hold starts a clock");
        check(!readyHoldStep(since, key, "mp:Ann", t0 + 200 * kSec) && since == t0, "R26: same hold: the clock keeps running");
        check(!readyHoldStep(since, key, "mp:Bob", t0 + 250 * kSec) && since == t0 + 250 * kSec, "R26: another member: the clock restarts");
        check(!readyHoldStep(since, key, "hp:Bob", t0 + 260 * kSec) && since == t0 + 260 * kSec, "R26: another reason: the clock restarts");
        check(readyHoldStep(since, key, "hp:Bob", t0 + 560 * kSec), "R26: 5 min on the same hold: capped");
        // The caller zeroes the clock on an untimed (dead/weak) hold: the next timed hold starts fresh even with the same key.
        since = 0;
        check(!readyHoldStep(since, key, "hp:Bob", t0 + 600 * kSec) && since == t0 + 600 * kSec, "R26: after an untimed hold: a fresh clock");
        check(!readyHoldStep(since, key, "", t0 + 601 * kSec) && since == 0 && key.empty(), "R26: ready: clock and key cleared");
    }

    // ---- S415 R26 item 6: leaderAtCircle needs the leader at the circle, not just in its zone ----
    {
        check(!atCircle(true, false, 300.0f), "R26: leader camped in the circle's zone, far from the door: not at the circle");
        check(atCircle(true, false, kAtCircleRange), "R26: within the circle's range: at the circle");
        check(atCircle(true, true, 500.0f), "R26: inside the battlefield: at the circle");
        check(!atCircle(false, true, 0.0f), "R26: another zone: not at the circle");
        check(memberTripHeld(true, true, false, atCircle(true, false, 300.0f)), "R26: a camped member's following trip is held");
    }

    // ---- S415 R28 Part B 3: the mission hold covers the leader and a party still forming ----
    {
        TripFacts lead{ true, true, false, false, false };
        check(partyTripHeld(lead), "R28: a bot leader of a camp party (Natah, 6 members) starts no mission trip");
        check(partyTripDrops(lead, true, false), "R28: and drops the one it is walking");
        check(!partyTripDrops(lead, true, true), "R28: not inside a battlefield or an event");
        check(!partyTripDrops(lead, false, false), "R28: nothing to drop without a trip");
        auto real = lead;
        real.realPlayer = true;
        check(!partyTripHeld(real), "R28: a real player in the party: not held");
        auto loose = lead;
        loose.campParty = false;
        check(!partyTripHeld(loose), "R28: no recruit row, pull or head-out (a mission party): not held");
        TripFacts member{ false, true, false, false, false };
        check(partyTripHeld(member), "R28: a member of a forming party starts no trip");
        auto withLeadTrip = member;
        withLeadTrip.leaderTrip = true;
        check(!partyTripHeld(withLeadTrip) && !partyTripDrops(withLeadTrip, true, false), "R28: a member follows a leader on a trip (R25)");
        auto atDoor = member;
        atDoor.leaderAtCircle = true;
        check(!partyTripHeld(atDoor), "R28: a member follows a leader at its circle (R26)");
        // S415 R29 (6): a bot leader's cohort / battlefield-bound trip is kept; its members keep following it.
        TripFacts keeps = lead;
        keeps.leaderKeeps = true;
        check(!partyTripHeld(keeps) && !partyTripDrops(keeps, true, false), "R29: a cohort / battlefield leader keeps its trip");
        TripFacts follow = member;
        follow.leaderTrip = true;
        check(!partyTripDrops(follow, true, false), "R29: its members keep following it (leaderTrip)");
        TripFacts memberKeeps = member;
        memberKeeps.leaderKeeps = true;
        check(partyTripHeld(memberKeeps), "R29: leaderKeeps is the leader's own: a member with no leader trip is still held");
        // The autoCamp Pull / on-trip recruit row are left out of campParty by the caller: nothing else is a camp party.
        TripFacts pause{ true, false, false, false, false };
        check(!partyTripDrops(pause, true, false), "R29: a leader whose only Pull was made on its trip: not a camp party, trip kept");
        // S415 R29 (7): split mode, members on another process.
        TripFacts remote = member;
        remote.remoteUnseen = true;
        check(!partyTripHeld(remote) && !partyTripDrops(remote, true, false), "R29: split, a member listed elsewhere: exempt (keeps its trip)");
        TripFacts remoteLead = lead;
        remoteLead.remoteUnseen = true;
        check(!partyTripDrops(remoteLead, true, false), "R29: split, the leader with a member elsewhere: exempt");
        check(partyTripDrops(member, true, false), "R28: a member's own trip in a camp party is dropped");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
