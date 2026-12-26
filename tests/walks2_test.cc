// WALKS2: the far-member rule (bot_party_ready.h farMemberFree), the via stop (bot_stall.h viaStop) with the 41.5.38
// "can't reach the camp point" lines replayed against it, why StuckSpots repeated points (bot_camp_reach.h), and the
// dead line's two faces with UNBLOCK_GRANTS (bot_party_local.h deadLineClosed / deadLineWarps). Not part of the xi_map
// build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/walks2_test.cc -o /tmp/walks2_test && /tmp/walks2_test

#include "bot_camp_reach.h"
#include "bot_party_local.h"
#include "bot_party_ready.h"
#include "bot_stall.h"

#include <cmath>
#include <cstdint>
#include <iostream>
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

struct Pt
{
    float x{};
    float z{};
};

auto flat(const Pt& a, const Pt& b) -> float
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

// One "can't reach the camp point G ...: tries the next one at N (o yalms away)" line, with d = the distance the line
// before it gave for G (the walk that was then given up on).
struct Step
{
    float d{};
    Pt    goal;
    Pt    next;
    float o{};
};

// bot_ai.cpp: kHeadOutNear (a raw camp point's stand) and moveToward's path distance (within * 0.75). kViaFrom is
// bot_stall.h's (the one viaFor reads).
constexpr float kHeadOutNear = 30.0f;
constexpr float kCampPath    = kHeadOutNear * 0.75f;
using bots::kViaFrom;
constexpr float kViaSide     = 12.0f;

} // namespace

