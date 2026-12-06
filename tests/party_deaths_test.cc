// S415 R36: the party's death memory (bot_party_deaths.h) and the R36 ready-check changes (bot_party_ready.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_deaths_test.cc -o /tmp/party_deaths_test && /tmp/party_deaths_test

#include "bot_party_deaths.h"
#include "bot_party_ready.h"
#include "bot_prey_window.h"
#include "bot_pull_cap.h"

#include <cstdint>
#include <iostream>
#include <map>
#include <set>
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

using namespace bots;

constexpr std::int64_t  kSec      = 1000;
constexpr std::int64_t  kMin      = 60 * kSec;
constexpr std::uint16_t kWSaruS   = 95;
constexpr std::uint16_t kValkurm  = 103;
constexpr std::uint16_t kLycopod  = 158; // a family id (any non-zero id works)
constexpr std::uint16_t kRabbit   = 206;
constexpr std::uint32_t kMamhi    = 1001;
constexpr std::uint32_t kBelley   = 1002;
constexpr std::uint32_t kMadere   = 1003;
constexpr std::uint32_t kOther    = 2001;

// The pre-R36 watch (the Pull's deaths map, 3-min window) on one death timeline, the Pull kept the whole time.
auto oldWatchMarks(const std::vector<std::int64_t>& deathAt, const int size) -> bool
{
    std::map<std::uint32_t, std::int64_t> deaths;
    std::set<std::uint32_t>               seen;
    bool                                  wiped  = false;
    bool                                  marked = false;
    for (std::int64_t now = 0; now <= deathAt.back() + kMin; now += kSec)
    {
        for (std::size_t i = 0; i < deathAt.size(); ++i)
        {
            pullcap::noteMember(deaths, seen, static_cast<std::uint32_t>(100 + i), now >= deathAt[i], now);
        }
        pullcap::pruneDeaths(deaths, now);
        marked |= pullcap::wipeStep(wiped, size, static_cast<int>(deaths.size()), true);
    }
    return marked;
}

void mamhiLoop()
{
    // 41.5.19: Tiny_Lycopodium lv11 killed Mamhi, Belley and Madere at 00:32, 00:36 and 00:41 in West Sarutabaruta [S].
    // The healer runs dry and the three die one after another (0 s, 100 s, 200 s here).
    check(!oldWatchMarks({ 0, 100 * kSec, 200 * kSec }, 3), "old 3-min watch misses a spread wipe of 3 (the R36 gap)");
    check(oldWatchMarks({ 0, 20 * kSec, 40 * kSec }, 3), "old watch still marks a wipe inside 3 min");

    partydeath::Book b;
    auto n1 = partydeath::noteDeath(b, kMamhi, kMadere, kWSaruS, kLycopod, 3, 0);
    check(!n1.familyMarked && n1.familyDeaths == 1 && n1.zoneDead == 1 && !n1.spreadWipe, "first death: nothing marked");
    auto n2 = partydeath::noteDeath(b, kMamhi, kBelley, kWSaruS, kLycopod, 3, 100 * kSec);
    check(n2.familyMarked && n2.familyDeaths == 2, "second death to the same family in 15 min marks the family");
    check(partydeath::familyUnsafeLeft(b, kMamhi, kWSaruS, kLycopod, 100 * kSec) == partydeath::kFamilyUnsafeMs, "mark lasts 30 min");
    auto n3 = partydeath::noteDeath(b, kMamhi, kMamhi, kWSaruS, kLycopod, 3, 200 * kSec);
    check(n3.spreadWipe && n3.zoneDead == 3, "third distinct death spread over 200 s is a wipe");
    check(n3.familyRenewed && !n3.familyMarked, "a later death renews the family mark, logs no new mark");
    check(partydeath::familyUnsafeLeft(b, kMamhi, kWSaruS, kLycopod, 200 * kSec) == partydeath::kFamilyUnsafeMs, "renewed from the last death");

    // Back from the homepoint 4 min later: the family is still marked, so the same lv11 mob is not pulled again.
    const auto fams = partydeath::unsafeFamilies(b, kMamhi, kWSaruS, 4 * kMin);
    check(fams.size() == 1 && fams.front() == kLycopod, "returning party skips the killing family");
    check(partydeath::unsafeFamilies(b, kMamhi, kWSaruS, 200 * kSec + 30 * kMin).empty(), "mark expires after 30 min");
    check(partydeath::unsafeFamilies(b, kMamhi, kValkurm, 4 * kMin).empty(), "other zone not marked");
    check(partydeath::unsafeFamilies(b, kOther, kWSaruS, 4 * kMin).empty(), "other party not marked");
}

