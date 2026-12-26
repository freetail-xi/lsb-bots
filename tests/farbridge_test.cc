// FAR_ROAD_BRIDGES fix: the logged dead end arms the bridge, the ground check can refuse it,
// dry-run does not walk, and the crossing walks back along the samples instead of snapping.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/farbridge_test.cc -o /tmp/farbridge_test && /tmp/farbridge_test

#include "bot_road_bridges.h"
#include "bot_stall.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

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

auto near(const float a, const float b) -> bool
{
    return std::fabs(a - b) <= 0.001f;
}

auto span(const bots::RoadVec& a, const bots::RoadVec& b) -> float
{
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

auto viewOk() -> bots::RoadBridgeView
{
    bots::RoadBridgeView v;
    v.bridgesOn = true;
    v.zoneOk    = true;
    v.hopOk     = true;
    v.lineOk    = true;
    return v;
}

} // namespace

int main()
{
    using namespace bots;

    check(roadBridgeCount() == 1, "one gap until another zone is measured");
    const auto* meriph = roadBridgeFor(kRoadBridgeMeriph, "z3b2");
    check(meriph != nullptr, "Meriphataud z3b2");
    check(roadBridgeFor(kRoadBridgeMeriph, "z3b0") == nullptr, "z3b0 is not a forward row");
    check(roadBridgeBack(kRoadBridgeMeriph, "z3b0") == nullptr, "no reverse row: the log does not end at to");
    check(roadBridgeFor(104, "z2w2") == nullptr, "Jugner z2w2 is not a road gap");
    check(roadBridgeFor(kRoadBridgeMeriph, "z3b4") == nullptr, "another Meriphataud line");
    check(roadBridgeAt(0) == meriph, "index 0 is the row");
    check(roadBridgeAt(-1) == nullptr && roadBridgeAt(1) == nullptr, "index bounds");

    check(meriph->zone == 119, "Meriphataud is zone 119");
    check(std::string_view(meriph->zoneName) == "Meriphataud Mountains", "zone name");
    check(near(meriph->from.x, -276.9f) && near(meriph->from.y, -13.5f) && near(meriph->from.z, 171.0f), "from is the logged dead end");
    check(near(meriph->to.x, -262.6f) && near(meriph->to.y, -14.1f) && near(meriph->to.z, 266.8f), "to is the lowland mesh end");
    check(near(meriph->maxStep, 4.0f), "4 yalm steps");
    check(kRoadBridgeAt == 0.5f, "arrival is half a yalm, on the vertex");
    check(kRoadTriggerDy == 3.0f, "the trigger also limits height");
    const float gap = roadBridgeFlat(meriph->from.x, meriph->from.z, meriph->to.x, meriph->to.z);
    check(gap > 90.0f && gap < 110.0f, "the gap is about 97 yalms");
    check(std::fabs(meriph->from.y - meriph->to.y) < 1.0f, "the two ends are the same height");

    const auto basin = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->from.x, meriph->from.y, meriph->from.z, true);
    check(basin.way == RoadBridgeWay::Forward && basin.row == meriph && basin.index == 0, "partial on the logged dead end");
    const auto beside = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->from.x, meriph->from.y, meriph->from.z - kRoadBridgeNear, true);
    check(beside.way == RoadBridgeWay::Forward, "40 yalms from the dead end still bridges");
    const auto past = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->from.x, meriph->from.y, meriph->from.z - (kRoadBridgeNear + 0.1f), true);
    check(past.way == RoadBridgeWay::None, "past 40 yalms is the old partial");
    const auto liveY = roadBridgePick(kRoadBridgeMeriph, "z3b2", -276.9f, -12.9f, 171.0f, true);
    check(liveY.way == RoadBridgeWay::Forward, "the live partial y -12.9 is inside 3");
    const auto shelf = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->from.x, meriph->from.y + 3.1f, meriph->from.z, true);
    check(shelf.way == RoadBridgeWay::None, "a shelf 3.1 yalms off does not arm");
    const auto band = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->from.x, meriph->from.y + 3.0f, meriph->from.z, true);
    check(band.way == RoadBridgeWay::Forward, "3 yalms of height still arms");
    const auto oldBasin = roadBridgePick(kRoadBridgeMeriph, "z3b2", -283.2f, -13.8f, 175.0f, true);
    check(oldBasin.way == RoadBridgeWay::Forward, "the old basin sample is still within 40 of the dead end");

    const auto back = roadBridgePick(kRoadBridgeMeriph, "z3b0", meriph->to.x, meriph->to.y, meriph->to.z, true);
    check(back.way == RoadBridgeWay::None, "z3b0 at the lowland does not arm");
    const auto alreadyAcross = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->to.x, meriph->to.y, meriph->to.z, true);
    check(alreadyAcross.way == RoadBridgeWay::None, "z3b2 from the lowland does not walk back");
    const auto other = roadBridgePick(kRoadBridgeMeriph, "z3b4", meriph->to.x, meriph->to.y, meriph->to.z, true);
    check(other.way == RoadBridgeWay::None, "a partial at the lowland toward another line");

    const auto off = roadBridgePick(kRoadBridgeMeriph, "z3b2", meriph->from.x, meriph->from.y, meriph->from.z, false);
    check(off.way == RoadBridgeWay::None && off.row == nullptr, "switch off is the old partial");

    const auto logged = roadBridgePick(kRoadBridgeMeriph, "z3b2", -276.9f, -13.5f, 171.0f, true);
    check(roadBridgePlan(logged, true, false) == RoadArm::Walk, "planFarRoute arms the bridge for the logged dead end");
    check(roadBridgePlan(logged, true, true) == RoadArm::Dry, "dry-run never moves");
    check(roadBridgePlan(logged, false, false) == RoadArm::No, "a refused row is not armed");
    check(roadBridgePlan(logged, false, true) == RoadArm::No, "a refused row is not a dry walk either");
    check(roadBridgePlan(RoadBridgePick{}, true, false) == RoadArm::No, "no pick, no bridge");

    const auto one = roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 4.0f, 0.0f, 0.0f }, 4.0f);
    check(one.size() == 1 && near(one[0].x, 4.0f), "a step of maxStep is one point, the end");
    const auto two = roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 4.1f, 0.0f, 0.0f }, 4.0f);
    check(two.size() == 2, "just over maxStep splits");
    check(near(two.back().x, 4.1f) && near(two.back().y, 0.0f), "the last point is the end");
    check(span(RoadVec{ 0.0f, 0.0f, 0.0f }, two[0]) <= 4.001f && span(two[0], two[1]) <= 4.001f, "each piece is at most maxStep");
    const auto rise = roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 8.0f, 10.0f, 0.0f }, 8.0f);
    check(rise.size() == 2 && near(rise[0].y, 5.0f) && near(rise.back().y, 10.0f), "height is a blend of the two ends");
    check(roadBridgeSteps(RoadVec{ 1.0f, 2.0f, 3.0f }, RoadVec{ 1.0f, 2.0f, 3.0f }, 4.0f).empty(), "no span, no steps");
    check(roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 1.0f, 0.0f, 0.0f }, 0.0f).empty(), "a zero step is refused");
    check(roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 1.0f, 0.0f, 0.0f }, -4.0f).empty(), "a negative step is refused");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ nan, 0.0f, 0.0f }, 4.0f).empty(), "a non-finite span is refused");
    check(roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 1.0e20f, 0.0f, 0.0f }, 4.0f).empty(), "a huge span does not overflow");
    const auto cap = roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 1024.0f, 0.0f, 0.0f }, 4.0f);
    check(cap.size() == static_cast<std::size_t>(kRoadBridgeSteps), "the step cap itself is walked");
    check(roadBridgeSteps(RoadVec{ 0.0f, 0.0f, 0.0f }, RoadVec{ 1024.1f, 0.0f, 0.0f }, 4.0f).empty(), "one step past the cap is refused");

    const auto gapSteps = roadBridgeSteps(meriph->from, meriph->to, meriph->maxStep);
    check(!gapSteps.empty() && gapSteps.size() <= static_cast<std::size_t>(kRoadBridgeSteps), "the real gap splits");
    check(near(gapSteps.back().x, meriph->to.x) && near(gapSteps.back().y, meriph->to.y) && near(gapSteps.back().z, meriph->to.z), "the gap ends on the lowland point");
    bool    piecesOk = true;
    RoadVec prev     = meriph->from;
    for (const auto& pt : gapSteps)
    {
        if (span(prev, pt) > meriph->maxStep + 0.001f)
        {
            piecesOk = false;
        }
        if (pt.y < std::min(meriph->from.y, meriph->to.y) - 0.001f || pt.y > std::max(meriph->from.y, meriph->to.y) + 0.001f)
        {
            piecesOk = false;
        }
        prev = pt;
    }
    check(piecesOk, "gap steps stay within maxStep and between the two mesh heights");

    check(roadBridgeArrived(meriph->to, meriph->to), "standing on the vertex has arrived");
    RoadVec shortOf = meriph->to;
    shortOf.z -= 1.0f;
    check(!roadBridgeArrived(shortOf, meriph->to), "1 yalm short of the vertex has not arrived");
    shortOf.z = meriph->to.z - 0.4f;
    check(roadBridgeArrived(shortOf, meriph->to), "0.4 yalms is on the vertex");

    std::vector<RoadVec> issued;
    for (int i = 0; i < 10; ++i)
    {
        issued.push_back(RoadVec{ static_cast<float>(i) * 4.0f, 0.0f, 0.0f });
    }
    check(roadBridgeNextAfterClear(issued, 0, issued.size(), RoadVec{ -5.0f, 0.0f, 0.0f }) == 0, "a cleared path still starts at the first point");
    check(roadBridgeNextAfterClear(issued, 0, issued.size(), issued[2]) == 3, "points already reached are behind next");
    check(roadBridgeNextAfterClear(issued, 0, 4, issued[8]) == 4, "next does not run past the points the path was given");

    std::vector<RoadVec> samples;
    for (int i = 0; i <= 10; ++i)
    {
        samples.push_back(RoadVec{ 0.0f, -14.0f, static_cast<float>(i) * 10.0f });
    }
    const auto backMouth = roadBridgeRetreatPts(samples, RoadVec{ 0.0f, -14.0f, 20.0f });
    check(!backMouth.empty() && near(backMouth.back().z, 0.0f), "closer to the mouth, the walk back ends there");
    check(near(backMouth.front().z, 20.0f), "the walk back starts at the nearest sample");
    const auto backLand = roadBridgeRetreatPts(samples, RoadVec{ 0.0f, -14.0f, 80.0f });
    check(!backLand.empty() && near(backLand.back().z, 100.0f), "closer to the land, the walk back ends there");
    check(roadBridgeOffLine(samples.front(), samples.back(), RoadVec{ 0.0f, -14.0f, 50.0f }) < 0.01f, "on the segment is not off the line");
    check(roadBridgeOffLine(samples.front(), samples.back(), RoadVec{ 10.0f, -14.0f, 50.0f }) > kRoadCorridor, "10 yalms off the segment is outside the corridor");

    auto mouth = viewOk();
    mouth.phase     = RoadBridgePhase::Mouth;
    mouth.routeLeft = true;
    auto decided    = roadBridgeTick(mouth);
    check(decided.act == RoadBridgeAct::FollowRoute && decided.phase == RoadBridgePhase::Mouth, "approach follows the partial route");
    mouth.routeLeft = false;
    decided         = roadBridgeTick(mouth);
    check(decided.act == RoadBridgeAct::PathMouth && decided.phase == RoadBridgePhase::Mouth, "the last stretch to the mouth is a navmesh path");
    mouth.atMouth = true;
    decided       = roadBridgeTick(mouth);
    check(decided.act == RoadBridgeAct::Cross && decided.phase == RoadBridgePhase::Crossing, "on the mouth vertex the crossing starts");
    mouth.dryRun = true;
    mouth.atMouth = false;
    mouth.routeLeft = true;
    decided = roadBridgeTick(mouth);
    check(decided.act == RoadBridgeAct::Drop, "dry-run at the mouth does not walk");

    auto cross = viewOk();
    cross.phase     = RoadBridgePhase::Crossing;
    cross.elapsedMs = 1000;
    decided         = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::Cross && decided.phase == RoadBridgePhase::Crossing, "crossing follows the samples");
    cross.atLand    = true;
    cross.elapsedMs = 12'000;
    decided         = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::Crossed, "arrival inside 60 s has crossed");
    cross.atLand    = false;
    cross.elapsedMs = kRoadBridgeMs;
    decided         = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::WalkBack && decided.phase == RoadBridgePhase::Retreat, "60 s walks back along the samples");
    cross.elapsedMs = 1000;
    cross.bridgesOn = false;
    decided         = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::WalkBack, "the switch off in the gap walks back");
    cross.bridgesOn = true;
    cross.engaged   = true;
    decided         = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::Fight && decided.phase == RoadBridgePhase::Crossing, "a fight in the gap pauses the crossing");
    cross.engaged = false;
    cross.offLine = kRoadCorridor + 1.0f;
    decided       = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::Hold && decided.phase == RoadBridgePhase::Retreat, "off the samples is not a new straight path");
    cross.zoneOk = false;
    decided      = roadBridgeTick(cross);
    check(decided.act == RoadBridgeAct::Drop, "the wrong zone does not walk the gap");

    auto retreat = viewOk();
    retreat.phase        = RoadBridgePhase::Retreat;
    retreat.atRetreatEnd = true;
    decided              = roadBridgeTick(retreat);
    check(decided.act == RoadBridgeAct::BackOnMesh, "the walk back finishes on the mesh");

    check(roadBridgeSkipsStall(true, RoadBridgePhase::Crossing), "the stall clock skips a crossing");
    check(roadBridgeSkipsStall(true, RoadBridgePhase::Retreat), "the stall clock skips the walk back");
    check(!roadBridgeSkipsStall(true, RoadBridgePhase::Mouth), "the walk up to the mouth still uses the stall clock");
    check(!roadBridgeSkipsStall(false, RoadBridgePhase::Crossing), "the switch off does not skip the stall clock");
    check(roadBridgeHoldsSnaps(true, RoadBridgePhase::Crossing), "a crossing holds snaps");
    check(roadBridgeHoldsSnaps(true, RoadBridgePhase::Retreat), "the walk back holds snaps");
    check(!roadBridgeHoldsSnaps(true, RoadBridgePhase::Mouth), "the mouth is still on the mesh");

    const auto after = roadBridgeAfterCross();
    check(after.clearFarChain && after.clearFarChainBar && after.clearFarChainEnd, "crossing clears the chain");
    check(after.clearFarHop && after.clearFarPlan && after.resetProgress && after.replanSameTick, "crossing replans on the same tick");
    check(farPlanAgain(false, FarRoute::None, false, 0, 6, true), "a cleared plan is planned again");
    check(!farPlanAgain(true, FarRoute::Partial, false, 1, 6, true), "a stale partial final would not replan");

    RoadClock clock;
    clock.startedMs = 1'000;
    const auto walked = roadBridgeFoldClock(clock, 11'000, false);
    check(walked == 10'000 && clock.pausedMs == 0, "time on the crossing counts");
    const auto fought = roadBridgeFoldClock(clock, 31'000, true);
    check(fought == 10'000 && clock.pausedMs == 20'000, "a fight does not spend the 60 s");
    const auto resumed = roadBridgeFoldClock(clock, 36'000, false);
    check(resumed == 15'000 && clock.pausedMs == 20'000, "the clock resumes after the fight");
    check(roadBridgeClock(true, resumed, false) == RoadBridgeClock::Walk, "15 s after a pause is still walking");
    check(roadBridgeClock(true, kRoadBridgeMs, false) == RoadBridgeClock::Failed, "60 s with no arrival fails");
    check(roadBridgeClock(true, kRoadBridgeMs, true) == RoadBridgeClock::Crossed, "arrival on the 60 s mark crosses");

    std::vector<float> probes;
    const auto flatFloor = [&](const float x, const float probeY, const float) -> std::optional<float>
    {
        probes.push_back(probeY);
        (void)x;
        return -14.0f;
    };
    const auto flat = roadGroundCheck(RoadVec{ 0.0f, -14.0f, 0.0f }, RoadVec{ 8.0f, -14.0f, 0.0f }, flatFloor);
    check(flat.ok && flat.floors.size() == 5, "a flat floor every 2 yalms passes");
    check(near(flat.minFloor, -14.0f) && near(flat.maxFloor, -14.0f) && near(flat.worstStep, 0.0f), "flat floor min, max and step");
    check(!probes.empty() && near(probes.front(), -14.0f - kRoadFloorBand), "the probe starts a band above the line");
    check(roadBridgeDryLine("Meriphataud Mountains", "z3b2", true, flat.minFloor, flat.maxFloor, flat.worstStep, true) ==
              "bots: bridge ground Meriphataud Mountains z3b2: floor y -14.0..-14.0 step 0.0 verdict walk",
          "dry-run line");

    const auto hole = roadGroundCheck(RoadVec{ 0.0f, -14.0f, 0.0f }, RoadVec{ 8.0f, -14.0f, 0.0f }, [](const float x, const float, const float) -> std::optional<float> {
        if (x >= 4.0f)
        {
            return std::nullopt;
        }
        return -14.0f;
    });
    check(!hole.ok && hole.why == RoadGroundWhy::NoFloor && hole.floors.empty(), "a missing floor refuses the row");
    check(near(hole.failX, 4.0f), "the refusal names the sample");
    check(roadBridgeRefusedFloorLine("Meriphataud Mountains", "z3b2", hole.failX, hole.failZ) == "bots: bridge refused Meriphataud Mountains z3b2: no floor at 4.0,0.0",
          "no floor line");

    const auto drop = roadGroundCheck(RoadVec{ 0.0f, -14.0f, 0.0f }, RoadVec{ 4.0f, -14.0f, 0.0f }, [](const float x, const float, const float) -> std::optional<float> {
        if (x >= 4.0f)
        {
            return -10.0f;
        }
        return -14.0f;
    });
    check(!drop.ok && drop.why == RoadGroundWhy::NoFloor, "a floor outside the band is no floor");

    const auto step = roadGroundCheck(RoadVec{ 0.0f, -14.0f, 0.0f }, RoadVec{ 4.0f, -14.0f, 0.0f }, [](const float x, const float, const float) -> std::optional<float> {
        if (x >= 2.0f)
        {
            return -12.4f;
        }
        return -14.0f;
    });
    check(!step.ok && step.why == RoadGroundWhy::Step, "a step over 1.5 refuses the row");
    check(step.failDy > 1.5f, "the step dy is the neighbour gap");
    check(roadBridgeRefusedStepLine("Meriphataud Mountains", "z3b2", 1.6f) == "bots: bridge refused Meriphataud Mountains z3b2: step dy=1.6", "step line");

    const auto riseOk = roadGroundCheck(RoadVec{ 0.0f, -14.0f, 0.0f }, RoadVec{ 4.0f, -14.0f, 0.0f }, [](const float x, const float, const float) -> std::optional<float> {
        if (x >= 2.0f)
        {
            return -12.5f;
        }
        return -14.0f;
    });
    check(riseOk.ok && riseOk.worstStep <= kRoadStepDy, "a 1.5 step is still ground");

    check(roadGroundCheck(RoadVec{ 1.0f, 0.0f, 1.0f }, RoadVec{ 1.0f, 0.0f, 1.0f }, [](const float, const float, const float) -> std::optional<float> {
              return 0.0f;
          }).why == RoadGroundWhy::BadSpan,
          "no span is not a ground check");

    check(roadBridgeTakesLine("Nynhi", "Meriphataud Mountains", "z3b2") == "bots: Nynhi takes the bridge Meriphataud Mountains z3b2", "takes line");
    check(roadBridgeCrossedLine("Nynhi", "Meriphataud Mountains", "z3b2", 18) == "bots: Nynhi crossed the bridge Meriphataud Mountains z3b2 (18s)", "crossed line");
    check(roadBridgeFailedLine("Nynhi", "Meriphataud Mountains", "z3b2") == "bots: Nynhi bridge failed Meriphataud Mountains z3b2", "failed line");

    if (failed != 0)
    {
        std::cerr << failed << " failed of " << cases << "\n";
        return 1;
    }
    std::cout << "ok " << cases << "\n";
    return 0;
}
