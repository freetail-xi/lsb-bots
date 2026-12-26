// FAR_VIAS: the cursor only moves forward, a via is passed by standing on it or crossing
// its segment, and two failures or too many aim changes end the hop.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/farvias_test.cc -o /tmp/farvias_test && /tmp/farvias_test

#include "bot_far_vias.h"
#include "bot_road_bridges.h"
#include "bot_stall.h"

#include <iostream>
#include <string>
#include <string_view>

namespace
{

int failed = 0;
int cases  = 0;

void check(const bool ok, const std::string& what)
{
    ++cases;
    if (!ok)
    {
        ++failed;
        std::cerr << "FAIL " << what << "\n";
    }
}

const bots::FarViaPoint kToy[] = {
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 100.0f },
    { 0.0f, 0.0f, 200.0f },
};

// A bend: east, then north. Crossing the corner is not "closer to a later via".
const bots::FarViaPoint kBend[] = {
    { 0.0f, 0.0f, 0.0f },
    { 100.0f, 0.0f, 0.0f },
    { 100.0f, 0.0f, 100.0f },
};

const bots::FarViaPoint kGap[] = {
    { -180.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 120.0f },
};

const bots::FarViaPoint kGapBar[] = {
    { -40.0f, 0.0f, 50.0f },
    { 40.0f, 0.0f, 50.0f },
};

const bots::FarViaRow kToyRow{ 1, "Toy", "line", "north", kToy, 3 };
const bots::FarViaRow kBendRow{ 1, "Bend", "line", "north", kBend, 3 };
const bots::FarViaRow kGapRow{ 1, "Gap", "line", "north", kGap, 2, kGapBar, 2 };

const float kLineX = -454.593f;
const float kLineY = 23.968f;
const float kLineZ = 661.763f;

auto samePoint(const bots::FarViaChoice& choice, const float x, const float y, const float z) -> bool
{
    return choice.x == x && choice.y == y && choice.z == z;
}

auto northRow() -> const bots::FarViaRow*
{
    return bots::farViaRow(119, "z3b2");
}

auto southRow() -> const bots::FarViaRow*
{
    return bots::farViaRow(119, "z3b0");
}

} // namespace