void partialAndWindow()
{
    // Two deaths 16 min apart: outside the window, no mark.
    partydeath::Book b;
    partydeath::noteDeath(b, kMamhi, kBelley, kWSaruS, kLycopod, 6, 0);
    auto late = partydeath::noteDeath(b, kMamhi, kMadere, kWSaruS, kLycopod, 6, 16 * kMin);
    check(!late.familyMarked && late.familyDeaths == 1, "deaths 16 min apart do not mark");

    // The same member twice to the same family in 15 min marks the family (2 deaths), not a wipe (one member).
    partydeath::Book c;
    partydeath::noteDeath(c, kMamhi, kBelley, kWSaruS, kLycopod, 6, 0);
    auto again = partydeath::noteDeath(c, kMamhi, kBelley, kWSaruS, kLycopod, 6, 5 * kMin);
    check(again.familyMarked && again.zoneDead == 1 && !again.spreadWipe, "one member dying twice marks the family, not a wipe");

    // Different families: no family mark.
    partydeath::Book d;
    partydeath::noteDeath(d, kMamhi, kBelley, kWSaruS, kLycopod, 6, 0);
    auto other = partydeath::noteDeath(d, kMamhi, kMadere, kWSaruS, kRabbit, 6, kMin);
    check(!other.familyMarked, "two families, one death each: no mark");

    // Unknown killer (family 0): counts toward the wipe, never marks a family.
    partydeath::Book e;
    partydeath::noteDeath(e, kMamhi, kBelley, kWSaruS, 0, 3, 0);
    auto unk = partydeath::noteDeath(e, kMamhi, kMadere, kWSaruS, 0, 3, kMin);
    check(!unk.familyMarked && unk.zoneDead == 2 && partydeath::unsafeFamilies(e, kMamhi, kWSaruS, kMin).empty(), "unknown killer: no family mark");

    // A full party: 5 of 6 dead over 10 min is a wipe once; the sixth does not fire it again.
    partydeath::Book f;
    bool fired = false;
    int  fires = 0;
    for (std::uint32_t i = 0; i < 6; ++i)
    {
        const auto n = partydeath::noteDeath(f, kOther, 3000 + i, kValkurm, kRabbit, 6, static_cast<std::int64_t>(i) * 2 * kMin);
        fired |= n.spreadWipe;
        fires += n.spreadWipe ? 1 : 0;
    }
    check(fired && fires == 1, "full party spread wipe fires once");
    // Old marks are pruned on the next note.
    partydeath::noteDeath(f, kOther, 3000, kValkurm, kRabbit, 6, 60 * kMin);
    check(f.deaths.size() == 1 && f.marks.empty(), "rows and marks pruned after the window and the mark");
}

void readyFloor()
{
    using partyready::Hold;
    std::vector<partyready::ReadyMember> m(2);
    m[0].name   = "Thaddeus";
    m[0].healer = true;
    m[0].mpp    = 65;
    m[1].name   = "Enoch";
    m[1].tank   = true;
    // 65% MP: enough for a Tough pull (60), not for Very Tough / Incredibly Tough (70).
    check(partyready::readyCheck(m, 0).hold == Hold::None, "healer 65% passes the default floor");
    check(partyready::readyCheck(m, 0, partyready::healerFloorFor(false)).hold == Hold::None, "healer 65% passes for a Tough pull");
    const auto vt = partyready::readyCheck(m, 0, partyready::healerFloorFor(true));
    check(vt.hold == Hold::HealerMP && vt.who == 0 && vt.value == 65, "healer 65% holds a VT/IT pull");
    m[0].mpp = 70;
    check(partyready::readyCheck(m, 0, partyready::healerFloorFor(true)).hold == Hold::None, "healer 70% passes a VT/IT pull");
    check(partyready::healerFloorFor(true) == 70 && partyready::healerFloorFor(false) == partyready::kHealerFloorMPP, "floors 70 / 60");

    // The healer alive in the camp zone but off the camp anchor: NotAtCamp (soft, capped like the other holds).
    m[0].atCamp = false;
    const auto far = partyready::readyCheck(m, 0, partyready::healerFloorFor(true));
    check(far.hold == Hold::NotAtCamp && far.who == 0, "healer off camp holds the pull");
    check(partyready::softHold(far.hold), "off-camp healer hold is soft (the cap still runs)");
    // S415 R36b: an off-camp healer under the floor is a HealerMP hold (kneels), not hidden behind NotAtCamp.
    m[0].mpp           = 20;
    const auto farLow  = partyready::readyCheck(m, 0, partyready::healerFloorFor(true));
    check(farLow.hold == Hold::HealerMP && farLow.value == 20 && partyready::kneels(farLow.hold), "off-camp healer at 20% MP: HealerMP (kneels), not NotAtCamp");
    m[0].mpp = 70;
    // S415 R36b: the capped pass never waives the hard floor.
    check(partyready::capPassSoftOnly(true, true, 20), "capped pass, VT target, healer 20%: soft target only");
    check(partyready::capPassSoftOnly(true, true, 69), "capped pass, VT target, healer 69%: soft target only");
    check(!partyready::capPassSoftOnly(true, true, 70), "capped pass, VT target, healer 70%: goes");
    check(!partyready::capPassSoftOnly(true, false, 20), "capped pass, Tough target: goes (60% floor waived by the cap as before)");
    check(!partyready::capPassSoftOnly(false, true, 20), "no capped pass: the ready check holds it");
        // A non-healer off camp is not this rule's business (the gather and short caps count who is present).
    m[0].atCamp = true;
    m[1].atCamp = false;
    check(partyready::readyCheck(m, 0).hold == Hold::None, "non-healer off camp: no healer range hold");
}

