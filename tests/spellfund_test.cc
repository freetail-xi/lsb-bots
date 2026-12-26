// SPELL_FUND_KEEP: bot_spell_fund.h. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/spellfund_test.cc -o /tmp/spellfund_test && /tmp/spellfund_test

#include "bot_spell_fund.h"

#include <iostream>
#include <vector>

namespace
{

using namespace bots::spellfund;

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

// One road a planner could offer: its planner time, its zone lines on foot, and what it pays on the way.
struct Road
{
    float                seconds{};
    std::vector<PaidHop> hops;
    int                  lines{};

    [[nodiscard]] auto real() const -> float
    {
        float total = lines == 0 ? seconds : 0.0f;
        for (int i = 0; i < lines; ++i)
        {
            total += realSeconds(true, seconds / static_cast<float>(lines));
        }
        return total;
    }
};

struct Planned
{
    int at{ -1 };
    int searches{};
};

auto fastest(const std::vector<Road>& roads, const float cap, const Limits* without) -> int
{
    const auto time = [&](const Road& road) { return without != nullptr ? road.real() : road.seconds; };
    int        best = -1;
    for (std::size_t i = 0; i < roads.size(); ++i)
    {
        const bool out = without != nullptr && judge(*without, roads[i].hops).refused > 0;
        if (!out && time(roads[i]) <= cap && (best < 0 || time(roads[i]) < time(roads[static_cast<std::size_t>(best)])))
        {
            best = static_cast<int>(i);
        }
    }
    return best;
}

// The two searches, as resumeSearch chains them.
auto plan(Limits limits, const Why why, const float cap, const std::vector<Road>& roads, RoadFacts facts = {}) -> Planned
{
    const int first = fastest(roads, cap, nullptr);
    if (first < 0)
    {
        return { first, 1 };
    }
    const auto& road    = roads[static_cast<std::size_t>(first)];
    const auto  verdict = judge(limits, road.hops);
    if (why != Why::Saves || verdict.refused == 0)
    {
        return { first, 1 };
    }
    limits.ferryOk = verdict.dearer;
    facts.paidSec  = road.real();
    const int free = fastest(roads, roadLimit(facts), &limits);
    return { free >= 0 ? free : first, 2 };
}

constexpr float kMin = 60.0f;

auto saver(const std::uint32_t spare) -> Limits
{
    Limits l;
    l.saves = true;
    l.spare = spare;
    l.purse = spare + 692;
    return l;
}

auto capped(const std::uint32_t purse) -> Limits
{
    Limits l;
    l.halfPurse = true;
    l.purse     = purse;
    return l;
}

void searches()
{
    constexpr float cap = 30 * kMin;
    const Road      walk{ 15 * kMin, {} };
    const Road      warp{ 2 * kMin, { { false, 500 } } };
    const Road      ferry{ 14 * kMin, { { true, 100 } } };
    const auto      at = [&](const Limits& l, const std::vector<Road>& roads) { return plan(l, Why::Saves, cap, roads).at; };

    check(at(saver(0), { warp, walk }) == 1, "a saver walks the free road");
    check(at({}, { warp, walk }) == 0 && plan({}, Why::Saves, cap, { warp, walk }).searches == 1, "a bot without a limit pays, in one search");
    check(at(saver(500), { warp, walk }) == 0, "gil above the price of the spell is not savings");
    check(at(saver(499), { warp, walk }) == 1, "one gil short of that, it walks");
    check(at(saver(0), { warp }) == 0, "no free road: it pays");
    const auto meet = [&](const float seconds) { return plan(saver(0), Why::Saves, cap, { warp, { seconds, {} } }, { .meet = true }).at; };
    check(meet(17 * kMin) == 1 && meet(17 * kMin + 1) == 0, "to a meet 15 minutes longer and not a second more");

    // Real time: 3 lines are 30 minutes, whatever the planner says.
    const Road three{ 9 * kMin, {}, 3 };
    const Road four{ 12 * kMin, {}, 4 };
    check(realSeconds(true, 3 * kMin) == 10 * kMin && realSeconds(true, 12 * kMin) == 12 * kMin && realSeconds(false, 3 * kMin) == 3 * kMin,
          "a line on foot counts 10 minutes or more, a ride the planner's time");
    check(at(saver(0), { warp, three }) == 1 && at(saver(0), { warp, four }) == 0, "alone: 30 minutes longer, so 3 lines against a warp and not 4");
    check(plan(saver(0), Why::Saves, cap, { warp, three }, { .walkSec = 29 * kMin }).at == 0, "nor past the walk's own clock");
    check(at(saver(0), { { 4 * kMin, { { false, 500 } }, 1 }, four }) == 1, "lines after the warp count for the paid road too");
    check(at(saver(0), { warp, ferry }) == 1, "the ferry before a dearer hop");
    check(at(saver(0), { ferry, walk }) == 1, "a free road beats the ferry");
    check(at(saver(0), { ferry }) == 0, "a ferry with no other way");
    check(plan(saver(0), Why::Saves, cap, {}).searches == 1, "an unreachable goal costs one search");
    check(plan(saver(0), Why::Saves, cap, { warp }).searches == 2, "never a third search");

    // Review 1: QUEST_TRIPS prices a mission trip against 90 minutes.
    const Road outpost{ 5 * kMin, { { false, 100 } } };
    check(plan(saver(0), Why::Saves, 90 * kMin, { outpost, { 72 * kMin, {}, 18 } }).at == 0, "a 72 minute walk does not save a 100 gil outpost");
    check(plan(saver(0), Why::RoadFailed, cap, { warp, walk }).at == 0, "after a failed free road it pays");
}

void purseCap()
{
    constexpr float cap = 30 * kMin;
    const Road      walk{ 15 * kMin, {} };
    const Road      guide{ 2 * kMin, { { false, 1000 } } };
    const Road      home{ 2 * kMin, { { false, 80 } } };
    const auto      at = [&](const std::uint32_t purse, const std::vector<Road>& roads, const Why why = Why::Saves) { return plan(capped(purse), why, cap, roads).at; };

    check(at(1100, { guide, walk }) == 1, "a 1,000 gil guide with 1,100 gil: it walks");
    check(at(1100, { guide }) == 0 && at(1100, { guide, { 18 * kMin, {}, 5 } }) == 0, "unless no road is near enough");
    check(at(300, { home, walk }) == 0, "an 80 gil home point with 300: it pays");
    check(at(2000, { guide, walk }) == 0 && at(1999, { guide, walk }) == 1, "half the purse is allowed");
    check(at(1100, { guide, walk }, Why::Player) == 0, "with a real player it pays");
    check(at(110, { { 14 * kMin, { { true, 100 } } }, walk }) == 0, "a ferry is not capped");
    // Per hop, from what is left: 100 of 300, then 150 of 200.
    check(judge(capped(300), std::vector<PaidHop>{ { false, 100 }, { false, 150 } }).refused == 150, "the second hop is judged by what the first left");
    check(judge(capped(1000), std::vector<PaidHop>{ { false, 400 }, { false, 300 } }).refused == 0, "two hops may cost over half together");
}

void failedRoads()
{
    FailedRoads rows;
    rows.note(100, 1000);
    rows.note(101, 2000);
    check(rows.lately(100, 1000 + kFailedMs - 1) && !rows.lately(100, 1000 + kFailedMs), "a failed free road counts an hour");
    check(rows.lately(101, 3000) && !rows.lately(102, 3000), "for each goal of its own");
    rows.note(102, 1000 + kFailedMs);
    check(rows.at.size() == 2, "old rows go");
}

void exceptions()
{
    TripFacts f;
    f.label = "mission";
    check(exempt(f) == Why::Saves, "a trip of its own saves");
    f.roadFailed = true;
    check(exempt(f) == Why::RoadFailed, "the free road failed before");
    f.stuck = true;
    check(exempt(f) == Why::Stuck, "a stuck bot pays");
    f         = {};
    f.label   = "party";
    check(exempt(f) == Why::Saves, "nobody waits for a bot on its way to a meet");
    f.label = "camp";
    check(exempt(f) == Why::NoClock, "a camp walk without a party has no clock");
    f.inParty = true;
    check(exempt(f) == Why::NoClock, "nor has a party that cannot be seen whole");
    f.clockKnown = true;
    check(exempt(f) == Why::NoTime, "a clock that ran out");
    f.leftMs = 1;
    check(exempt(f) == Why::Saves, "with time left it saves");
    f.needed = true;
    check(exempt(f) == Why::Needed, "a camp that waits for its leader");
    f.label = "hunt help";
    check(exempt(f) == Why::NoClock, "a help trip");
    f.label  = "camp";
    f.player = true;
    check(exempt(f) == Why::Player, "a real player in the party");

    bool labels = true;
    for (const auto* what : { "party", "pfollow", "follow", "camp", "recruit", "hunt help", "subhelp", "kazham" })
    {
        labels = labels && partyLabel(what);
    }
    for (const auto* what : { "mission", "shop", "farm", "solo", "bazaar", "fish", "craft", "starter", "bag", "home" })
    {
        labels = labels && !partyLabel(what);
    }
    check(labels, "which trips are for a party");
}

// The road a party trip takes: 1 the free one, 0 the paid one.
auto partyRoad(const ClockFacts& clock, const float freeSeconds) -> int
{
    return freeSeconds <= roadLimit({ .paidSec = 2 * kMin, .partySec = static_cast<float>(clockLeftMs(clock)) / 1000.0f }) ? 1 : 0;
}

void partyClocks()
{
    constexpr std::int64_t min = 60'000;
    ClockFacts             f;
    check(clockLeftMs(f) == 15 * min, "a member is dropped after 15 minutes apart");
    check(partyRoad(f, 15 * kMin) == 1 && partyRoad(f, 15 * kMin + 1) == 0, "the road may fill them");
    f.apartMs = 10 * min;
    check(partyRoad(f, 5 * kMin) == 1 && partyRoad(f, 5 * kMin + 1) == 0, "after 10 of them, 5 are left to walk");
    f.apartMs = 16 * min;
    check(clockLeftMs(f) == 0, "never under zero");

    f            = {};
    f.walk       = true;
    f.walkLeftMs = 10 * min;
    check(partyRoad(f, 10 * kMin) == 1 && partyRoad(f, 10 * kMin + 1) == 0, "the way back after a death has 10");
    f.walkLeftMs = 25 * min;
    check(clockLeftMs(f) == 15 * min, "a head-out's 25 do not stretch a member's 15");
    f.tooFew   = true;
    f.tooFewMs = 12 * min;
    check(clockLeftMs(f) == 8 * min, "too few at camp: what is left of 20");

    f        = {};
    f.leader = true;
    f.odd    = true;
    f.oddMs  = 5 * min;
    check(clockLeftMs(f) == 25 * min, "a late leader has 30");
    check(partyRoad(f, 25 * kMin) == 1 && partyRoad(f, 25 * kMin + 1) == 0, "all of it for the road");
    f.walk       = true;
    f.walkLeftMs = 6 * min;
    check(clockLeftMs(f) == 6 * min, "and its own walk ends first");

    // The review's case: the planner says 10 minutes, it takes 30, and the party waits 15.
    const std::vector<Road> roads{ { 2 * kMin, { { false, 500 } } }, { 10 * kMin, {}, 3 } };
    check(plan(saver(0), Why::Saves, 30 * kMin, roads, { .partySec = 15 * kMin }).at == 0, "planner 10, really 30, clock 15: it pays");
    check(plan(saver(0), Why::Saves, 30 * kMin, roads, { .partySec = 30 * kMin }).at == 1, "clock 30: it walks");

    check(leaderNeeded(true, true, 2, true) && leaderNeeded(true, true, 5, false), "a leader with 2 at camp, or without PARTY_COHESION, pays");
    check(!leaderNeeded(true, true, 3, true) && !leaderNeeded(false, true, 0, false) && !leaderNeeded(true, false, 0, false), "3 at camp, a member, no camp: not");
}

void savings()
{
    Goals g;
    g.floor = 10;
    check(need(g) == 0, "nothing to save for");
    g.cureIi = true;
    check(need(g) == 692 && goalName(g) == "Cure II", "Cure II without fame, above the floor");
    g.sleep = true;
    check(need(g) == 692 + 3125 && goalName(g) == "Cure II and Sleep", "a red mage at 25 saves for both");
    g.cureIi = false;
    check(need(g) == 3125 && goalName(g) == "Sleep", "Sleep and the gil that stays after it");
}

} // namespace

int main()
{
    searches();
    exceptions();
    savings();
    partyClocks();
    purseCap();
    failedRoads();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
