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

#ifdef R38_WALK_JUDGE
// ---- walk replay ----
// A leader walking to a camp along `path` (wall minutes, zone, hops; the first event at 0). Head-outs of `headMin` with
// `gapMin` standing between them (the 10-min cadence re-heads-out; gather waits). R38c: the record is noted and judged on
// every walking tick (1 s). The old judge (R29, before R38): judged at each head-out's cap, 2 strikes in 30 min drop.
struct Ev
{
    double        atMin{};
    std::uint16_t zone{};
    int           hops{};
};

struct Replay
{
    double dropAt{ -1.0 };
    int    dropHops{ -1 };
    int    strikes{};
    double arrivedAt{ -1.0 };
};

constexpr std::int64_t  kMin  = 60'000;
constexpr std::uint16_t kCamp = 140; // Ghelsba Outpost

auto at(const std::vector<Ev>& path, const double t) -> Ev
{
    Ev e = path.front();
    for (const auto& x : path)
    {
        if (x.atMin <= t)
        {
            e = x;
        }
    }
    return e;
}

// A straight walk: `startHops` out, a crossing at each minute given (zones 200 + hops).
auto straight(const int startHops, const std::vector<double>& crossings) -> std::vector<Ev>
{
    std::vector<Ev> out{ { 0.0, static_cast<std::uint16_t>(200 + startHops), startHops } };
    int             h = startHops;
    for (const double c : crossings)
    {
        --h;
        out.push_back({ c, static_cast<std::uint16_t>(h == 0 ? kCamp : 200 + h), h });
    }
    return out;
}

auto replay(const std::vector<Ev>& path, const double hopSecs, const bool newJudge, const double headMin = 10.0, const double gapMin = 0.0,
            const double untilMin = 240.0, const int skipSec = 0) -> Replay
{
    Replay                 out;
    campreach::Memo        memo;
    campreach::Progress    p;
    campreach::LeaderWalks lw;
    const std::int64_t     headMs = static_cast<std::int64_t>(headMin * kMin);
    const std::int64_t     gapMs  = static_cast<std::int64_t>(gapMin * kMin);
    for (std::int64_t start = 0; start < static_cast<std::int64_t>(untilMin * kMin); start += headMs + gapMs)
    {
        const auto walk = start + headMs; // the head-out's returnUntil
        const Ev   e0   = at(path, static_cast<double>(start) / kMin);
        campreach::progressStart(p, kCamp, walk, e0.zone, e0.hops);
        for (std::int64_t now = start; now <= start + headMs; now += 1000)
        {
            const Ev e = at(path, static_cast<double>(now) / kMin);
            if (e.hops == 0)
            {
                out.arrivedAt = static_cast<double>(now) / kMin;
                return out;
            }
            // R38e: zoning ticks (PParty null, no leadsOut) for skipSec after each line: nothing is noted or judged
            const bool zoning = skipSec > 0 && e.atMin > 0.0 && now - static_cast<std::int64_t>(e.atMin * kMin) < skipSec * 1000;
            if (newJudge && !zoning)
            {
                auto& rec = *campreach::walkTick(lw, kCamp, walk, now);
                if (campreach::walkNeedsNote(rec, e.zone, now))
                {
                    campreach::walkNote(rec, kCamp, e.zone, e.zone, e.hops, hopSecs, now);
                }
                if (campreach::walkStall(rec, now, lw.firstTick).drop)
                {
                    out.dropAt   = static_cast<double>(now) / kMin;
                    out.dropHops = e.hops;
                    return out;
                }
            }
        }
        if (!newJudge)
        {
            const Ev e = at(path, static_cast<double>(walk) / kMin);
            if (!campreach::progressMade(p, kCamp, walk, e.zone, e.hops))
            {
                ++out.strikes;
                if (campreach::noteFail(memo, kCamp, false, walk))
                {
                    out.dropAt   = static_cast<double>(walk) / kMin;
                    out.dropHops = e.hops;
                    return out;
                }
            }
        }
    }
    return out;
}