// S415 R36b items 2, 3, 6, 8.
void r36b()
{
    // Item 6: the range hold never applies to a real player or a party with one (R26), nor the puller.
    check(partyready::rangeHolds(true, false, false, false), "bot healer off camp in a bot party: range hold applies");
    check(!partyready::rangeHolds(true, false, true, false), "party with a real player: no range hold");
    check(!partyready::rangeHolds(true, false, false, true), "real-player healer: no range hold");
    check(!partyready::rangeHolds(true, true, false, false), "the puller: no range hold");
    check(!partyready::rangeHolds(false, false, false, false), "non-healer: no range hold");

    // Items 2+3: marked-family prey is all that is in the window.
    check(preywin::familyOnly(false, true, true), "nothing pullable, a marked-family mob refused: family only");
    check(!preywin::familyOnly(true, true, true), "something pullable: not family only");
    check(!preywin::familyOnly(false, false, false), "nothing pullable, no mark: not family only");
    check(preywin::familyOnly(false, false, true), "R36c: nothing pullable, mark here, marked mobs out of reach: held");
    {
        pullcap::ShortStall    sh;
        pullcap::CompStall     comp;
        partyready::LinkStall  link;
        sh.drySince   = 5 * kMin;
        sh.stuckSince = 6 * kMin;
        sh.notch      = true; // an earned step-up is kept
        comp.since    = 4 * kMin;
        comp.step     = 1;
        link.since    = 3 * kMin;
        preywin::freezeStalls(sh, comp, link);
        check(sh.drySince == 0 && sh.stuckSince == 0 && comp.since == 0 && link.since == 0, "family only: stall clocks frozen (no step-up / lift)");
        check(sh.notch && comp.step == 1, "family only: earned escapes kept");
    }
    check(preywin::familyDryRuns(true, false, false, true, true), "table camp, family only: dry clock runs");
    check(preywin::familyDryRuns(true, false, false, false, true), "table camp, mark here, marked mobs briefly gone: dry clock keeps running");
    check(!preywin::familyDryRuns(true, false, true, true, true), "something pullable: no family dry");
    check(!preywin::familyDryRuns(false, false, false, true, true), "not a table camp (nothing moves it): no family dry");
    check(!preywin::familyDryRuns(true, true, false, true, true), "pull anyway: no family dry");
    check(!preywin::familyDryRuns(true, false, false, false, false), "no mark: no family dry");
    {
        // Mamhi-type short party: family-only for 6 min, a death at the idle camp in between: the dry clock is never reset.
        pullcap::BoundDry dry;
        bool              fired = false;
        for (std::int64_t t = 0; t <= 7 * kMin && !fired; t += 10 * kSec)
        {
            const bool lifted = preywin::familyDryRuns(true, false, false, true, true); // held (too few) does not matter
            fired             = pullcap::boundDryStep(dry, lifted, false, true, t, preywin::dryAfterMs());
        }
        check(fired && dry.dry, "family only for the dry time: the spot goes dry (watchCampLevel moves the party)");
    }

    // Item 8: one wipe, one mark.
    partydeath::Noted wipe;
    wipe.spreadWipe = true;
    check(!partydeath::spreadWipeMarks(wipe, true), "spread wipe already marked by watchWipe: no second mark or line");
    check(partydeath::spreadWipeMarks(wipe, false), "spread wipe watchWipe missed: marked");
    check(!partydeath::spreadWipeMarks(partydeath::Noted{}, false), "no spread wipe: nothing");
    check(pullcap::wipeMarkLevel(10, 12) == 12 && pullcap::wipeMarkLevel(13, 12) == 13, "spread wipe mark level: max(party avg, camp avg)");
}

