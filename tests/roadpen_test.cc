// PARTY_CAMP_ROAD_FIX (bot_road_pen.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/roadpen_test.cc -o /tmp/roadpen_test && /tmp/roadpen_test

#include "bot_road_pen.h"
#include "bot_stall.h"

#include <cstdint>
#include <iostream>
#include <string_view>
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

namespace roadpen = bots::roadpen;

struct Rows
{
    bots::LineStall all;
    bots::LineStall party;
};

// The bot_route.cpp noteLineStall pattern: the all-walk row always, the party row when feedsPartyRow says so.
void stall(Rows& rows, const bool on, const std::string_view trip, const std::int64_t ms)
{
    bots::lineStallAdd(rows.all, ms);
    if (roadpen::feedsPartyRow(on, trip))
    {
        bots::lineStallAdd(rows.party, ms);
    }
}

// noteLineCross: any crossing pays back the all-walk row, a party-type walk's the party row too.
void cross(Rows& rows, const std::string_view trip, const std::int64_t ms)
{
    bots::lineStallCross(rows.all, ms);
    if (!roadpen::paysPartyRow(true, trip))
    {
        return;
    }
    if (rows.party.atMs != 0 || rows.party.score > 0.0f)
    {
        bots::lineStallCross(rows.party, ms);
    }
}

// recruitRoadBlocked's test for one toward line: closed when the penalty it reads is above 0.
auto closed(const Rows& rows, const bool on, const std::int64_t ms) -> bool
{
    const float all = bots::lineStallPenaltyAt(rows.all, ms);
    const float pty = bots::lineStallPenaltyAt(rows.party, ms);
    return roadpen::campLinePenalty(on, all, pty) > 0.0f;
}

constexpr std::int64_t kMin = 60'000;

// 41.5.93 z324 (Rolanberry -> Sauromugue), 19:06-19:25: 12 stalls counted, last trips mission, farm, farm, farm.
auto z324(const bool on) -> Rows
{
    Rows                   rows;
    const std::string_view trips[] = { "mission", "farm", "farm", "solo", "farm", "citizen" };
    for (int i = 0; i < 12; ++i)
    {
        stall(rows, on, trips[i % 6], 1'000 * kMin + i * 2 * kMin);
    }
    return rows;
}

} // namespace

int main()
{
    // Labels: the party-type walks (partylocal::partyTypeTrip) feed the party row; the rest do not.
    for (const auto* trip : { "party", "pfollow", "follow", "camp", "recruit" })
    {
        check(roadpen::partyRoadTrip(trip), "party-type label feeds the party row");
    }
    for (const auto* trip : { "farm", "solo", "mission", "citizen", "starter", "shop", "" })
    {
        check(!roadpen::partyRoadTrip(trip), "non-party label does not feed the party row");
    }
    check(!roadpen::feedsPartyRow(false, "camp"), "off: even a camp stall leaves the party row empty");
    check(roadpen::feedsPartyRow(true, "camp"), "on: a camp stall feeds the party row");

    // Round 2: the recruit/invite gate reads the party row too (41.5.94: invite refusals 6 -> 46/h on the all-walk row).
    check(roadpen::partyRowJudges(true, true), "on: the camp pick reads the party row");
    check(roadpen::partyRowJudges(true, false), "on: the invite gate reads the party row");
    check(!roadpen::partyRowJudges(false, true) && !roadpen::partyRowJudges(false, false), "off: neither reads it");

    const std::int64_t at = 1'000 * kMin + 32 * kMin; // ten minutes after the last stall
    {
        // Off: the replay is as before: the camp pick sees z324 closed (the 41.5.93 skip lines).
        const auto rows = z324(false);
        check(closed(rows, false, at), "off: farm/mission stalls close the camp road (old rule kept)");
        check(bots::lineStallPenaltyAt(rows.party, at) == 0.0f, "off: party row stays empty");
    }
    {
        // On: the planner's row is the same, the camp pick's row is empty: the road stays open.
        const auto on  = z324(true);
        const auto off = z324(false);
        check(bots::lineStallPenaltyAt(on.all, at) == bots::lineStallPenaltyAt(off.all, at), "on: the all-walk row is unchanged");
        check(bots::lineStallPenaltyAt(on.all, at) > 0.0f, "on: the line is still penalised for the planner");
        check(!closed(on, true, at), "on: farm/mission stalls do not close a party camp road");
    }
    {
        // On: party walks stalling there still close it (two stalls: the first is free).
        Rows rows = z324(true);
        stall(rows, true, "camp", at - 5 * kMin);
        check(!closed(rows, true, at), "on: one camp stall is free");
        stall(rows, true, "camp", at - 4 * kMin);
        check(closed(rows, true, at), "on: two camp stalls close the camp road");
        // The party row decays like the all-walk row (30 min half-life).
        check(!closed(rows, true, at + 120 * kMin), "on: the party row decays away");
        // Crossings pay it back.
        Rows crossed = rows;
        cross(crossed, "camp", at);
        cross(crossed, "pfollow", at);
        check(!closed(crossed, true, at), "on: two party crossings reopen it");
        Rows soloed = rows;
        for (int i = 0; i < 10; ++i)
        {
            cross(soloed, i % 2 == 0 ? "farm" : "mission", at);
        }
        check(closed(soloed, true, at), "on: farm and mission crossings do not reopen it");
        check(!roadpen::paysPartyRow(false, "camp"), "off: no crossing touches the party row");
        // Nobody crosses: the row still clears by decay, also after a whole party stalled there twice.
        Rows many = z324(true);
        for (int i = 0; i < 12; ++i)
        {
            stall(many, true, "pfollow", at);
        }
        check(closed(many, true, at + 60 * kMin), "on: 12 party stalls still close it an hour later");
        check(!closed(many, true, at + 120 * kMin), "on: 12 party stalls clear by decay within 2 h");
    }
    {
        // keptSayDue: once per leader and zone per 30 min.
        check(roadpen::keptSayDue(0, 5), "kept line: first time said");
        check(!roadpen::keptSayDue(10 * kMin, 39 * kMin), "kept line: not again inside 30 min");
        check(roadpen::keptSayDue(10 * kMin, 40 * kMin), "kept line: said again after 30 min");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
