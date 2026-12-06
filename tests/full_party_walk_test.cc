// S415 R38: full parties go to Valkurm (no low-healer cap at 6 with a healer) and camp walks judged by real progress
// (JOB_S415_R38.md, the M1RV walk trace 02:11-05:15 on 41.5.20 / 41.5.21).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/full_party_walk_test.cc -o /tmp/full_party_walk_test && /tmp/full_party_walk_test
// -DR38_LEGACY runs the same checks with the rules before R38 (the low-healer cap at 6, the 10-min walk judge): the red check.

#include "bot_camp_reach.h"
#include "bot_party_comp.h"
#include "bot_prey_window.h"
#include "bot_pull_clock.h"
#include "tests/base_exp_table.h"

#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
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

using namespace bots;
using namespace bots::partycomp;
using namespace bots::preywin;

#ifdef R38_LEGACY
constexpr bool kNewRule = false;
#else
constexpr bool kNewRule = true;
#endif

auto exp = [](const int level, const int mob) { return testexp::baseExp(level, mob); };

// Valkurm Dunes as the R35 row lists it (bot_camps_data.h): lizards, crabs, pugils on the shore.
const RowPrey kValkurm{ {
    { "Beach_Pugil", 23, 26, false, 12 },
    { "Hill_Lizard", 15, 19, false, 42 },
    { "Snipper", 18, 22, false, 49 },
} };

// Harman's party (the trace: 6 with an RDM10 healer, a WAR tank, avg 11).
auto harman(const std::vector<bool>& here) -> std::vector<Member>
{
    const std::vector<std::pair<std::uint8_t, int>> jobs{ { kWAR, 11 }, { kRDM, 10 }, { kWAR, 11 }, { 6, 12 }, { 4, 11 }, { 2, 11 } };
    std::vector<Member> out;
    for (std::size_t i = 0; i < jobs.size(); ++i)
    {
        out.push_back({ jobs[i].first, jobs[i].second, i < here.size() ? here[i] : true });
    }
    return out;
}

// ---- walk replay ----
// A leader walking to a camp `hops` away: crossings at the given minutes; head-outs of 10 min back to back (the
// kReturnCap), judged at each cap. lineDist: moving = 500 yalms from the next line at each zone-in, 5 yalms a minute nearer
// (never 0 when it does not cross); stalled = 40 yalms at every cap (the z2v0 stall point). Returns the minute the camp was
// dropped (-1: none) and the hops left then.
struct Replay
{
    int dropAt{ -1 };
    int dropHops{ -1 };
    int strikes{};
    int arrivedAt{ -1 };
};

constexpr std::int64_t  kMin  = 60'000;
constexpr std::uint16_t kCamp = 140; // Ghelsba Outpost

auto replay(const int startHops, const std::vector<int>& crossings, const bool moving, const double hopSecs, const bool newJudge, const int until = 180)
    -> Replay
{
    Replay              out;
    campreach::Memo     memo;
    campreach::Progress p;
    const auto hopsAt = [&](const int t)
    {
        int h = startHops;
        for (const int c : crossings)
        {
            h -= c <= t ? 1 : 0;
        }
        return std::max(h, 0);
    };
    const auto lastIn = [&](const int t)
    {
        int at = 0;
        for (const int c : crossings)
        {
            at = c <= t ? c : at;
        }
        return at;
    };
    const auto zoneOf = [&](const int hops) { return static_cast<std::uint16_t>(hops == 0 ? kCamp : 200 + hops); };
    const auto lineAt = [&](const int t) { return moving ? std::max(1.0f, 500.0f - 5.0f * static_cast<float>(t - lastIn(t))) : 40.0f; };
    for (int start = 0; start < until; start += 10)
    {
        const auto walk = static_cast<std::int64_t>(start + 10) * kMin; // the head-out's returnUntil
        const int  h0   = hopsAt(start);
        campreach::progressStart(p, kCamp, walk, zoneOf(h0), h0, static_cast<std::int64_t>(start) * kMin, lineAt(start));
        for (int t = start; t <= start + 10; ++t)
        {
            if (hopsAt(t) == 0)
            {
                out.arrivedAt = t;
                return out;
            }
        }
        const int  cap   = start + 10;
        const int  h     = hopsAt(cap);
        const auto nowMs = static_cast<std::int64_t>(cap) * kMin;
        bool       fail  = false;
        bool       force = false;
        if (newJudge)
        {
            const auto v = campreach::judgeWalk(p, kCamp, walk, zoneOf(h), h, hopSecs, lineAt(cap), nowMs);
            fail         = v.kind == campreach::WalkKind::Strike;
            force        = v.drop;
        }
        else
        {
            fail = !campreach::progressMade(p, kCamp, walk, zoneOf(h), h);
        }
        if (fail)
        {
            ++out.strikes;
            if (campreach::noteFail(memo, kCamp, force, nowMs))
            {
                out.dropAt   = cap;
                out.dropHops = h;
                return out;
            }
        }
    }
    return out;
}

} // namespace