// S415 R36c/R36d: the capped pass's barred hard target (one party, 10 s looks), as bot_pull.cpp's pull runs it. Only VT+
// prey is up and the bot healer stays at healerMpp. The look: (R36d, lookExpires) the pass expires; the capped pass
// re-picks soft, finds nothing (capNone: return before waitingOn) or bars the hard target off the pass. waitingOn (not
// on a capNone look): the pass expires; off the pass the ready check holds the healer (HealerMP, kneels) for its 5-min
// cap, then the next 60 s capped pass. Out: ms until the party moves (table: the dry give-up) or the rule gives up
// (non-table), -1 never; kneelAfterPass: looks the party knelt after the first pass ran out.
struct CapRun
{
    std::int64_t moved{ -1 };
    int          kneelAfterPass{};
};

auto capStuckRun(const bool table, const bool fixed, const bool lookExpires = true, const int healerMpp = 50) -> CapRun
{
    CapRun            out;
    preywin::CapStuck stuck;
    pullcap::BoundDry dry;
    std::int64_t      holdSince = 0;
    std::string       holdKey;
    bool              capped    = false;
    std::int64_t      cappedAt  = 0;
    bool              passed    = false;
    std::vector<partyready::ReadyMember> party(2);
    party[0].name   = "Thaddeus";
    party[0].healer = true;
    party[0].mpp    = healerMpp;
    party[1].name   = "Enoch";
    party[1].tank   = true;
    const bool low  = healerMpp < partyready::kHardHealerFloorMPP;
    for (std::int64_t now = kSec; now <= 60 * kMin; now += 10 * kSec)
    {
        // The look.
        if (lookExpires && partyready::capPassOver(capped, cappedAt, now))
        {
            capped = false;
        }
        bool barred  = false;
        bool capNone = false;
        if (partyready::capPassSoftOnly(capped && !stuck.gaveUp, true, healerMpp))
        {
            barred  = true; // the soft re-pick found nothing
            capNone = true;
        }
        else
        {
            barred = preywin::capHardBarred(stuck, true, low);
        }
        if (fixed && preywin::capStuckStep(stuck, barred, table, now) && !table && out.moved < 0)
        {
            out.moved = now;
        }
        const bool pullable = fixed ? !barred : true; // R36b: the hard target always counted as pullable
        const bool lifted   = table && fixed && barred;
        pullcap::boundDryStep(dry, lifted, pullable, fixed && barred, now, preywin::dryAfterMs());
        if (pullcap::boundGiveUpStep(dry, now) && out.moved < 0)
        {
            out.moved = now; // watchCampLevel: capDryGaveUp drops the camp
        }
        if (capNone)
        {
            continue; // returns before waitingOn
        }
        // waitingOn.
        if (partyready::capPassOver(capped, cappedAt, now))
        {
            capped = false;
        }
        if (capped)
        {
            continue;
        }
        const auto verdict = partyready::readyCheck(party, 0, partyready::healerFloorFor(true));
        if (verdict.hold == partyready::Hold::None)
        {
            holdSince = 0;
            holdKey.clear();
            continue;
        }
        if (partyready::readyHoldStep(holdSince, holdKey, "6:Thaddeus", now))
        {
            capped    = true;
            cappedAt  = now;
            passed    = true;
            holdSince = 0;
            holdKey.clear();
        }
        else if (passed && partyready::kneels(verdict.hold))
        {
            ++out.kneelAfterPass;
        }
    }
    return out;
}