int main()
{
    using namespace bots;

    check(northRow() == &kFarViaRows[0], "north row is z3b2");
    check(southRow() == &kFarViaRows[1], "south row is z3b0");
    check(std::string_view(kFarViaRows[0].direction) == "north", "z3b2 goes north");
    check(std::string_view(kFarViaRows[1].direction) == "south", "z3b0 goes south");
    check(farViaRow(119, "z3b4") == nullptr, "Castle Oztroja line has no row");
    check(farViaRow(104, "z3b2") == nullptr, "another zone has no row");

    FarViaRun offRun;
    const auto off = farViaLook(northRow(), offRun, kLineX, kLineY, kLineZ);
    check(off.aim == FarViaAim::Today && !off.steering, "not joined is today's aim");
    check(samePoint(off, kLineX, kLineY, kLineZ), "not joined keeps the line floats");
    const auto noRow = farViaLook(nullptr, offRun, kLineX, kLineY, kLineZ);
    check(noRow.aim == FarViaAim::Today && !noRow.steering && samePoint(noRow, kLineX, kLineY, kLineZ), "no row is the line");

    FarViaRun northRun;
    const auto northJoin = farViaAdvance(northRun, *northRow(), -121.9f, -616.3f);
    const auto north     = farViaLook(northRow(), northRun, kLineX, kLineY, kLineZ);
    check(northJoin.joined && northJoin.joinIndex == 0 && !northJoin.restart, "Tahrongi entry joins the first north via");
    check(north.aim == FarViaAim::Via && north.index == 0 && north.steering, "that join is the aim");
    check(samePoint(north, kFarViaMeriphNorth[0].x, kFarViaMeriphNorth[0].y, kFarViaMeriphNorth[0].z), "that via is the table point");

    FarViaRun southRun;
    const auto southJoin = farViaAdvance(southRun, *southRow(), -454.6f, 661.8f);
    const auto south     = farViaLook(southRow(), southRun, -121.9f, -36.6f, -620.1f);
    check(southJoin.joined && southJoin.joinIndex == 0, "Sauromugue side joins the first south via");
    check(south.aim == FarViaAim::Via && south.index == 0 && south.steering, "south aim is that via");
    check(samePoint(south, kFarViaMeriphSouth[0].x, kFarViaMeriphSouth[0].y, kFarViaMeriphSouth[0].z), "south via is the table point");

    FarViaRun atLast;
    const auto onLast = farViaAdvance(atLast, *northRow(), kFarViaMeriphNorth[13].x, kFarViaMeriphNorth[13].z);
    const auto line   = farViaLook(northRow(), atLast, kLineX, kLineY, kLineZ);
    check(onLast.joined && onLast.reached && onLast.passIndex == 13 && onLast.restart, "standing on the last via passes it");
    check(line.aim == FarViaAim::Line && line.steering && line.index < 0, "the last via passed aims at the line");
    check(samePoint(line, kLineX, kLineY, kLineZ), "the line aim is the caller's floats");

    // Forward only. One evaluation passes one via, and a later nearer via does not pull the cursor back.
    FarViaRun cursor;
    const auto joined = farViaAdvance(cursor, kToyRow, 0.0f, -40.0f);
    check(joined.joined && joined.joinIndex == 0 && cursor.cursor == 0 && !joined.restart, "before the first via, the cursor stays there");
    const auto step = farViaAdvance(cursor, kToyRow, 0.0f, 50.0f);
    check(step.passed && step.byCross && !step.reached && step.restart && cursor.cursor == 1, "crossing the segment passes one via");
    check(farViaRestarts(step.restart) && !farViaRestarts(false), "only a forward pass restarts the chain and the plan cap");
    const int after = cursor.cursor;
    const auto back = farViaAdvance(cursor, kToyRow, 0.0f, -40.0f);
    check(!back.passed && cursor.cursor == after, "walking back does not move the cursor down");
    // At z 150 both via 0 and via 1 are crossed. The cursor is already 1, so one call passes only via 1.
    const auto one = farViaAdvance(cursor, kToyRow, 0.0f, 150.0f);
    check(one.passed && one.passIndex == 1 && cursor.cursor == 2, "a position past two vias advances by one");
    const auto two = farViaAdvance(cursor, kToyRow, 0.0f, 200.0f);
    check(two.reached && two.passed && cursor.cursor == 3, "standing on the last via passes it on the next evaluation");
    check(cursor.cursor >= after, "the cursor never went backward");

    FarViaRun seen;
    seen.joined   = true;
    seen.cursor   = 0;
    seen.seen     = 1u;
    const auto remembered = farViaAdvance(seen, kToyRow, 0.0f, -40.0f);
    check(remembered.passed && remembered.restart && seen.cursor == 1, "within 15 once stays passed after leaving");

    // Bend. The crow-flies rule would call a point near the corner past every earlier via.
    check(farViaCrossed(kBendRow, 0, 40.0f, -5.0f), "on the far side of the first bend via, close to its segment");
    check(!farViaCrossed(kBendRow, 1, 40.0f, -5.0f), "the same point has not crossed the corner");
    check(farViaCrossed(kBendRow, 1, 110.0f, 20.0f), "past the corner and within 60 of the next segment");
    check(!farViaCrossed(kBendRow, 0, 110.0f, 80.0f), "past the via but farther than 60 from the segment is not crossed");
    FarViaRun bend;
    bend.joined = true;
    bend.cursor = 0;
    const auto bendStep = farViaAdvance(bend, kBendRow, 40.0f, -5.0f);
    check(bendStep.passed && bend.cursor == 1, "the bend passes the via that was crossed and not the corner");
    const auto bendStay = farViaAdvance(bend, kBendRow, 40.0f, -5.0f);
    check(!bendStay.passed && bend.cursor == 1, "the corner stays the aim while the bot has not crossed it");

    const auto tooFar = farViaJoinPick(kToyRow, 300.0f, 0.0f, false);
    check(tooFar.kind == FarViaJoinKind::Defer && tooFar.dist > kFarViaJoin, "over 200 yalms does not join");
    const auto closeEnough = farViaJoinPick(kToyRow, 100.0f, 0.0f, false);
    check(closeEnough.kind == FarViaJoinKind::At && closeEnough.index == 0 && closeEnough.dist <= kFarViaJoin, "under 200 yalms joins the nearest via");
    const auto alreadyCrossed = farViaJoinPick(kToyRow, 0.0f, 30.0f, false);
    check(alreadyCrossed.kind == FarViaJoinKind::At && alreadyCrossed.index == 1, "a nearest via that is already crossed starts at the next one");
    FarViaRun east;
    const auto eastJoin = farViaAdvance(east, *northRow(), 607.0f, -450.0f);
    const auto eastAim  = farViaLook(northRow(), east, kLineX, kLineY, kLineZ);
    check(!eastJoin.joined && east.deferred && eastAim.aim == FarViaAim::Today && !eastAim.steering, "(607, -450) keeps today's line");
    const auto southCamp = farViaJoinPick(*southRow(), 403.0f, -100.0f, false);
    check(southCamp.kind == FarViaJoinKind::Defer, "(403, -100) is not on the south road");
    const auto ping = farViaJoinPick(*southRow(), 100.4f, -230.0f, false);
    check(ping.kind == FarViaJoinKind::Defer, "the south ping-pong point is not a join");

    check(farViaNearest(*northRow(), -277.0f, 171.0f).index == 10, "the ledge is still nearest to via 11 as the crow flies");
    FarViaRun ledge;
    const auto ledgeJoin = farViaAdvance(ledge, *northRow(), -277.0f, 171.0f);
    check(ledgeJoin.joined && ledgeJoin.joinIndex == 5 && ledge.cursor == 5, "the canyon ledge joins via 6 around the hole");
    check(ledge.skipped == 0 && !ledge.fallen, "joining there does not mark the earlier vias passed");
    FarViaRun ledgeLate;
    ledgeLate.joined   = true;
    ledgeLate.deferred = true;
    const auto ledgeLateJoin = farViaLateJoin(ledgeLate, *northRow(), -276.9f, 171.0f);
    check(ledgeLateJoin.joined && ledgeLateJoin.joinIndex == 5 && ledgeLate.cursor == 5, "the ledge late-joins via 6, not across the hole");
    const auto westRim = farViaJoinPick(*northRow(), -438.8f, 190.4f, true);
    check(westRim.kind == FarViaJoinKind::At && westRim.index == 11, "the west rim late join stays on via 12");
    const auto ledgeSouth = farViaJoinPick(*southRow(), -280.25f, 168.75f, false);
    check(ledgeSouth.kind == FarViaJoinKind::At && ledgeSouth.index == 7, "south of the ledge stays on via 8");
    check(farViaNearest(kGapRow, 0.0f, 30.0f).index == 1, "across the barrier is nearer as the crow flies");
    const auto around = farViaJoinPick(kGapRow, 0.0f, 30.0f, true);
    check(around.kind == FarViaJoinKind::At && around.index == 0, "the join takes the via that does not cross the barrier");

    FarViaRun pastNorth;
    const auto pastNorthJoin = farViaAdvance(pastNorth, *northRow(), -454.6f, 661.8f);
    const auto pastNorthAim  = farViaLook(northRow(), pastNorth, kLineX, kLineY, kLineZ);
    check(pastNorthJoin.joined && pastNorthJoin.joinIndex < 0 && pastNorth.cursor == northRow()->count, "past the last north via does not walk back to it");
    check(pastNorthAim.aim == FarViaAim::Line && pastNorthAim.steering && samePoint(pastNorthAim, kLineX, kLineY, kLineZ), "past the last via the aim is the zone line");
    FarViaRun pastSouth;
    const auto pastSouthJoin = farViaAdvance(pastSouth, *southRow(), -121.9f, -616.3f);
    const auto pastSouthAim  = farViaLook(southRow(), pastSouth, -121.9f, -36.6f, -620.1f);
    check(pastSouthJoin.joined && pastSouthJoin.joinIndex < 0 && pastSouth.cursor == southRow()->count, "past the last south via does not walk back to it");
    check(pastSouthAim.aim == FarViaAim::Line && pastSouthAim.steering, "past the last south via the aim is the zone line");

    // link, then two partial finals. The retry is judged from the link end, so the second skips.
    FarViaRun chained;
    chained.joined = true;
    chained.cursor = 0;
    int   plans    = 2;
    int   links    = 1;
    float chainEnd = 100.0f;
    float chainBar = 200.0f;
    const float reachedBar = farChainBar(true, true, chainEnd, chainBar, 100.0f);
    check(reachedBar == 100.0f && !farChainLink(links, 4, 100.0f, reachedBar, 20.0f), "the plan after a reached link is a final");
    const auto firstFinal = farViaNotePlan(chained, 0, 3, false, true);
    check(firstFinal.again && chained.partials == 1 && chained.cursor == 0, "link, then one final, plans the via again");
    farHopDrop(plans, links, chainEnd, chainBar, false);
    check(plans == 2 && links == 1 && chainBar == 100.0f, "the retry and a skip keep the chain and take the link end as the bar");
    const float staleBar = farChainBar(true, false, 100.0f, 200.0f, 100.0f);
    check(farChainLink(1, 4, 100.0f, staleBar, 20.0f), "the previous aim's bar would count the dead end as another link");
    const float keptBar = farChainBar(links > 0, false, chainEnd, chainBar, 100.0f);
    check(keptBar == 100.0f && !farChainLink(links, 4, 100.0f, keptBar, 20.0f), "the kept bar does not take the same dead end as a link");
    const auto secondFinal = farViaNotePlan(chained, 0, 3, false, true);
    check(secondFinal.skip && std::string_view(secondFinal.why) == "partial" && chained.cursor == 1 && !secondFinal.fallen,
          "link, final, final skips the via");
    int   latePlans = 4;
    int   lateLinks = 2;
    float lateEnd   = 80.0f;
    float lateBar   = 300.0f;
    farHopDrop(latePlans, lateLinks, lateEnd, lateBar, true);
    check(latePlans == 0 && lateLinks == 0 && lateEnd == 0.0f && lateBar == 0.0f, "a late join starts a fresh chain and plan count");

    FarViaRun late;
    late.joined   = true;
    late.deferred = true;
    const auto lateOnce = farViaLateJoin(late, kToyRow, 0.0f, 170.0f);
    check(lateOnce.joined && !late.deferred && late.lateUsed && late.cursor == 2, "a partial final joins once at the nearest via");
    FarViaRun pastToy;
    pastToy.joined   = true;
    pastToy.deferred = true;
    const auto pastToyJoin = farViaLateJoin(pastToy, kToyRow, 0.0f, 250.0f);
    const auto pastToyAim  = farViaLook(&kToyRow, pastToy, 0.0f, 0.0f, 400.0f);
    check(pastToyJoin.joined && pastToyJoin.joinIndex < 0 && pastToy.cursor == 3 && pastToyAim.aim == FarViaAim::Line,
          "a late join past the last via aims at the line");
    const auto lateAgain = farViaLateJoin(late, kToyRow, 0.0f, 10.0f);
    check(!lateAgain.joined && late.cursor == 2, "the late join is once per hop");
    FarViaRun notDeferred;
    notDeferred.joined = true;
    notDeferred.cursor = 0;
    check(!farViaLateJoin(notDeferred, kToyRow, 0.0f, 10.0f).joined, "a hop that already joined does not late-join");

    FarViaRun partials;
    partials.joined = true;
    partials.cursor = 0;
    const auto firstPartial = farViaNotePlan(partials, 0, 3, false, true);
    check(firstPartial.again && !firstPartial.skip && partials.partials == 1 && partials.cursor == 0, "one partial final plans the via again");
    const auto secondPartial = farViaNotePlan(partials, 0, 3, false, true);
    check(secondPartial.skip && std::string_view(secondPartial.why) == "partial" && partials.cursor == 1 && !secondPartial.fallen,
          "the second partial final skips that via");
    const auto kept = partials.aims;
    farViaNotePlan(partials, 1, 3, false, false);
    check(partials.partials == 0 && partials.skips == 0 && partials.aims == kept, "a real path clears the skip streak and is not an aim change");

    FarViaRun skips;
    skips.joined = true;
    skips.cursor = 0;
    const auto oneNone = farViaNotePlan(skips, 0, 3, true, false);
    check(oneNone.skip && !oneNone.fallen && skips.cursor == 1 && std::string_view(oneNone.why) == "none", "one none skips that via");
    const auto twoNone = farViaNotePlan(skips, 1, 3, true, false);
    check(twoNone.fallen && std::string_view(twoNone.offWhy) == "two skips", "two skips in a row end the hop");
    const auto fallenAim = farViaLook(northRow(), skips, kLineX, kLineY, kLineZ);
    check(fallenAim.aim == FarViaAim::Today && !fallenAim.steering && samePoint(fallenAim, kLineX, kLineY, kLineZ), "fallen is today's walk");

    FarViaRun cap;
    cap.joined = true;
    const int count = 3;
    for (int i = 0; i < count + kFarViaAimSlack; ++i)
    {
        check(!farViaBumpAim(cap, count), "aim change " + std::to_string(i + 1) + " is inside the cap");
    }
    check(farViaBumpAim(cap, count) && cap.fallen, "one more aim change than the vias plus two ends the hop");

    check(!farViaDropPending(false, true, 1, true, 2), "a finished plan is not a queued drop");
    check(farViaDropPending(true, true, 1, true, 2), "a queued plan for another via is dropped");
    check(!farViaDropPending(true, true, 1, true, 1), "a queued plan for this via is kept");
    check(farViaDropPending(true, false, -1, true, 0), "a queued plan for the line is dropped when the aim becomes a via");
    check(!farViaDropPending(true, false, -1, false, -1), "a queued plan for the line stays while the line is the aim");

    const auto aimLine = farViaAimLine("M", 0, 14, "Meriphataud Mountains", "z3b2", -194.8f, -16.5f, -519.4f);
    check(aimLine == "bots: M far via 1/14 Meriphataud Mountains z3b2 at -194.8,-16.5,-519.4", aimLine);
    const auto gotThere = farViaReachedLine("M", 0, 14, "Meriphataud Mountains", "z3b2");
    check(gotThere == "bots: M far via 1/14 Meriphataud Mountains z3b2 reached", gotThere);
    const auto wentPast = farViaPassedLine("M", 0, 14, "Meriphataud Mountains", "z3b2");
    check(wentPast == "bots: M far via 1/14 Meriphataud Mountains z3b2 passed", wentPast);
    const auto joinedLine = farViaJoinLine("M", 2, 14);
    check(joinedLine == "bots: M far via join 3/14", joinedLine);
    const auto missed = farViaSkippedLine("M", 1, 14, "Meriphataud Mountains", "z3b2", "partial");
    check(missed == "bots: M far via 2/14 Meriphataud Mountains z3b2 skipped (partial)", missed);
    const auto offLine = farViaOffLine("M", "two skips");
    check(offLine == "bots: M far vias off for this hop (two skips)", offLine);
    check(farViaRouteWhere(true, 2, 14, "z3b2") == "via 3/14", "a via plan names the via");
    check(farViaRouteWhere(false, -1, 14, "z3b2") == "zone line z3b2", "a line plan keeps the old words");

    check(farViaTableInside(), "every table via is inside the navmesh box");
    for (const auto& row : kFarViaRows)
    {
        check((row.zone == 104 || row.zone == 2 || row.count == (row.zone == 119 ? 14 : row.line == std::string_view("z320") ? 16 : 15)) && row.points != nullptr, "every row has its via count");
        for (int i = 0; i < row.count; ++i)
        {
            for (int j = i + 1; j < row.count; ++j)
            {
                const float gap = farViaFlat(row.points[i].x, row.points[i].z, row.points[j].x, row.points[j].z);
                check(gap > kFarViaPass, std::string(row.line) + " vias " + std::to_string(i) + " and " + std::to_string(j) + " are within 15");
            }
        }
    }

    // Rolanberry Fields: the road west of the central high ground.
    const auto* jeuno   = farViaRow(110, "z326");
    const auto* sauro   = farViaRow(110, "z324");
    const auto* pashhow = farViaRow(110, "z320");
    check(jeuno != nullptr && sauro != nullptr && pashhow != nullptr, "Rolanberry has rows for z326, z324 and z320");
    check(farViaRow(110, "z322") == nullptr, "another Rolanberry line has no row");
    check(!farViaZoneOn(110, true, false, true, true) && !farViaZoneOn(110, false, true, true, true) && farViaZoneOn(110, true, true, false, true), "Rolanberry needs its two switches");
    check(farViaZoneOn(119, true, false, false, true) && !farViaZoneOn(119, false, true, true, true), "Meriphataud needs FAR_VIAS alone");
    check(northRow()->goal == nullptr && !farViaOneSide(*northRow(), -454.6f, 661.8f), "the Meriphataud rows have no one-side test");

    for (const auto* row : { jeuno, sauro })
    {
        const std::string tag = row->line;
        FarViaRun         entry;
        const auto        join = farViaAdvance(entry, *row, -124.2f, -915.0f);
        check(join.joined && join.joinIndex == 0 && entry.cursor == 0, tag + ": the Pashhow entry joins the first via");
        FarViaRun  pocket;
        const auto first = farViaAdvance(pocket, *row, 64.0f, -1.4f);
        check(!first.joined && pocket.deferred && farViaLook(row, pocket, 0.0f, 0.0f, 0.0f).aim == FarViaAim::Today, tag + ": the south pocket is over 200 from the road");
        const auto late = farViaLateJoin(pocket, *row, 64.0f, -1.4f);
        check(late.joined && late.joinIndex == 6 && pocket.cursor == 6, tag + ": the south pocket late-joins via 7, on its own side");
        check(farViaBlocked(*row, 64.0f, -1.4f, row->points[8].x, row->points[8].z), tag + ": the high ground hides via 9 from the south pocket");
    }
    FarViaRun  fromJeuno;
    const auto jeunoJoin = farViaAdvance(fromJeuno, *pashhow, 332.6f, 608.0f);
    check(jeunoJoin.joined && jeunoJoin.joinIndex == 0, "the Lower Jeuno entry joins the first via toward Pashhow");
    FarViaRun  fromSauro;
    const auto sauroJoin = farViaAdvance(fromSauro, *pashhow, 376.9f, 480.0f);
    check(sauroJoin.joined && sauroJoin.joinIndex == 0, "the Sauromugue entry joins it too");

    // A trip that stays on one side of the high ground is today's walk.
    FarViaRun shortTrip;
    check(!farViaAdvance(shortTrip, *sauro, 332.6f, 608.0f).joined && shortTrip.deferred && !farViaLook(sauro, shortTrip, 0.0f, 0.0f, 0.0f).steering,
          "Lower Jeuno to Sauromugue is not steered");
    FarViaRun shortBack;
    check(!farViaAdvance(shortBack, *jeuno, 376.9f, 480.0f).joined && shortBack.deferred, "Sauromugue to Lower Jeuno is not steered");
    check(farViaJoinPick(*sauro, 250.0f, 300.0f, false).kind == FarViaJoinKind::At, "a camp north of the high ground is near the road");
    FarViaRun camp;
    check(!farViaAdvance(camp, *sauro, 250.0f, 300.0f).joined && camp.deferred, "and still walks straight to a northern line");
    const auto shortLate = farViaLateJoin(shortTrip, *sauro, 332.6f, 608.0f);
    check(shortLate.joined && shortLate.joinIndex < 0 && shortTrip.cursor == sauro->count, "its partial final aims at the line, not back down the road");
    FarViaRun southTrip;
    check(!farViaAdvance(southTrip, *pashhow, -48.0f, -500.0f).joined && southTrip.deferred, "a southern walk to Pashhow is not steered");

    // Entrances over 200 yalms from the road. The Batallia way to via 2 is proven on the server navmesh, so it joins at once.
    // Neither Crawlers' Nest landing is: their first pick stays today's walk. Landings: tests/valkurm_ghelsba_lines.h.
    FarViaRun  batallia;
    const auto batalliaJoin = farViaAdvance(batallia, *pashhow, -39.2f, 635.3f);
    check(batalliaJoin.joined && batalliaJoin.joinIndex == 1 && !batallia.deferred, "the Batallia entry joins via 2 toward Pashhow");
    FarViaRun beside;
    check(farViaAdvance(beside, *pashhow, -39.2f, 660.0f).joined, "a landing a few yalms off is still that entrance");
    FarViaRun outside;
    check(!farViaAdvance(outside, *pashhow, -39.2f, 670.0f).joined && outside.deferred, "past 30 yalms the 200-yalm limit holds");
    for (const auto* row : { jeuno, sauro })
    {
        FarViaRun north;
        check(row->entry == nullptr && !farViaAdvance(north, *row, -39.2f, 635.3f).joined && north.deferred,
              std::string(row->line) + ": Batallia to a northern line is not steered");
    }
    check(northRow()->entry == nullptr && southRow()->entry == nullptr, "Meriphataud has no such entrance");
    for (const auto* row : { jeuno, sauro })
    {
        const std::string tag = row->line;
        FarViaRun         nest;
        check(!farViaAdvance(nest, *row, -381.7f, -788.1f).joined && nest.deferred, tag + ": the Crawlers' Nest entry is over the join limit");
        const auto nestLate = farViaLateJoin(nest, *row, -381.7f, -788.1f);
        check(nestLate.joined && nestLate.joinIndex == 1, tag + ": the Crawlers' Nest entry late-joins via 2");
        FarViaRun nestWest;
        check(!farViaAdvance(nestWest, *row, -788.7f, -502.1f).joined && nestWest.deferred, tag + ": the west Crawlers' Nest entry is over the join limit");
    }

    // The stand is put off only for a far trip round the barrier.
    check(farViaBeforeStand(pashhow, 320.0f, 203.0f, 1200.0f, 60.0f), "a level camp north of the high ground takes the vias toward Pashhow");
    check(!farViaBeforeStand(pashhow, -48.0f, -500.0f, 430.0f, 60.0f), "a southern walk to Pashhow keeps its stand");
    check(!farViaBeforeStand(pashhow, 320.0f, 203.0f, 60.0f, 60.0f), "a stand judged near the line is kept");
    check(!farViaBeforeStand(northRow(), -121.9f, -616.3f, 1300.0f, 60.0f), "Meriphataud keeps its stand");
    check(!farViaBeforeStand(nullptr, 0.0f, 0.0f, 1300.0f, 60.0f), "no row keeps the stand");

    // The server's search finds no way out of the east pocket. Its plan is none, not a partial final, so nothing here joins it.
    FarViaRun east110;
    check(!farViaAdvance(east110, *pashhow, 162.8f, 10.1f).joined && east110.deferred, "the east pocket keeps today's walk to Pashhow");
    // Both whole roads: walking via to via never falls, skips or turns back.
    for (const auto* row : { jeuno, sauro, pashhow })
    {
        FarViaRun walker;
        bool      forward = true;
        farViaAdvance(walker, *row, row == pashhow ? 332.6f : -124.2f, row == pashhow ? 608.0f : -915.0f);
        for (int i = 0; i < row->count; ++i)
        {
            forward = forward && walker.cursor == i;
            farViaAdvance(walker, *row, row->points[i].x, row->points[i].z);
            if (i + 1 < row->count)
            {
                check(!farViaBlocked(*row, row->points[i].x, row->points[i].z, row->points[i + 1].x, row->points[i + 1].z),
                      std::string(row->line) + ": the road does not cross the barrier at via " + std::to_string(i + 1));
            }
        }
        check(forward && !walker.fallen && walker.cursor == row->count, std::string(row->line) + ": the whole road is walked in order");
    }

    // Jugner Forest: the road west of the raised ground. z2w2 has three roads.
    check(!farViaZoneOn(104, true, true, false, true) && !farViaZoneOn(104, false, true, true, true) && farViaZoneOn(104, true, false, true, true), "Jugner needs its two switches");
    const auto takes = [](const char* line, const float x, const float z, const FarViaPoint* points, const int via, const std::string& what) {
        const auto* row = farViaChooseRow(104, line, x, z);
        FarViaRun   run;
        const bool  joined = row != nullptr && farViaAdvance(run, *row, x, z).joined;
        check(joined && row->points == points && run.cursor == via && run.row == row && farViaRowOf(run, 104, line) == row, what);
    };
    takes("z2w2", 341.844f, 15.117f, kFarViaJugnerFromCarpenters, 0, "the z020 entry takes its own road, though a Davoi via is nearer");
    takes("z2w2", 335.0f, 30.0f, kFarViaJugnerFromCarpenters, 0, "a landing a few yalms off does too");
    takes("z2w2", -583.857f, -441.110f, kFarViaJugnerFromLaTheine, 0, "the La Theine entry takes its road");
    takes("z2w2", -239.556f, -591.281f, kFarViaJugnerFromDavoi, 0, "the Davoi entry takes its road");
    takes("z2w8", 584.034f, 558.296f, kFarViaJugnerToCarpenters, 0, "Batallia to Carpenters' Landing");
    takes("z2w0", 584.034f, 558.296f, kFarViaJugnerToLaTheine, 0, "Batallia to La Theine");
    takes("z2w2", 477.4f, 319.6f, kFarViaJugnerFromCarpenters, 1, "the raised ground joins south of the ridge, not the nearer vias past it");
    check(farViaRow(104, "z2w4") == nullptr && farViaRow(104, "z2w6") == nullptr && farViaRow(104, "z2wa") == nullptr, "the other Jugner lines have no row");
    check(farViaChooseRow(119, "z3b2", -121.9f, -616.3f) == northRow() && farViaChooseRow(110, "z320", 332.6f, 608.0f) == pashhow, "a line with one row keeps it");
    check(farViaChooseRow(104, "z3b2", 0.0f, 0.0f) == nullptr, "no row, no choice");

    // King Ranperre's Tomb arrivals walk as today, whatever the plan ends in.
    for (const char* line : { "z2w2", "z2w8", "z2w0" })
    {
        const std::string tag = line;
        const auto*       row = farViaChooseRow(104, line, -339.471f, 462.074f);
        FarViaRun         tomb;
        const auto        first = farViaAdvance(tomb, *row, -339.471f, 462.074f);
        check(!first.joined && !first.off && tomb.fallen && farViaLook(row, tomb, 1.0f, 2.0f, 3.0f).aim == FarViaAim::Today, tag + ": the Tomb landing is not steered");
        check(!farViaLateJoin(tomb, *row, 477.4f, 319.6f).joined && !farViaAdvance(tomb, *row, row->points[0].x, row->points[0].z).joined && tomb.cursor < 0,
              tag + ": and the hop is not caught later");
        check(!farViaBeforeStand(row, -339.471f, 462.074f, 900.0f, 80.0f), tag + ": and it keeps its stand");
    }
    // Trips on one side of the ridge.
    FarViaRun southSide;
    check(!farViaAdvance(southSide, *farViaChooseRow(104, "z2w0", 341.844f, 15.117f), 341.844f, 15.117f).joined && southSide.deferred, "z020 to La Theine is not steered");
    check(farViaBeforeStand(farViaRow(104, "z2w2"), 341.844f, 15.117f, 600.0f, 80.0f), "z020 to Batallia takes the vias before the stand");
    check(!farViaBeforeStand(farViaRow(104, "z2w2"), 100.0f, 400.0f, 520.0f, 80.0f), "a northern walk to Batallia keeps its stand");
    // The valley south of the barrier line is open to the Batallia road.
    for (const float x : { 420.0f, 460.0f, 540.0f })
    {
        const std::string at  = std::to_string(static_cast<int>(x));
        const auto*       row = farViaChooseRow(104, "z2w2", x, 350.0f);
        FarViaRun         valley;
        check(!farViaAdvance(valley, *row, x, 350.0f).joined && valley.deferred && !farViaBeforeStand(row, x, 350.0f, 270.0f, 80.0f), at + ": the valley to Batallia keeps today's walk");
        check(farViaJoinPick(*row, x, 350.0f, true).kind != FarViaJoinKind::Defer && row->points[farViaJoinPick(*row, x, 350.0f, true).index].z > 360.0f,
              at + ": and a late join stays north");
        const auto south = farViaJoinPick(*farViaRow(104, "z2w8"), x, 350.0f, true);
        check(south.kind == FarViaJoinKind::At && south.index <= 1, at + ": the valley to Carpenters' Landing joins from the north");
        check(farViaBeforeStand(farViaRow(104, "z2w8"), x, 350.0f, 340.0f, 80.0f), at + ": and takes the vias before the stand");
    }
    check(farViaSideZ(*farViaRow(104, "z2w2"), 477.4f, 319.6f) == 319.6f, "the raised ground is not the valley");
    check(farViaSideZ(*northRow(), 420.0f, 350.0f) == 350.0f && farViaSideZ(*pashhow, 420.0f, 350.0f) == 350.0f, "only Jugner has one");
    // The late join may change roads.
    FarViaRun moved;
    farViaAdvance(moved, *farViaChooseRow(104, "z2w2", -600.0f, -50.0f), -600.0f, -50.0f);
    check(moved.deferred && moved.row != nullptr, "far from every road waits");
    const auto* nearRow = farViaChooseRow(104, "z2w2", 477.4f, 319.6f);
    check(farViaLateJoin(moved, *nearRow, 477.4f, 319.6f).joined && moved.row == nearRow, "the late join takes the road near the bot");
    for (const auto& row : kFarViaRows)
    {
        if (row.zone != 104)
        {
            continue;
        }
        FarViaRun   walker;
        bool        forward = true;
        const float x0      = row.entry != nullptr ? row.entry->x : row.points[0].x - 1.0f;
        const float z0      = row.entry != nullptr ? row.entry->z : row.points[0].z;
        farViaAdvance(walker, row, x0, z0);
        for (int i = 0; i < row.count; ++i)
        {
            forward = forward && (walker.cursor == i || (i == 0 && walker.cursor == 1));
            farViaAdvance(walker, row, row.points[i].x, row.points[i].z);
            const auto& here = row.points[i];
            check(!farViaLeaves(row, here.x, here.z), std::string(row.line) + ": no via stands in the Tomb box");
            check(i + 1 >= row.count || !farViaBlocked(row, here.x, here.z, row.points[i + 1].x, row.points[i + 1].z), std::string(row.line) + ": the road does not cross the ridge");
        }
        check(forward && !walker.fallen && walker.cursor == row.count, std::string(row.line) + ": the whole road is walked in order");
    }

    // Carpenters' Landing: down from the San d'Oria side to z020.
    const auto* down = farViaRow(2, "z020");
    check(down != nullptr && down->count == 11 && farViaRow(2, "z022") == nullptr && farViaRow(2, "z024") == nullptr, "only z020 has a Carpenters row");
    check(!farViaZoneOn(2, true, true, true, false) && !farViaZoneOn(2, false, true, true, true) && farViaZoneOn(2, true, false, false, true), "Carpenters needs its two switches");
    FarViaRun fromSandoria;
    check(farViaAdvance(fromSandoria, *down, -479.6f, 665.4f).joined && fromSandoria.cursor == 0, "the San d'Oria entry joins the first via");
    check(farViaBeforeStand(down, -479.6f, 665.4f, 1561.0f, 80.0f), "and takes the vias before the stand");
    FarViaRun ledgeTop;
    check(!farViaAdvance(ledgeTop, *down, -57.0f, -720.0f).joined && ledgeTop.deferred, "the ledge over the line is far from the road");
    check(farViaLateJoin(ledgeTop, *down, -57.0f, -720.0f).joined && ledgeTop.cursor == 9, "its late join goes back to via 10, not over the cliff to via 11");
    FarViaRun jugnerSide;
    check(!farViaAdvance(jugnerSide, *down, 6.5f, -819.3f).joined && jugnerSide.deferred, "a start below the cliff is not steered");
    FarViaRun downhill;
    bool      inOrder = true;
    farViaAdvance(downhill, *down, -479.6f, 665.4f);
    for (int i = 0; i < down->count; ++i)
    {
        inOrder = inOrder && downhill.cursor == i;
        farViaAdvance(downhill, *down, down->points[i].x, down->points[i].z);
        check(i + 1 >= down->count || !farViaBlocked(*down, down->points[i].x, down->points[i].z, down->points[i + 1].x, down->points[i + 1].z),
              "the Carpenters road does not cross the cliff at via " + std::to_string(i + 1));
    }
    check(inOrder && !downhill.fallen && downhill.cursor == down->count, "the whole Carpenters road is walked in order");

    check(roadBridgeFor(kRoadBridgeMeriph, "z3b2") != nullptr, "the Meriphataud bridge row stays");
    check(roadBridgeDryRun(kRoadBridgeMeriph, false), "switch off scans Meriphataud");
    check(!roadBridgeDryRun(kRoadBridgeMeriph, true), "switch on skips Meriphataud in the dry-run scan");
    check(roadBridgeDryRun(104, true), "another zone is scanned with the switch on");
    check(roadBridgeDryRun(104, false), "another zone is scanned with the switch off");

    if (failed != 0)
    {
        std::cerr << failed << " failed of " << cases << "\n";
        return 1;
    }
    std::cout << "farvias_test ok (" << cases << ")\n";
    return 0;
}