int main()
{
    // ---- 1. Harman's party: Valkurm skipped on the R25 rule, picked with the Full exception ----
    {
        const auto comp = compOf(harman({}));
        check(comp.healer && comp.healerTop == 10 && comp.meleeTank && comp.here == 6, "Harman: 6, RDM10 healer, WAR tank");
        check(healerCapOver(comp, false) == 1 && capWhy(comp, false) == CapWhy::LowHealer, "switch off: the R25 low-healer cap (avg+1) as before");
        check(lowHealerFull(comp, false) && !lowHealerFull(comp, true), "Harman: a Full party with a low healer (never for an exempt party)");
        const auto over = healerCapOver(comp, kNewRule);
        check(!over.has_value() && capWhy(comp, kNewRule) == CapWhy::None, "R38: Full with a low healer: no low-healer cap");
        const auto fit = fitFor(11, 6, over, exp);
        check(fit.tier == Tier::Full, "R38: tier logic agrees: a low healer at 6 is Full, not Mid");
        check(fit.win.lo == 16 && fit.win.hi == 17, "R38: Harman's camp window VT..IT = lv16-17");
        check(preyFits(kValkurm, fit) && fitScore(kValkurm, fit) >= 0, "R38: Harman picks Valkurm (lizards in the VT..IT window)");
        // R38b: partyPreyFit takes packs out for a low-healer Full party (the link rule stays on for it)
        auto camp = fit;
        if (kNewRule && lowHealerFull(comp, false))
        {
            camp.packsOk = false;
        }
        check(!camp.packsOk && preyFits(kValkurm, camp), "R38b: low-healer Full: packs not counted, single lizards still fit");
        // the old rule's skip, as the trace says it: "no prey in lv8-12 (floor 18)"-style window
        const auto old = fitFor(11, 6, healerCapOver(comp, false), exp);
        check(old.tier == Tier::Mid && old.live.lo == 8 && old.live.hi == 12 && !preyFits(kValkurm, old),
              "old rule: Mid capped at lv12, live lv8-12: Valkurm skipped (the trace line)");
        // the pull side: conTopAt's tier with PULL_CLOCK_V2
        check(pullclock::fullFor(6, over, false) && pullclock::fullOpen(6, over, false, false), "R38: the pull's Full window opens (6 here)");
        check(conWindow(pullclock::tierWith(6, over, false), 11, exp).hi == 17, "R38: Full pulls up to IT lv17");
        check(!pullclock::linkFree(6, linkRealHealer(comp, over, false), false), "R38b: the link rule stays ON with a low healer (single lizards)");
        // exempt parties (real player / farm): R37c unchanged: a low healer keeps the link rule on, a real one lifts it
        check(!linkRealHealer(comp, std::nullopt, true), "R38b: exempt party with a low healer: link rule on (R37c)");
        std::vector<Member> whm6 = harman({});
        whm6[1] = { kWHM, 20, true };
        check(linkRealHealer(compOf(whm6), std::nullopt, true) && linkRealHealer(compOf(whm6), std::nullopt, false),
              "R38b: a real healer: link rule off (exempt or not)");
    }
    // ---- 1b. who is here: the exception needs 6 here with a healer here ----
    {
        // a member dead (5 here): the low-healer cap is back
        const auto five = compOf(harman({ true, true, true, true, true, false }));
        check(five.here == 5 && healerCapOver(five, true) == 1, "5 here (one dead): back to the low-healer cap");
        check(tierOf(5, healerCapOver(five, true)) == Tier::Low, "5 here with a low healer: Low tier (capped at avg+1)");
        // the healer dead: no healer here: the no-healer cap (unchanged)
        const auto noHeal = compOf(harman({ true, false, true, true, true, true }));
        check(!noHeal.healer && healerCapOver(noHeal, true) == 0, "healer dead: the no-healer cap (avg+0) unchanged");
        // a 5-man party with a low healer picks as before
        std::vector<Member> fiveMan = harman({});
        fiveMan.pop_back();
        const auto c5 = compOf(fiveMan);
        check(healerCapOver(c5, true) == 1 && !preyFits(kValkurm, fitFor(11, 5, healerCapOver(c5, true), exp)), "5-man low healer: capped, no Valkurm");
        // a real healer: unchanged
        std::vector<Member> whm = harman({});
        whm[1] = { kWHM, 20, true };
        check(!healerCapOver(compOf(whm), true).has_value() && !healerCapOver(compOf(whm), false).has_value(), "real healer: no cap either way");
        // a no-healer 6: unchanged
        std::vector<Member> none = harman({});
        none[1] = { kWAR, 10, true };
        check(healerCapOver(compOf(none), true) == 0, "6 with no healer: the no-healer cap unchanged");
        // a PLD tank cures: no low-healer cap at all (as before)
        std::vector<Member> pld = harman({});
        pld[0] = { kPLD, 11, true };
        check(!healerCapOver(compOf(pld), false).has_value(), "PLD tank: no cap (as before)");
    }
    // ---- 2. the walk judge: 15-min hops, 3 hops out ----
    {
        // crossings at 12, 27, 42 (15-min hops). Old: strike at 10 (no hop yet), progress at 20 and 30, strike at 40 with 1
        // hop left -> dropped one hop short (the arrival would have been at 42).
        const auto old = replay(3, { 12, 27, 42 }, true, 15.0 * 60.0, false);
        check(old.dropAt == 40 && old.dropHops == 1 && old.strikes == 2, "old judge: 2 strikes, dropped at 40 min one hop short");
        const auto now = replay(3, { 12, 27, 42 }, true, 15.0 * 60.0, kNewRule);
        check(now.dropAt < 0 && now.strikes == 0 && now.arrivedAt == 42, "R38: no strike, arrives at 42 min");
        // Harman's shape: 20-min hops (La Theine -> W.Ronfaure 19.8 min)
        const auto slow = replay(3, { 19, 39, 59 }, true, 20.0 * 60.0, kNewRule);
        check(slow.dropAt < 0 && slow.arrivedAt == 59, "R38: 20-min hops arrive (window 30 min)");
        const auto slowOld = replay(3, { 19, 39, 59 }, true, 20.0 * 60.0, false);
        check(slowOld.dropAt >= 0, "old judge: 20-min hops dropped");
    }
    // ---- 2b. a stuck walk still drops (R38b: the second window after a strike is the 10-min floor) ----
    {
        const auto stuck = replay(2, {}, false, 15.0 * 60.0, true);
        check(stuck.dropAt == 40 && stuck.strikes == 2, "stuck 2 hops out: strike at 30 (window 24 min), second at 40: dropped at 40");
        const auto z2v0 = replay(1, {}, false, 15.0 * 60.0, true);
        check(z2v0.dropAt >= 20 && z2v0.dropAt <= 40, "z2v0-style stall (1 hop, back at the same stall point every cap): dropped within 20-40 min");
        const auto movingNear = replay(1, {}, true, 15.0 * 60.0, true);
        check(movingNear.dropAt == 70, "1 hop out, nearer the line but never crossing: one more window (NearMoving once), dropped at 70");
        const auto movingFar = replay(3, {}, true, 15.0 * 60.0, true);
        check(movingFar.dropAt == 40, "3 hops out, moving, no hop progress: not spared (dropped at 40)");
        const auto unknownHop = replay(2, {}, false, 0.0, true);
        check(unknownHop.dropAt == 20, "hop price unknown: 10-min window (as before: dropped at 20)");
        const auto capped = replay(2, {}, false, 60.0 * 60.0, true);
        check(capped.dropAt == 40, "a 60-min priced hop: window capped at 30 min (strike at 30, dropped at 40)");
    }
    // ---- 2c. the window function, verdicts, window reuse ----
    {
        check(campreach::walkWindowMs(0.0) == campreach::kWalkWindowMinMs, "window: unknown -> 10 min");
        check(campreach::walkWindowMs(5.0 * 60.0) == campreach::kWalkWindowMinMs, "window: 5-min hop -> 10 min floor");
        check(campreach::walkWindowMs(15.0 * 60.0) == 24 * kMin, "window: 15-min hop -> 24 min");
        check(campreach::walkWindowMs(25.0 * 60.0) == campreach::kWalkWindowMaxMs, "window: 25-min hop -> 30 min cap");
        campreach::Progress p;
        campreach::progressStart(p, kCamp, 10 * kMin, 203, 3, 0, 300.0f);
        const auto v = campreach::judgeWalk(p, kCamp, 10 * kMin, 203, 3, 15.0 * 60.0, 250.0f, 10 * kMin);
        check(v.kind == campreach::WalkKind::InWindow && v.fromHops == 3 && v.toHops == 3 && v.walkedMs == 10 * kMin && v.windowMs == 24 * kMin,
              "verdict: in window, hop 3->3 in 10 min (window 24)");
        check(v.oldStrike, "verdict: the R29 judge would have struck it (the line is said)");
        // standing between head-outs does not count
        campreach::progressStart(p, kCamp, 40 * kMin, 203, 3, 30 * kMin, 250.0f);
        const auto v2 = campreach::judgeWalk(p, kCamp, 40 * kMin, 202, 2, 15.0 * 60.0, 400.0f, 40 * kMin);
        check(v2.kind == campreach::WalkKind::Progress && !v2.oldStrike && v2.walkedMs == 20 * kMin, "progress after 20 min walked (a 20-min stand not counted)");
        // a head-out that starts farther out than the window's hops: a fresh window
        campreach::progressStart(p, kCamp, 50 * kMin, 204, 4, 40 * kMin, 300.0f);
        check(p.winHops == 4 && p.winWalkedMs == 0 && p.strikes == 0, "R38b: a head-out from farther out: new window");
        // a strike, then a head-out 31 min later: the strike and window are stale
        campreach::Progress q;
        campreach::progressStart(q, kCamp, 10 * kMin, 202, 2, 0, 40.0f);
        (void)campreach::judgeWalk(q, kCamp, 10 * kMin, 202, 2, 0.0, 40.0f, 10 * kMin);
        check(q.strikes == 1, "a strike (10-min window, no progress)");
        campreach::progressStart(q, kCamp, 51 * kMin, 202, 2, 41 * kMin, 40.0f);
        check(q.strikes == 0 && q.winWalkedMs == 0, "R38b: 31 min with no cap toward this camp: strikes and window expire");
        const auto v3 = campreach::judgeWalk(q, kCamp, 51 * kMin, 202, 2, 0.0, 40.0f, 51 * kMin);
        check(v3.kind == campreach::WalkKind::Strike && !v3.drop, "R38b: a strike 41 min after the first is a first strike again (no forced drop)");
        // another camp resets the window
        campreach::progressStart(p, 141, 60 * kMin, 203, 2, 50 * kMin, 0.0f);
        check(p.winHops == 2 && p.winWalkedMs == 0 && p.strikes == 0, "another camp: a new window");
        // the old R29 judge keeps working (progressMade, its callers' tests)
        campreach::Progress r;
        campreach::progressStart(r, kCamp, 1, 203, 3);
        check(campreach::progressMade(r, kCamp, 1, 202, 2), "R29 progressMade unchanged");
    }

    std::cout << "\n" << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