void r36c()
{
    // Item 1: stuck forever before, moves within the cap + dry + give-up time now.
    check(capStuckRun(true, false).moved == -1, "R36b: table camp, VT+ only, healer under 70%: never moves (red)");
    const auto tableAt = capStuckRun(true, true).moved;
    check(tableAt > 0 && tableAt <= partyready::kReadyCapMs + preywin::dryAfterMs() + pullcap::kBoundGiveUpMs + kMin,
          "R36c: table camp, VT+ only, healer under 70%: dry, then the give-up drops the camp");
    const auto otherAt = capStuckRun(false, true).moved;
    check(otherAt > 0 && otherAt <= partyready::kReadyCapMs + preywin::capStuckGiveUpMs() + kMin,
          "R36c: non-table camp: the no-waive rule gives up after dry + give-up time");
    {
        preywin::CapStuck st;
        check(!preywin::capHardBarred(st, true, true), "not barred before a capped pass found nothing");
        preywin::capStuckStep(st, true, true, 5 * kMin);
        check(preywin::capHardBarred(st, true, true) && !preywin::capHardBarred(st, false, true), "barred: the hard target only, kept off the pass");
        check(!preywin::capHardBarred(st, true, false), "R36d: healer back at the hard floor: not barred");
        check(!preywin::capStuckStep(st, true, true, 60 * kMin), "a table camp never gives the rule up (the dry clock moves it)");
        check(!preywin::capStuckStep(st, false, false, 60 * kMin) && st.since == 5 * kMin, "a look with nothing barred keeps the clock (frozen)");
    }
    // R36d item 1: the pass expires in the look, so the HealerMP hold (kneel) runs between capped passes.
    check(capStuckRun(true, true, false, 55).kneelAfterPass == 0, "R36c: pass expired only in waitingOn: never kneels again after the first pass (red)");
    check(capStuckRun(true, true, true, 55).kneelAfterPass > 0, "R36d: healer at 55% kneels between capped passes");
    check(partyready::capPassOver(true, 0, partyready::kReadyCapPassMs + 1) && !partyready::capPassOver(true, 0, partyready::kReadyCapPassMs) &&
              !partyready::capPassOver(false, 0, kMin * 10),
          "capPassOver: 60 s");

    // Exempt healers: the caller passes 100 for a real player / trust / real-player party: no soft-only.
    check(!partyready::capPassSoftOnly(true, true, 100), "healers that can't rest (real players, trusts): exempt");

    // Item 2: the marked mobs roam out of reach (no family refusal), the mark lasts 30 min, the short cap skips lv12-13.
    {
        pullcap::ShortStall held;
        pullcap::ShortStall open;
        bool                heldFired = false;
        bool                openFired = false;
        for (std::int64_t now = kSec; now <= 30 * kMin; now += 10 * kSec)
        {
            if (preywin::familyOnly(false, false, true))
            {
                pullcap::CompStall    comp;
                partyready::LinkStall link;
                preywin::freezeStalls(held, comp, link); // stallsHeld: no shortStallStep
            }
            else
            {
                heldFired |= pullcap::shortStallStep(held, true, 3, false, true, now) != pullcap::StallEvent::None;
            }
            openFired |= pullcap::shortStallStep(open, true, 3, false, true, now) != pullcap::StallEvent::None;
        }
        check(openFired, "control: without the hold the short step-up fires");
        check(!heldFired && !held.notch && !pullcap::shortLifted(held), "R36c: mark here, marked mobs out of reach: no step-up or lift in 30 min");
    }
    // R36d item 2: a Full party (table camp) with a mark in the zone and only linking packs in the window (the link rule
    // may lift for it: no linkStuck). The stalls hold on the mark; the packs must start the dry clock.
    for (const bool fixed : { false, true })
    {
        pullcap::BoundDry dry;
        std::int64_t      moved = -1;
        for (std::int64_t now = kSec; now <= 30 * kMin && moved < 0; now += 10 * kSec)
        {
            const bool held      = preywin::familyOnly(false, false, true);
            const bool familyDry = preywin::familyDryRuns(true, false, false, false, true);
            const bool skip      = fixed ? preywin::familyDrySkips(familyDry, false, true) : false; // R36c: boundMob / linkStuck / familyMob only
            if (held && pullcap::boundDryStep(dry, familyDry, false, skip, now, preywin::dryAfterMs()))
            {
                moved = now;
            }
        }
        if (fixed)
        {
            check(moved > 0 && moved <= preywin::dryAfterMs() + kMin, "R36d: mark here, only linking packs: dry within the dry time (moves)");
        }
        else
        {
            check(moved < 0, "R36c: mark here, only linking packs: frozen, never dry (red)");
        }
    }
    check(!preywin::familyDrySkips(false, true, true), "no family dry: no family skip");
}

} // namespace

int main()
{
    mamhiLoop();
    partialAndWindow();
    readyFloor();
    r36b();
    r36c();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