auto near(const double a, const double b, const double tol) -> bool
{
    return a >= b - tol && a <= b + tol;
}
#endif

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
        // R38b: partyPreyFit takes packs out for a low-healer Full party (the link rule stays on for it).
        // NOTE R39: live Family::packed is always false; the low-healer refusal happens at pull time (linksNone).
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
#ifdef R38_WALK_JUDGE
    // ---- 2. the walk judge (R38c: best hops, wall time, stall limit) ----
    {
        // crossings at 12, 27, 42 (15-min hops). Old: strike at 10, progress at 20 and 30, strike at 40 with 1 hop left
        // -> dropped one hop short (the arrival would have been at 42).
        const auto old = replay(straight(3, { 12, 27, 42 }), 15.0 * 60.0, false);
        check(near(old.dropAt, 40, 0.01) && old.dropHops == 1 && old.strikes == 2, "old judge: 2 strikes, dropped at 40 min one hop short");
        const auto now = replay(straight(3, { 12, 27, 42 }), 15.0 * 60.0, kNewRule);
        check(now.dropAt < 0 && near(now.arrivedAt, 42, 0.01), "R38c: 15-min hops: no drop, arrives at 42 min");
        const auto slow = replay(straight(3, { 19, 39, 59 }), 20.0 * 60.0, kNewRule);
        check(slow.dropAt < 0 && near(slow.arrivedAt, 59, 0.01), "R38c: 20-min hops (limit 32 min): arrives at 59");
        const auto slowOld = replay(straight(3, { 19, 39, 59 }), 20.0 * 60.0, false);
        check(slowOld.dropAt >= 0, "old judge: 20-min hops dropped");
    }
    {
        // z2v0-style stall: 1 hop out, back at the same stall point every head-out (one zone, no hop progress)
        const auto z2v0 = replay(straight(1, {}), 15.0 * 60.0, true);
        check(near(z2v0.dropAt, 30, 0.05), "z2v0 stall: dropped at the floor (1.6 x 15 = 24 -> 30 min)");
        check(z2v0.dropAt >= 30 && z2v0.dropAt <= 45, "z2v0 stall: within 30-45 min");
        // A/B zone-line bounce: A (2 hops) -> B (1 hop) at 5, back to A at 9, B at 14, A at 18 ... never closer than B
        std::vector<Ev> bounce{ { 0, 202, 2 } };
        for (int k = 0; k < 20; ++k)
        {
            bounce.push_back({ 5.0 + 9.0 * k, 201, 1 });
            bounce.push_back({ 9.0 + 9.0 * k, 202, 2 });
        }
        const auto b = replay(bounce, 15.0 * 60.0, true);
        check(near(b.dropAt, 5 + 30, 0.05), "A/B bounce: dropped at the limit after the last real progress (5 + 30 min)");
        // the stall limit's bounds
        check(near(replay(straight(2, {}), 0.0, true).dropAt, 30, 0.05), "hop price unknown: 30-min limit");
        check(near(replay(straight(2, {}), 60.0 * 60.0, true).dropAt, 45, 0.05), "a 60-min priced hop: limit capped at 45 min");
        check(near(replay(straight(2, {}), 25.0 * 60.0, true).dropAt, 40, 0.05), "a 25-min priced hop: 1.6 x 25 = 40 min");
        check(near(replay(straight(2, {}), 5.0 * 60.0, true).dropAt, 30, 0.05), "a 5-min priced hop: limit floor 30 min");
        // 9.99-min head-outs with 3-min gaps: wall time, so the drop comes at the first walking tick past 30 min
        const auto gaps = replay(straight(1, {}), 15.0 * 60.0, true, 9.99, 3.0);
        check(gaps.dropAt > 30.0 && gaps.dropAt <= 30.0 + 3.0 + 0.05, "9.99-min head-outs with 3-min gaps: dropped on time (by 33 min)");
        const auto gapsNoGap = replay(straight(1, {}), 15.0 * 60.0, true, 9.99, 0.0);
        check(near(gapsNoGap.dropAt, 30, 0.05), "9.99-min head-outs back to back: dropped at 30");
        // the live p90 crossing (40 min, Valkurm -> La Theine): a hop priced 25 min (1.6 x 25 = 40) still arrives
        const auto p90 = replay(straight(2, { 40, 80 }), 25.0 * 60.0, true);
        check(p90.dropAt < 0 && near(p90.arrivedAt, 80, 0.01), "p90: two 40-min crossings, limit 40: arrives at 80 (no drop)");
        const auto p90gaps = replay(straight(1, { 40 }), 25.0 * 60.0, true, 9.99, 0.0);
        check(p90gaps.dropAt < 0 && p90gaps.arrivedAt >= 40, "p90: a 40-min crossing over 9.99-min head-outs arrives");
    }
    {
        // the record: progress, a farther restart, resets
        campreach::WalkRecord r;
        campreach::walkNote(r, kCamp, 203, 203, 3, 15.0 * 60.0, 0);
        check(r.bestHops == 3 && r.startMs == 0 && r.lastProgressMs == 0, "record: starts at the walk start");
        campreach::walkNote(r, kCamp, 202, 202, 2, 15.0 * 60.0, 12 * kMin);
        check(r.bestHops == 2 && r.lastProgressMs == 12 * kMin, "record: a hop nearer is progress");
        check(!campreach::walkNeedsNote(r, 202, 13 * kMin) && campreach::walkNeedsNote(r, 203, 13 * kMin), "record: noted on a node change");
        campreach::walkNote(r, kCamp, 203, 203, 3, 30.0 * 60.0, 20 * kMin); // a head-out from one hop farther out
        check(r.bestHops == 2 && r.lastProgressMs == 12 * kMin && r.bestHopSecs == 15.0 * 60.0, "R38c: a farther restart (1 hop) resets nothing");
        auto st = campreach::walkStall(r, 30 * kMin);
        check(!st.drop && st.say && st.stalledMs == 18 * kMin && st.limitMs == 30 * kMin && st.bestHops == 2, "line: once past the old 10 min");
        st = campreach::walkStall(r, 31 * kMin);
        check(!st.say, "line: said once per stall");
        st = campreach::walkStall(r, 42 * kMin);
        check(!st.drop, "not yet at exactly the limit (12 + 30 min)");
        st = campreach::walkStall(r, 42 * kMin + 1);
        check(st.drop && st.say, "drop past the limit (12 + 30 min), said");
        check(campreach::walkNeedsNote(r, 203, 43 * kMin + campreach::kWalkRecordMaxMs + 1), "a record older than 2 h: fresh");
        // hops unknown: a zone not seen on this walk is progress, a seen one is not
        campreach::WalkRecord u;
        campreach::walkNote(u, kCamp, 210, 210, -1, -1.0, 0);
        campreach::walkNote(u, kCamp, 211, 211, -1, -1.0, 5 * kMin);
        check(u.lastProgressMs == 5 * kMin, "hops unknown: a new zone is progress");
        campreach::walkNote(u, kCamp, 210, 210, -1, -1.0, 9 * kMin);
        check(u.lastProgressMs == 5 * kMin, "hops unknown: a zone already seen is not");
        // the old R29 judge keeps working (progressMade, its callers' tests)
        campreach::Progress q;
        campreach::progressStart(q, kCamp, 1, 203, 3);
        check(campreach::progressMade(q, kCamp, 1, 202, 2), "R29 progressMade unchanged");
    }

    // ---- R38e: the record's lifecycle: re-base, never reset (the audits' never-drop paths) ----
    {
        // A/B zone-line bounce with zoning ticks (PParty null for 10 s after each line): drops at last progress + limit
        std::vector<Ev> bounce{ { 0, 202, 2 } };
        for (int k = 0; k < 20; ++k)
        {
            bounce.push_back({ 5.0 + 9.0 * k, 201, 1 });
            bounce.push_back({ 9.0 + 9.0 * k, 202, 2 });
        }
        const auto b = replay(bounce, 15.0 * 60.0, true, 10.0, 0.0, 240.0, 10);
        check(b.dropAt > 35.0 && b.dropAt < 35.2, "R38e: A/B bounce with zoning ticks: dropped at 5 + 30 min");
        // 10-min head-outs with 13-min idle gaps (each over R38d's 12-min clear): still drops (walking at 23-33)
        const auto idle = replay(straight(1, {}), 15.0 * 60.0, true, 10.0, 13.0);
        check(idle.dropAt > 30.0 && idle.dropAt < 30.05, "R38e: 10-min head-outs with 13-min gaps: dropped at 30");
        // neighbouring zones with asymmetric hops: A (2) <-> B (4); R38d's >1-hop jump made each B a fresh record
        std::vector<Ev> asym{ { 0, 202, 2 } };
        for (int k = 0; k < 20; ++k)
        {
            asym.push_back({ 5.0 + 10.0 * k, 204, 4 });
            asym.push_back({ 10.0 + 10.0 * k, 202, 2 });
        }
        const auto as = replay(asym, 15.0 * 60.0, true);
        check(as.dropAt > 30.0 && as.dropAt < 30.05, "R38e: asymmetric neighbours (2 <-> 4 hops) do not re-base: dropped at 30");
    }
    {
        // X held through a Y walk and arrival: X picked up 25 min later keeps its clock; 35 min later it is re-based.
        constexpr std::uint16_t kOther = 141;
        for (const std::int64_t resume : { 25 * kMin, 35 * kMin })
        {
            campreach::LeaderWalks w;
            auto*                  x = campreach::walkTick(w, kCamp, 10 * kMin, 0);
            campreach::walkNote(*x, kCamp, 201, 201, 1, 15.0 * 60.0, 0);
            auto* y = campreach::walkTick(w, kOther, 20 * kMin, 1000);
            campreach::walkNote(*y, kOther, 301, 301, 1, 15.0 * 60.0, 1000);
            w.camps.erase(kOther); // Y arrived
            x = campreach::walkTick(w, kCamp, resume + 10 * kMin, resume);
            (void)campreach::walkTick(w, kCamp, resume + 10 * kMin, resume + 1000); // past the first tick
            const bool rebased = x->lastProgressMs == resume;
            const bool drops   = campreach::walkStall(*x, 31 * kMin, false).drop;
            if (resume == 25 * kMin)
            {
                check(!rebased && x->lastProgressMs == 0 && drops, "R38e: X picked up 25 min later (< 30): no re-base, drops at 30");
            }
            else
            {
                check(rebased && x->bestHops == 1 && !campreach::walkStall(*x, 64 * kMin, false).drop &&
                          campreach::walkStall(*x, 65 * kMin + 1, false).drop,
                      "R38e: X picked up 35 min later (> 30): re-based (best kept), drops at 35 + 30");
            }
        }
    }
    {
        // repeated deaths on the road: one re-base per record, then it drops
        campreach::LeaderWalks w;
        double                 dropAt = -1;
        for (std::int64_t now = 0; now < 120 * kMin && dropAt < 0; now += 1000)
        {
            if (now == 20 * kMin || now == 40 * kMin)
            {
                campreach::walkDeath(w, now);
            }
            auto* r = campreach::walkTick(w, kCamp, (now / (10 * kMin) + 1) * 10 * kMin, now);
            if (campreach::walkNeedsNote(*r, 201, now))
            {
                campreach::walkNote(*r, kCamp, 201, 201, 1, 15.0 * 60.0, now);
            }
            if (campreach::walkStall(*r, now, w.firstTick).drop)
            {
                dropAt = static_cast<double>(now) / kMin;
            }
        }
        check(dropAt > 50.0 && dropAt < 50.05, "R38e: deaths at 20 and 40: one re-base (20), dropped at 20 + 30");
        // a real-player party creates no record
        campreach::LeaderWalks rp;
        check(campreach::walkTick(rp, kCamp, 10 * kMin, 0, true) == nullptr && rp.camps.empty(), "R38e: a real-player party keeps no record");
    }
    {
        // kept from R38d: the first tick of a head-out never drops; X, Y, X, Y drops X; North Gustaberg's node change
        campreach::LeaderWalks g;
        for (std::int64_t t = 0; t <= 25 * kMin; t += kMin)
        {
            auto* r = campreach::walkTick(g, kCamp, 10 * kMin, t);
            if (campreach::walkNeedsNote(*r, 201, t))
            {
                campreach::walkNote(*r, kCamp, 201, 201, 1, 15.0 * 60.0, t);
            }
        }
        auto* first = campreach::walkTick(g, kCamp, 45 * kMin, 35 * kMin); // 10-min gap, a new head-out
        check(g.firstTick && !campreach::walkStall(*first, 35 * kMin, g.firstTick).drop, "first tick of a head-out: no drop (stalled 35 > 30)");
        auto* next = campreach::walkTick(g, kCamp, 45 * kMin, 35 * kMin + 1000);
        check(!g.firstTick && campreach::walkStall(*next, 35 * kMin + 1000, g.firstTick).drop, "the next tick drops");

        constexpr std::uint16_t kOther = 141;
        campreach::LeaderWalks  w;
        double                  dropAt = -1;
        for (std::int64_t now = 0; now < 120 * kMin && dropAt < 0; now += 1000)
        {
            const auto          slot = now / (10 * kMin);
            const bool          toX  = slot % 2 == 0;
            const auto          camp = toX ? kCamp : kOther;
            auto*               r    = campreach::walkTick(w, camp, (slot + 1) * 10 * kMin, now);
            const std::uint16_t zone = toX ? 201 : 301;
            if (campreach::walkNeedsNote(*r, zone, now))
            {
                campreach::walkNote(*r, camp, zone, zone, toX ? 1 : 2, 15.0 * 60.0, now);
            }
            if (toX && campreach::walkStall(*r, now, w.firstTick).drop)
            {
                dropAt = static_cast<double>(now) / kMin;
            }
        }
        check(dropAt > 40.0 && dropAt < 40.05, "X, Y, X, Y: X dropped on its third head-out (40 min: no progress since 0, limit 30)");
        check(w.camps.size() == 2 && w.camps.count(kOther) == 1, "Y's record kept beside X's");
        (void)campreach::walkTick(w, kOther, 999, 2 * 60 * kMin + 1000);
        check(w.camps.count(kCamp) == 0, "a record older than 2 h is pruned");

        constexpr std::uint16_t kNG      = 106;
        constexpr std::uint16_t kTerrace = 1024; // footNodes' terrace node (MAX_ZONEID)
        campreach::WalkRecord   r;
        campreach::walkNote(r, kCamp, kNG, kNG, 3, 15.0 * 60.0, 0);
        check(!campreach::walkNeedsNote(r, kNG, 20 * kMin), "NG lowland, same node: no note");
        check(campreach::walkNeedsNote(r, kTerrace, 20 * kMin), "NG lowland -> terrace: noted (node change, same zone id)");
        campreach::walkNote(r, kCamp, kNG, kTerrace, 2, 15.0 * 60.0, 20 * kMin);
        check(r.bestHops == 2 && r.lastProgressMs == 20 * kMin, "NG terrace progress counts");
    }

#endif // R38_WALK_JUDGE (walk judge reverted to the live per-head-out judge with a 25-min head-out)
    std::cout << "\n" << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
