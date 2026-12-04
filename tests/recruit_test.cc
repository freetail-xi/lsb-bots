// Ranking a recruit, and when a party walk's stall clock is armed.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/recruit_test.cc -o /tmp/recruit_test && /tmp/recruit_test

#include "bot_recruit.h"
#include "bot_stall.h"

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

using bots::RecruitCand;
using bots::RecruitNeed;
using bots::RecruitSeat;

auto cand(const int hops, const bool onFoot, const bool toMeet, const RecruitSeat seat, const int rank, const int level) -> RecruitCand
{
    return RecruitCand{ hops, onFoot, toMeet, seat, rank, level };
}

} // namespace

auto main() -> int
{
    check(bots::recruitRouteOk(0, false), "camp zone needs no route");
    check(!bots::recruitRouteOk(-1, false), "no route is not invited");
    check(!bots::recruitRouteOk(-1, true), "a timed guess without a line is not a route");
    check(bots::recruitRouteOk(1, true), "one zone line inside the hop cap is invited");
    check(bots::recruitRouteOk(2, true), "two zone lines inside the hop cap are invited");
    check(!bots::recruitRouteOk(1, false), "a neighbour whose walk is over MOVE_HOP_MINUTES is not invited");
    check(!bots::recruitRouteOk(3, false), "three lines over the hop cap are not invited");
    check(bots::recruitRouteOk(6, true), "a longer route inside the hop cap is invited");

    check(bots::recruitToMeet(true, false, false), "walking to the meet is heading there");
    check(!bots::recruitToMeet(false, true, false), "waiting at the meet needs MEET_FIX");
    check(bots::recruitToMeet(false, true, true), "MEET_FIX: waiting at the meet counts");
    check(!bots::recruitToMeet(false, false, true), "an idle bot elsewhere is not heading to the meet");

    check(bots::recruitRankKey(0, false) < bots::recruitRankKey(1, true), "camp before a neighbour");
    check(bots::recruitRankKey(1, true) < bots::recruitRankKey(1, false), "meet walker before an idle neighbour");
    check(bots::recruitRankKey(1, false) < bots::recruitRankKey(2, true), "one line before two");
    check(bots::recruitRankKey(2, false) < bots::recruitRankKey(5, true), "two lines before a long route");

    const RecruitNeed need{ true, true, true };
    const std::vector<RecruitCand> party = {
        cand(0, true, false, RecruitSeat::Damage, 1, 13),
        cand(1, true, false, RecruitSeat::Tank, 3, 14),
        cand(2, true, true, RecruitSeat::Healer, 2, 15),
        cand(8, false, true, RecruitSeat::Healer, 9, 15),
    };
    check(bots::pickRecruit(party, need) == 0, "camp damage before a tank one zone away");

    const std::vector<RecruitCand> band = {
        cand(1, true, false, RecruitSeat::Damage, 4, 20),
        cand(1, true, true, RecruitSeat::Damage, 4, 12),
        cand(1, true, false, RecruitSeat::Tank, 1, 11),
        cand(0, true, false, RecruitSeat::Damage, 9, 30),
    };
    // Camp damage is nearer, so the tank in the next band waits.
    check(bots::pickRecruit(band, need) == 3, "nearest band wins over a better job farther out");

    const std::vector<RecruitCand> roles = {
        cand(0, true, false, RecruitSeat::Damage, 5, 18),
        cand(0, true, true, RecruitSeat::Tank, 1, 10),
        cand(0, true, false, RecruitSeat::Healer, 2, 16),
        cand(0, true, false, RecruitSeat::Support, 1, 17),
    };
    check(bots::pickRecruit(roles, need) == 1, "tank before healer, support, and damage");
    check(bots::pickRecruit(roles, RecruitNeed{ false, true, true }) == 2, "healer once the tank seat is full");
    check(bots::pickRecruit(roles, RecruitNeed{ false, false, false }) == 0, "damage once the special seats are full");

    const std::vector<RecruitCand> meet = {
        cand(2, true, false, RecruitSeat::Healer, 2, 40),
        cand(2, true, true, RecruitSeat::Healer, 2, 12),
    };
    check(bots::pickRecruit(meet, RecruitNeed{ false, true, false }) == 1, "meet walker wins the same seat");

    const std::vector<RecruitCand> closed = {
        cand(-1, false, true, RecruitSeat::Tank, 9, 75),
        cand(4, false, true, RecruitSeat::Tank, 9, 75),
        cand(1, false, true, RecruitSeat::Tank, 9, 75),
    };
    check(bots::pickRecruit(closed, need) == -1, "no route and over the cap invite nobody");

    using bots::LeaveWhy;
    check(bots::leaveReason(LeaveWhy{ .sameJob = true, .sameRole = true, .errand = true }, "THF") == "duplicate job THF", "same job as the asker");
    check(bots::leaveReason(LeaveWhy{ .sameRole = true, .dupJob = true }, "WAR") == "same role as the asker", "asker's role outranks a duplicate job");
    check(bots::leaveReason(LeaveWhy{ .errand = true, .dupJob = true }, "MNK") == "on an errand", "errand outranks a duplicate");
    check(bots::leaveReason(LeaveWhy{ .dupJob = true, .dupRole = true }, "WAR") == "duplicate job WAR", "another member on that job");
    check(bots::leaveReason(LeaveWhy{ .dupRole = true }, "PLD") == "duplicate role", "another member on that role");
    check(bots::leaveReason(LeaveWhy{}, "WHM") == "newest", "newest is the remaining reason");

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

    if (gFailed != 0)
    {
        std::cerr << gFailed << " failed, " << gPassed << " passed\n";
        return 1;
    }
    std::cout << "ok " << gPassed << "\n";
    return 0;
}