int main()
{
    using namespace bots;

    // ---- A. PULL_WITHOUT_FAR ----
    {
        using partyready::farMemberFree;
        using partyready::MemberHold;
        // Fix round, items 6 to 8.
        using partyready::farCounts;
        using partyready::farDeadFree;
        using partyready::farHealerCounts;
        check(farDeadFree(true, true, true, 5, true), "A fix 6: a far bot member dead in another zone does not hold a 5-bot camp with a healer");
        check(!farDeadFree(true, false, true, 5, true), "A fix 6: dead in the camp zone: the untimed hold stays");
        // The switch-off call (first argument false) was removed with PULL_WITHOUT_FAR. Production always passes true.
        check(!farDeadFree(true, true, partyready::memberHoldCapped(MemberHold::Away, true, false), 5, true) &&
                  !farDeadFree(true, true, partyready::memberHoldCapped(MemberHold::Away, false, true), 5, true),
              "A fix 6: a real player's party, and a dead real member: the untimed hold stays");
        check(!farDeadFree(true, true, true, 3, true) && !farDeadFree(true, true, true, 5, false), "A fix 6: fewer than 4 at camp or no healer there: the hold stays");
        check(farHealerCounts(true, false, true) && farHealerCounts(false, true, true), "A fix 7: the chosen healer, or a WHM / RDM / SCH");
        check(!farHealerCounts(false, false, true), "A fix 7: a PLD (or any other job with MP) that is not the chosen healer is not the healer at camp");
        check(!farHealerCounts(true, true, false), "A fix 7: no MP pool, no healer");
        check(farCounts(true, true) && !farCounts(true, false) && !farCounts(false, true), "A fix 8: only a bot standing at camp counts (no trust)");
        check(farMemberFree(true, MemberHold::Away, true, 5, true), "A: Yajhi, 5 at camp with a healer: Torgar in another zone does not hold the pull");
        check(farMemberFree(true, MemberHold::Away, true, 4, true), "A: 4 at camp with a healer is enough");
        check(!farMemberFree(true, MemberHold::Away, true, 3, true), "A: 3 at camp: the away hold stays");
        check(!farMemberFree(true, MemberHold::Away, true, 5, false), "A: no healer at camp: the away hold stays (the far member may be the healer)");
        // The switch-off call (first argument false) was removed with PULL_WITHOUT_FAR. Production always passes true.
        check(!farMemberFree(true, MemberHold::Dead, true, 6, true) && !farMemberFree(true, MemberHold::Weak, true, 6, true),
              "A: a dead or weakened member is waited on as before");
        check(!farMemberFree(true, MemberHold::Away, partyready::memberHoldCapped(MemberHold::Away, true, false), 6, true) &&
                  !farMemberFree(true, MemberHold::Away, partyready::memberHoldCapped(MemberHold::Away, false, true), 6, true),
              "A: a party with a real player, and a real member, wait as before (memberHoldCapped)");
        check(farMemberFree(true, MemberHold::Away, partyready::memberHoldCapped(MemberHold::Away, false, false), 4, true),
              "A: a bot member of a bot party is the case that is freed");
    }

    // ---- B. the via stop ----
    {
        // The cause: the via was asked with the walk's stop-short distance. On a camp walk that is 22.5 yalms.
        check(!viaPassedAt(kCampPath), "B cause: a path asked 22.5 short of the via ends outside the via's done range (the leader stands)");
        check(viaPassedAt(viaStop(kCampPath)), "B fix: the via is asked no further than kViaStop, inside the done range");
        check(viaPassedAt(viaStop(40.0f * 0.75f)) && viaPassedAt(viaStop(39.0f * 0.75f)), "B fix: the zone-line walk at the origin (kLineRange 40, 39) too");
        check(viaStop(0.0f) == 0.0f && viaStop(1.5f) == 1.5f && viaStop(2.0f) == 2.0f, "B: a walk that stops within kViaStop asks the via as before");
        check(viaStop(5.0f * 0.75f) == kViaStop && viaPassedAt(5.0f * 0.75f), "B: a built spot's stand (kPreyNear 5: 3.75) already passed its via: why only raw points stuck");
        // Fix round, item 9: the done test is 3D. Stopped kViaStop + slack away on the flat, the bot may stand this much
        // above or below the via and still be inside kViaDone.
        const float flatStop = kViaStop + kPathStopSlack;
        check(std::sqrt(kViaDone * kViaDone - flatStop * flatStop) > 3.0f, "B fix 9: over 3 yalms of height to spare at the via (0.3 flat at 3.5 before)");
        // Fix round, item 10: a via asked kViaAsks times without being passed is dropped.
        check(!viaSpent(0) && !viaSpent(2) && viaSpent(3) && kViaAsks == 3, "B fix 10: the 4th ask for the same via drops it");
        check(kViaFrom == 50.0f, "B fix 11: kViaFrom is the header's");

        // Where the leader stood: kCampPath + slack from the via, which is the midpoint of the walk (+ up to kViaSide
        // sideways). It stays stuck only while it is still kViaFrom or more from the goal (viaFor drops the via below it).
        const auto stoodFromGoal = [](const float d) { return d * 0.5f + kCampPath + kPathStopSlack; };
        const auto sticks        = [&](const float d) { return d >= kViaFrom && stoodFromGoal(d) >= kViaFrom; };
        // 41.5.38, every walk a "can't reach" line ended (the distance the line before it printed).
        const std::vector<float> ninizoto{ 218, 152, 107, 87, 92, 136, 118, 107, 99, 85, 116, 94 };
        const std::vector<float> thogg{ 232, 191, 135, 102, 86, 110, 124, 104, 87, 81, 73 };
        bool all = true;
        for (const auto d : ninizoto)
        {
            all = all && sticks(d);
        }
        for (const auto d : thogg)
        {
            all = all && sticks(d);
        }
        check(all, "B replay: all 23 walks that ended in \"can't reach\" were long enough to stand at their via");
        check(!sticks(49.0f), "B replay: the one walk that arrived (Ninizoto, 49 yalms, 16 s) was under kViaFrom: no via");

        // Every pair of consecutive lines (22): the line gives the leader's distance o to the next point N just after it
        // gave up on G, a walk of d. Standing stoodFromGoal(d) from G it must be between |that - GN| and that + GN from N.
        const std::vector<Step> steps{
            // Ninizoto 20:39:17 .. 20:49:22
            { 218, { 439, 174 }, { 473, 52 }, 152 },  { 152, { 473, 52 }, { 481, 105 }, 107 },  { 107, { 481, 105 }, { 484, 126 }, 87 },
            { 87, { 484, 126 }, { 504, 143 }, 92 },   { 92, { 504, 143 }, { 550, 193 }, 136 },  { 136, { 550, 193 }, { 459, 241 }, 118 },
            { 118, { 459, 241 }, { 547, 250 }, 107 }, { 107, { 547, 250 }, { 603, 201 }, 99 },  { 99, { 603, 201 }, { 609, 225 }, 85 },
            { 85, { 609, 225 }, { 439, 174 }, 116 },  { 116, { 439, 174 }, { 481, 105 }, 94 },  { 94, { 481, 105 }, { 484, 126 }, 49 },
            // Thogg 20:29:46 .. 20:39:17
            { 232, { 473, -33 }, { 525, -35 }, 191 }, { 191, { 525, -35 }, { 537, -69 }, 135 }, { 135, { 537, -69 }, { 552, -84 }, 102 },
            { 102, { 552, -84 }, { 576, -67 }, 86 },  { 86, { 576, -67 }, { 623, -61 }, 110 },  { 110, { 623, -61 }, { 667, -21 }, 124 },
            { 124, { 667, -21 }, { 686, -20 }, 104 }, { 104, { 686, -20 }, { 682, -81 }, 87 },  { 87, { 682, -81 }, { 704, -76 }, 81 },
            { 81, { 704, -76 }, { 722, -43 }, 73 },
        };
        constexpr float kSlop = 3.0f; // the lines print whole yalms; the via sits a little off the midpoint
        int             model = 0;
        int             notAt = 0;
        for (const auto& s : steps)
        {
            const float gap   = flat(s.goal, s.next);
            const float stood = stoodFromGoal(s.d);
            model += s.o <= stood + gap + kSlop && s.o >= std::fabs(stood - gap) - kSlop ? 1 : 0;
            notAt += s.o > kHeadOutNear + gap ? 1 : 0;
        }
        check(model == 22, "B replay: all 22 next-point distances fit a leader standing half the walk + 22.7 from the point it gave up on");
        check(notAt >= 12, "B replay: in 12 or more of them the leader cannot have been within the camp stand (30) of that point");
    }

    // ---- B. why StuckSpots repeated points: a ring of kStuckSpotsMax ----
    {
        using namespace campreach;
        const std::vector<Pt> given{ { 473, 303 }, { 439, 174 }, { 473, 52 },  { 481, 105 }, { 484, 126 }, { 504, 143 },
                                     { 550, 193 }, { 459, 241 }, { 547, 250 }, { 603, 201 }, { 609, 225 } };
        StuckSpots   stuck;
        std::int64_t now = 0;
        for (const auto& p : given)
        {
            now += 55 * 1000;
            stuck.note(7, 103, p.x, p.z, now);
        }
        // 20:47:34: the 12th pick was 439,174 again (given up on at 20:39:17, 8 min before; kStuckSpotMs is 30 min).
        check(kStuckSpotsMax == 8 && now < kStuckSpotMs, "B ring: 11 points in 10 minutes, all inside the 30-minute memory");
        check(!stuck.near(7, 103, 439, 174, now) && !stuck.near(7, 103, 473, 303, now) && !stuck.near(7, 103, 473, 52, now),
              "B ring: the first three are forgotten already (8 rows): 439,174 is open again");
        check(stuck.near(7, 103, 481, 105, now) && stuck.near(7, 103, 484, 126, now), "B ring: 481,105 and 484,126 are still remembered");
        stuck.note(7, 103, 439, 174, now + 58 * 1000);
        check(!stuck.near(7, 103, 481, 105, now + 58 * 1000), "B ring: the 12th note drops 481,105, the 13th pick (20:48:32)");
        stuck.note(7, 103, 481, 105, now + 108 * 1000);
        check(!stuck.near(7, 103, 484, 126, now + 108 * 1000), "B ring: the 13th note drops 484,126, the 14th pick, where it camped (20:49:38)");
    }

    // ---- C. the dead line with UNBLOCK_GRANTS ----
    {
        using namespace partylocal;
        check(deadLine(kKonschtatHighlands, "z304") && deadLineClosed(false, kKonschtatHighlands, "z304") && !deadLineWarps(false, kKonschtatHighlands, "z304"),
              "C: grants off: z304 is no plan edge and nothing is warped (as before)");
        check(!deadLineClosed(true, kKonschtatHighlands, "z304") && deadLineWarps(true, kKonschtatHighlands, "z304"),
              "C: grants on: z304 is planned, and its stalled hop is crossed");
        check(deadLineWarps(true, kKonschtatHighlands, "", 875574138u), "C: by the server's line id too");
        check(!deadLineWarps(true, kKonschtatHighlands, "z302") && !deadLineWarps(true, kKonschtatHighlands, "z300") && !deadLineClosed(false, kKonschtatHighlands, "z302"),
              "C: only this line: Konschtat's other lines are never warped, never closed");
        check(!deadLineWarps(true, kValkurmDunes, "z2v0") && !deadLineWarps(true, kValkurmDunes, "z304"), "C: only this direction: nothing leaving Valkurm");
        check(kDeadLineWhy == "Konschtat zone line unwalkable", "C: the log line's reason");
    }

    // ---- C fix round: who is crossed, and a refused crossing ----
    {
        // Item 2. JOB_FINDINGS' case: the far route's last plan is a Partial that gained nothing ("ends flat 1098.7, bar
        // 1104.6"), the bot stands at its end.
        DeadEndFacts end;
        end.farFinal = true;
        end.toFarEnd = 6.0f;
        check(deadEndReached(end), "C fix 2: at the end of a final partial far route: crossed");
        DeadEndFacts landing; // a fight or a snag at the North Gustaberg landing, 1500 yalms out: no far plan is final yet
        check(!deadEndReached(landing), "C fix 2: stalled at the landing with no finished far plan: not crossed");
        DeadEndFacts budget; // the far search is still waiting on the path budget
        budget.toFarEnd = -1.0f;
        check(!deadEndReached(budget), "C fix 2: a far search still waiting: not crossed");
        DeadEndFacts farOff;
        farOff.farFinal = true;
        farOff.toFarEnd = 300.0f; // the chain ran out of links: the plan's end is still ahead
        check(!deadEndReached(farOff), "C fix 2: a final plan whose end the bot has not reached: not crossed");
        DeadEndFacts atLine;
        atLine.nearLine = true;
        check(deadEndReached(atLine), "C fix 2: beside the line itself: crossed");
        DeadEndFacts stand;
        stand.standReached = true;
        check(deadEndReached(stand), "C fix 2: at the snapped stand (or stepping on): crossed");
        DeadEndFacts snag;
        snag.guardStuck = true;
        snag.gained     = 12.0f;
        check(!deadEndReached(snag), "C fix 2: guardWalk stuck near where the hop began: not crossed");
        snag.gained = 400.0f;
        check(deadEndReached(snag), "C fix 1/2: guardWalk stuck after walking 400 yalms toward the line: crossed");
        DeadEndFacts clock;
        clock.gained = 400.0f; // the 60 s clock, not guardWalk: ground gained alone is not evidence (a fight mid-zone)
        check(!deadEndReached(clock), "C fix 2: ground gained alone, on the no-progress clock: not crossed");

        // Item 4. A refused travel() waits and retries for 2 minutes, then the old handling, then a new wait.
        std::int64_t since = 0;
        check(deadRefusedStep(since, 1000) == DeadRefused::Wait && since == 1000, "C fix 4: the first refusal starts the wait");
        check(deadRefusedStep(since, 1000 + 60 * 1000) == DeadRefused::Wait, "C fix 4: still waiting a minute on");
        check(deadRefusedStep(since, 1000 + 119 * 1000) == DeadRefused::Wait, "C fix 4: and at 119 s");
        check(deadRefusedStep(since, 1000 + 120 * 1000) == DeadRefused::Old && since == 0, "C fix 4: at 2 minutes the stall is handled as before (not forever)");
        check(deadRefusedStep(since, 1000 + 125 * 1000) == DeadRefused::Wait, "C fix 4: the refusal after that starts a new wait");
        std::int64_t stale = 1000;
        check(deadRefusedStep(stale, 1000 + 30 * 60 * 1000) == DeadRefused::Wait && stale == 1000 + 30 * 60 * 1000,
              "C fix 4: a wait left half an hour ago is not counted against a new refusal");

        // Item 5. The leader's own camp walk on the dead hop.
        using partylocal::deadLineHops;
        check(deadLineHops(true, true, 0) == 1, "C fix 5: grants on, on the dead hop, camp in Valkurm: 1 hop (the last leg extends)");
        check(deadLineHops(true, true, 1) == 2, "C fix 5: a camp one line past Valkurm: 2");
        check(deadLineHops(false, true, 0) == -1 && deadLineHops(true, false, 0) == -1 && deadLineHops(true, true, -1) == -1,
              "C fix 5: grants off, another hop, or no road from the landing: -1 as before");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
