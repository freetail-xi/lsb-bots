// Ranking a recruit, and when a party walk's stall clock is armed.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/recruit_test.cc -o /tmp/recruit_test && /tmp/recruit_test

#include "bot_recruit.h"
#include "bot_stall.h"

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

} // namespace

auto main() -> int
{
    check(bots::recruitToMeet(true, false, false), "walking to the meet is heading there");
    check(!bots::recruitToMeet(false, true, false), "waiting at the meet needs MEET_FIX");
    check(bots::recruitToMeet(false, true, true), "MEET_FIX: waiting at the meet counts");
    check(!bots::recruitToMeet(false, false, true), "an idle bot elsewhere is not heading to the meet");

    // pickRole's tie-break (bot_module.cpp better()): rank, then the meet, then level.
    check(bots::recruitBetter(5, 3, false, true, false, true, 10, 40), "higher tank or healer rank wins before the meet");
    check(bots::recruitBetter(1, 2, true, true, false, true, 10, 40), "lower puller rank wins before the meet");
    check(bots::recruitBetter(2, 2, true, true, true, false, 12, 40), "meet walker wins a rank tie over a higher level");
    check(!bots::recruitBetter(2, 2, true, false, true, false, 12, 40), "RECRUIT_NEAR off: the meet is not asked, level decides");
    check(bots::recruitBetter(2, 2, false, true, true, true, 20, 12), "both heading to the meet: higher level");
    check(!bots::recruitBetter(2, 2, false, true, false, false, 12, 12), "a full tie keeps the one seen first");

    // Busy, non-idle, and held bots are not pulled across lines (efe05da took a crafter 3 lines out).
    check(bots::recruitFarOk(0, true, false, true), "the camp zone keeps its own gate");
    check(!bots::recruitFarOk(3, true, true, false), "a crafting bot three lines out is not invited");
    check(!bots::recruitFarOk(1, false, false, false), "a fighting or resting neighbour is not invited");
    check(!bots::recruitFarOk(1, false, true, true), "a neighbour held by its own zone's party is not invited");
    check(bots::recruitFarOk(2, false, true, false), "an idle free neighbour is invited");
    check(!bots::recruitFarOk(-1, false, true, false), "no walk inside the cap is not invited");

    // Bands: nearest first, zone id order inside, camp and unreached zones left out.
    const auto bands = bots::recruitBands({ { 140, 2 }, { 103, 1 }, { 9, -1 }, { 102, 1 }, { 105, 0 }, { 200, 5 }, { 101, 1 } });
    check(bands.size() == 3, "three bands beyond the camp");
    check(bands.size() == 3 && bands[0].hops == 1 && bands[1].hops == 2 && bands[2].hops == 5, "bands nearest first");
    check(!bands.empty() && bands[0].zones == std::vector<std::uint16_t>{ 101, 102, 103 }, "zones inside a band in id order");
    const auto again = bots::recruitBands({ { 102, 1 }, { 101, 1 }, { 103, 1 }, { 200, 5 }, { 140, 2 } });
    check(!again.empty() && again[0].zones == bands[0].zones, "the same zones in another hash order give the same band");

    // Lazy: a band that fills stops the walk; nothing farther is built.
    int built = 0;
    const int filled = bots::recruitFirstBand(bands, [&](const bots::RecruitBand& band) {
        ++built;
        return band.hops == 2;
    });
    check(filled == 2 && built == 2, "the five-line band is never built once two lines filled");
    built = 0;
    check(bots::recruitFirstBand(bands, [&](const bots::RecruitBand&) { ++built; return false; }) == -1 && built == 3, "nothing fills: -1");

    // Equal fills come out in char id order whatever order online_ had.
    struct One
    {
        std::uint32_t id;
        int           level;
    };
    std::vector<One> band{ { 9, 20 }, { 3, 20 }, { 7, 20 } };
    bots::recruitSortById(band, [](const One& one) { return one.id; });
    check(band[0].id == 3 && band[1].id == 7 && band[2].id == 9, "a band is sorted by char id");

    // Stale battle targets (efe05da called a pet's or an alliance member's fight stale).
    using bots::TargetSeen;
    check(!bots::staleTarget(TargetSeen{}), "no target is not stale");
    check(bots::staleTarget(TargetSeen{ .foe = true, .foeDead = true }), "a dead mob is stale");
    check(bots::staleTarget(TargetSeen{ .foe = true, .onNobody = true }), "a mob fighting nobody is stale");
    check(!bots::staleTarget(TargetSeen{ .foe = true, .onSelf = true }), "a mob on this bot is a fight");
    check(!bots::staleTarget(TargetSeen{ .foe = true, .onParty = true }), "a mob on a party member is a fight");
    check(!bots::staleTarget(TargetSeen{ .foe = true, .onAlliance = true }), "a mob on an alliance member is a fight");
    check(!bots::staleTarget(TargetSeen{ .foe = true, .onOurPet = true }), "a mob on our BST pet, avatar, or wyvern is a fight");
    check(bots::staleTarget(TargetSeen{ .foe = true }), "a mob on a stranger is stale");

    // R2: a stale target is cleared and the walk goes on this tick; a real fight waits.
    using bots::PauseStep;
    check(bots::pauseStep(TargetSeen{ .foe = true, .foeDead = true }) == PauseStep::ClearAndWalk, "a dead target is cleared and the walk goes on");
    check(bots::pauseStep(TargetSeen{ .foe = true, .foeDead = true, .onSelf = true }) == PauseStep::ClearAndWalk, "a dead mob still naming this bot is cleared");
    check(bots::pauseStep(TargetSeen{ .foe = true, .onNobody = true }) == PauseStep::ClearAndWalk, "a mob fighting nobody is cleared");
    check(bots::pauseStep(TargetSeen{ .foe = true }) == PauseStep::ClearAndWalk, "a mob on a stranger is cleared");
    check(bots::pauseStep(TargetSeen{ .foe = true, .onOurPet = true }) == PauseStep::Wait, "a target on our pet is kept: the walk waits");
    check(bots::pauseStep(TargetSeen{ .foe = true, .onSelf = true }) == PauseStep::Wait, "a target on this bot is kept");
    check(bots::pauseStep(TargetSeen{ .foe = true, .onParty = true }) == PauseStep::Wait, "a target on a party member is kept");
    check(bots::pauseStep(TargetSeen{ .foe = true, .onAlliance = true }) == PauseStep::Wait, "a target on an alliance member is kept");
    check(bots::pauseStep(TargetSeen{}) == PauseStep::Wait, "engaged or dead (no foe seen): the walk waits, nothing is cleared");

    // The clock restarts after routeToZone was not called for a while (a fight that skipped it).
    check(bots::stallResumeRestarts(true, 120000, 400), "a two-minute gap restarts the clock");
    check(!bots::stallResumeRestarts(true, 400, 400), "every-tick calls keep the clock");
    check(!bots::stallResumeRestarts(true, 5000, 400), "five seconds is not a gap");
    check(!bots::stallResumeRestarts(false, 120000, 400), "no clock, nothing to restart");
    check(!bots::stallResumeRestarts(true, 6000, 6000), "AWAY_THINK_EVERY 15: the normal cadence is not a gap");
    check(bots::stallResumeRestarts(true, 13000, 6000), "two missed slow thinks are a gap");

    // The empty-zone idle stand: only a live party walk, driven recently, is exempt.
    check(bots::partyWalkActive("pfollow", true, true, true, false, true), "a member walking pfollow is exempt");
    check(!bots::partyWalkActive("pfollow", true, false, true, false, true), "kicked mid-pfollow: the leftover walk stands idle");
    check(!bots::partyWalkActive("recruit", true, true, true, true, true), "a walk already in its goal zone is over");
    check(!bots::partyWalkActive("recruit", false, true, true, false, true), "an unused walk is not live");
    check(!bots::partyWalkActive("shop", true, true, true, false, true), "a shop walk is not a party walk");
    check(!bots::partyWalkActive("pfollow", true, true, true, false, false), "R2: a leftover record nobody drives stands idle");
    check(bots::walkDrivenRecently(400, 400), "driven last tick");
    check(bots::walkDrivenRecently(5000, 400), "a lagging tick or one skipped think is still recent");
    check(!bots::walkDrivenRecently(5001, 400), "past 5 s at every-tick thinking is not recent");
    check(bots::walkDrivenRecently(12000, 6000), "AWAY_THINK_EVERY 15: two slow thinks are recent");
    check(!bots::walkDrivenRecently(12001, 6000), "past two slow thinks is not recent");
    check(!bots::walkDrivenRecently(-1, 400), "a stamp from the future is not recent");

    // Step-on stays in charge once started (efe05da handed back to guardWalk past 5 yalms and paced).
    check(bots::stepOnNow(true, false, true), "a party walk at the stand steps on");
    check(bots::stepOnNow(true, true, false), "already stepping on: keeps stepping past 5 yalms from the stand");
    check(!bots::stepOnNow(true, false, false), "not at the stand yet: guardWalk walks there");
    check(!bots::stepOnNow(false, true, true), "a shop walk never steps on");

    // R2: the step-on's first tick re-bases the clock from the stand to the line, once.
    check(bots::stepOnLatches(true, false, true), "the first step-on tick latches");
    check(!bots::stepOnLatches(true, true, true), "already stepping: no second re-base");
    check(!bots::stepOnLatches(true, true, false), "stepping past the stand: no re-base");
    check(!bots::stepOnLatches(true, false, false), "not at the stand: nothing latches");
    check(!bots::stepOnLatches(false, false, true), "a shop walk never latches");
    {
        struct Pos
        {
            float x{};
        };
        struct Clock
        {
            float progressDist{};
            Pos   progressPos{};
            bool  progressHasPrev{};
            int   progressAt{};
        };
        Clock clock{ .progressDist = 4.0f, .progressPos = Pos{ 1.0f }, .progressHasPrev = true, .progressAt = 77 };
        bots::stepOnRebase(clock, 18.0f, Pos{ 2.0f });
        check(clock.progressDist == 18.0f, "re-base: distance is to the line now");
        check(clock.progressPos.x == 2.0f, "re-base: the moving spot is where the bot stands");
        check(!clock.progressHasPrev, "re-base: the previous window is dropped");
        check(clock.progressAt == 77, "re-base: time at the stand still counts");
    }

    using bots::LeaveWhy;
    check(bots::leaveReason(LeaveWhy{ .sameJob = true, .sameRole = true, .errand = true }, "THF") == "duplicate job THF", "same job as the asker");
    check(bots::leaveReason(LeaveWhy{ .sameRole = true, .dupRole = true }, "WAR") == "same role as the asker", "asker's role outranks a duplicate role");
    check(bots::leaveReason(LeaveWhy{ .errand = true, .dupRole = true }, "MNK") == "on an errand", "errand outranks a duplicate");
    check(bots::leaveReason(LeaveWhy{ .dupRole = true }, "WAR") == "duplicate role", "another member on that job or role: pickLeaver scores the role");
    check(bots::leaveReason(LeaveWhy{}, "THF") == "lowest level", "nothing else applies: lowest level (THF11 among 13s), not newest");

    check(bots::stallArms("recruit", 60), "recruit arms the stall clock");
    check(bots::stallArms("pfollow", 60), "pfollow arms the stall clock");
    check(bots::stallArms("camp", 60), "camp arms the stall clock");
    check(bots::stallArms("party", 60), "party meet arms the stall clock");
    check(bots::stallArms("starter", 60), "starter arms the stall clock");
    check(bots::stallArms("follow", 60), "follow arms the stall clock");
    check(!bots::stallArms("shop", 60), "a shop walk is not a party stall");
    check(!bots::stallArms("citizen", 60), "a citizen walk is not a party stall");
    check(!bots::stallArms("recruit", 0), "fallback 0 arms nothing");

    check(!bots::stallResets(true, true, false, false), "standing on the line is not progress");
    check(bots::stallResets(false, true, false, false), "a shop within 5 yalms has arrived");
    check(bots::stallResets(true, true, true, false), "gaining ground still resets a party walk");
    check(bots::stallResets(true, true, false, true), "walking on still resets a party walk");

    check(bots::stallDue(true, false, 60, 60), "60s on the line is due");
    check(!bots::stallDue(true, false, 59, 60), "59s is not due yet");
    check(!bots::stallDue(true, true, 60, 60), "progress cancels the due tick");
    check(!bots::stallDue(false, false, 60, 60), "an unarmed clock is not due");
    check(!bots::stallDue(true, false, 60, 0), "fallback 0 is never due");

    check(bots::stallLog(true, false), "the stall line is logged once");
    check(!bots::stallLog(true, true), "the same stall does not log again");
    check(!bots::stallLog(false, false), "a quiet tick does not log");

    // S415 R1: re-snap a far-snapped stand once near the line; one other line per stalled party trip.
    check(bots::standResnap(true, true, true, 55.0f, 60.0f), "a far-snapped stand is judged again within 60");
    check(!bots::standResnap(true, true, true, 70.0f, 60.0f), "not yet near the line");
    check(!bots::standResnap(true, true, false, 30.0f, 60.0f), "a stand snapped near the line is kept");
    check(!bots::standResnap(false, true, true, 30.0f, 60.0f), "no stand: the no-stand branch is unchanged");
    check(!bots::standResnap(true, false, true, 30.0f, 60.0f), "another line's stand is not this one");
    check(bots::stallRetryOk(true, false, true), "a party walk takes another line once");
    check(!bots::stallRetryOk(true, true, true), "only once per trip");
    check(!bots::stallRetryOk(false, false, true), "not a party walk (shop and citizen use anotherExit)");
    check(!bots::stallRetryOk(true, false, false), "no other line: the walk fails as before");

    // S415 R2: a far None is judged again near the line; the far walk's own route.
    check(bots::noStandResnap(true, true, true, 55.0f, 60.0f), "a None judged far is judged again within 60");
    check(!bots::noStandResnap(true, true, true, 500.0f, 60.0f), "not from 500 yalms");
    check(!bots::noStandResnap(true, true, false, 30.0f, 60.0f), "a None judged near is final");
    check(!bots::noStandResnap(false, true, true, 30.0f, 60.0f), "a stand is standResnap's");
    check(!bots::noStandResnap(true, false, true, 30.0f, 60.0f), "another line's None is not this one");
    {
        using bots::FarRoute;
        check(bots::farRouteKind(true, false, false, false, false, false) == FarRoute::Full, "forward reached the line");
        check(bots::farRouteKind(true, true, true, false, false, false) == FarRoute::Reverse, "forward partial, reverse reached the bot");
        check(bots::farRouteKind(false, false, true, false, false, false) == FarRoute::Reverse, "no forward path, reverse reached the bot");
        check(bots::farRouteKind(true, true, true, true, true, false) == FarRoute::Joined, "both partial, the ends joined");
        check(bots::farRouteKind(true, true, true, true, true, true) == FarRoute::Partial, "nothing joined: the forward partial");
        check(bots::farRouteKind(true, true, false, false, false, false) == FarRoute::Partial, "no reverse: the forward partial");
        check(bots::farRouteKind(false, false, false, false, false, false) == FarRoute::None, "no path at all");
        check(std::string(bots::farRouteLabel(FarRoute::Joined)) == "joined", "route label");

        struct P
        {
            float x{};
            float y{};
            float z{};
            auto operator==(const P&) const -> bool = default;
        };
        const std::vector<P> fwd{ { 10, 0, 0 }, { 20, 0, 0 } };
        const std::vector<P> mid{ { 30, 0, 5 }, { 40, 0, 5 } };
        const std::vector<P> rev{ { 90, 0, 0 }, { 60, 0, 0 }, { 45, 0, 5 } }; // from the goal (100) back toward the bot
        const P              goal{ 100, 0, 0 };
        check(bots::farRoutePoints(FarRoute::Full, fwd, mid, rev, goal) == fwd, "full: the forward path");
        check(bots::farRoutePoints(FarRoute::Partial, fwd, mid, rev, goal) == fwd, "partial: the forward path");
        check(bots::farRoutePoints(FarRoute::None, fwd, mid, rev, goal).empty(), "none: no route");
        const std::vector<P> back{ { 45, 0, 5 }, { 60, 0, 0 }, { 90, 0, 0 }, { 100, 0, 0 } };
        check(bots::farRoutePoints(FarRoute::Reverse, fwd, mid, rev, goal) == back, "reverse: walked backwards, goal last");
        const std::vector<P> joined{ { 10, 0, 0 }, { 20, 0, 0 }, { 30, 0, 5 }, { 40, 0, 5 }, { 45, 0, 5 }, { 60, 0, 0 }, { 90, 0, 0 }, { 100, 0, 0 } };
        check(bots::farRoutePoints(FarRoute::Joined, fwd, mid, rev, goal) == joined, "joined: forward, middle, reverse backwards, goal");

        const std::vector<P> route{ { 0, 0, 0 }, { 10, 0, 0 }, { 20, 0, 0 }, { 30, 0, 0 } };
        const auto resume = [&](const std::vector<P>& r, const std::size_t from, const P at, const bool fresh = false)
        {
            return bots::farRouteResume(r, from, at, 30.0f, 5.0f, fresh);
        };
        check(resume(route, 0, P{ 0, 0, 1 }) == 0, "beside the first point: that point");
        check(resume(route, 0, P{ 14, 0, 1 }) == 2, "on segment 1-2: on to 2");
        check(resume(route, 0, P{ 11, 0, 0 }) == 2, "just past 1: on to 2");
        check(resume(route, 0, P{ 9, 0, 0 }) == 1, "short of 1: to 1");
        check(resume(route, 2, P{ 0, 0, 0 }) == 2, "never behind the current leg");
        check(resume(route, 0, P{ 15, 0, 80 }) == -1, "off the route: plan again");
        check(resume(route, 0, P{ 31, 0, 0 }) == 3, "at the end: the last point");
        check(resume(route, 4, P{ 31, 0, 0 }) == -1, "past the route's end: plan again");

        // R3 finding 1: a fresh plan starts at its first point however far it is (findPath drops the start).
        const std::vector<P> far{ { 80, 0, 0 }, { 300, 0, 0 }, { 520, 0, 0 } };
        check(resume(far, 0, P{ 0, 0, 0 }, true) == 0, "fresh: the first point, no radius check");
        check(resume(far, 0, P{ 0, 0, 0 }) == -1, "not fresh, 80 yalms off: plan again");
        // ...and a long straight stretch: the bot is 150 yalms from every corner but on the segment.
        check(resume(far, 0, P{ 150, 0, 4 }) == 1, "middle of a long segment: on to its end");
        check(resume(far, 1, P{ 410, 0, 10 }) == 2, "middle of the next long segment: on to its end");

        // R3 finding 4: a later loop of a switchback overhead is not a pick; ties keep the earlier segment.
        const std::vector<P> ramp{ { 0, 0, 0 }, { 20, 0, 0 }, { 20, 5, 10 }, { 0, 10, 10 }, { 0, 15, 0 } };
        check(resume(ramp, 0, P{ 5, 0, 1 }) == 1, "bottom loop: on along the bottom");
        check(resume(ramp, 0, P{ 5, 15, 1 }) == 4, "top loop (15 up): its own segment, not the bottom");
        check(resume(ramp, 0, P{ 5, 10, 9 }) == 3, "middle floor: the segment at its height");
        const std::vector<P> twin{ { 0, 0, 0 }, { 10, 0, 0 }, { 10, 0, 10 }, { 0, 0, 10 } };
        check(resume(twin, 0, P{ 5, 0, 5 }) == 1, "equal distance to two segments: the earlier one");
        check(resume(std::vector<P>{ { 0, 0, 0 } }, 0, P{ 1, 0, 0 }) == 0, "a one-point route: that point");
        check(resume(std::vector<P>{ { 0, 0, 0 } }, 0, P{ 1, 9, 0 }) == -1, "a one-point route on another floor: plan again");

        // R3 findings 3 and 5: None / Partial plans are final for the hop; walked routes re-plan when due, capped.
        // R4: a Partial that is a chain link is followed and planned again when due (or at its end).
        check(bots::farPlanAgain(false, FarRoute::None, false, 0, 6, true), "no plan yet: plan");
        check(!bots::farPlanAgain(true, FarRoute::None, false, 1, 6, true), "none: never again on this hop");
        check(!bots::farPlanAgain(true, FarRoute::Partial, false, 1, 6, true), "partial, not a link: never again on this hop");
        check(bots::farPlanAgain(true, FarRoute::Partial, true, 1, 6, true), "partial chain link at its end: plan the next link");
        check(!bots::farPlanAgain(true, FarRoute::Partial, true, 1, 6, false), "partial chain link, not due: wait");
        check(!bots::farPlanAgain(true, FarRoute::Partial, true, 6, 6, true), "partial chain link, plan cap: no more");
        check(!bots::farPlanAgain(true, FarRoute::None, true, 1, 6, true), "none is never a link");
        check(bots::farPlanAgain(true, FarRoute::Joined, false, 1, 6, true), "joined, off the route, due: plan again");
        check(!bots::farPlanAgain(true, FarRoute::Full, false, 1, 6, false), "full, not due: wait");
        check(!bots::farPlanAgain(true, FarRoute::Reverse, false, 6, 6, true), "cap reached: no more plans");
        check(!bots::farPlanAgain(false, FarRoute::None, false, 6, 6, true), "cap reached, even unplanned");
        check(bots::farRouteFollowed(FarRoute::Partial, true) && !bots::farRouteFollowed(FarRoute::Partial, false) && bots::farRouteFollowed(FarRoute::Full, false) &&
                  !bots::farRouteFollowed(FarRoute::None, true),
              "followed kinds");

        // R4: chained partials. Each link must end `margin` closer than its bar; at most maxLinks links per hop.
        check(bots::farChainLink(0, 4, 600.0f, 871.0f, 20.0f), "first link: ends 271 closer than the start");
        check(!bots::farChainLink(0, 4, 860.0f, 871.0f, 20.0f), "first link gains only 11: final");
        check(bots::farChainLink(0, 4, 851.0f, 871.0f, 20.0f), "exactly the margin: a link");
        check(bots::farChainLink(3, 4, 100.0f, 300.0f, 20.0f), "fourth link");
        check(!bots::farChainLink(4, 4, 10.0f, 300.0f, 20.0f), "link cap reached: final");
        check(!bots::farChainLink(1, 4, 600.0f, 600.0f, 20.0f), "dead end: the new link ends where the last did");
        check(bots::farChainBar(false, false, 0.0f, 0.0f, 871.0f) == 871.0f, "no chain yet: the start's distance");
        check(bots::farChainBar(true, true, 600.0f, 871.0f, 650.0f) == 600.0f, "link end reached: the end's distance");
        check(bots::farChainBar(true, false, 600.0f, 871.0f, 700.0f) == 871.0f, "link left early: its own bar");
        check(bots::farRouteWalked(FarRoute::Reverse) && !bots::farRouteWalked(FarRoute::Partial) && !bots::farRouteWalked(FarRoute::None), "walked kinds");
    }

    if (gFailed != 0)
    {
        std::cerr << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << "ok " << gPassed << "\n";
    return 0;
}
