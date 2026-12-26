// LINKSAFE (PULL_SAFE + SOLO_PREY_SAFE): healer-capped window line, party link safety for linking families at every con
// above Even Match, lone-bot link safety with a bounded wait, the farm death grant book and the census columns.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/linksafe_test.cc -o /tmp/linksafe_test && /tmp/linksafe_test

#include "bot_prey_window.h"
#include "bot_pull_safe.h"
#include "bot_solo_prey.h"
#include "tests/base_exp_table.h"

#include <iostream>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    if (ok)
    {
        ++gPassed;
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots;
using partycomp::Member;

auto exp(const int level, const int mob) -> std::uint32_t
{
    return testexp::baseExp(level, mob);
}

auto conAt(const int level, const int mob) -> SoloCon
{
    return preywin::conOf(level, mob, exp);
}

auto fullTop(const int level) -> int
{
    return preywin::conWindow(preywin::Tier::Full, level, exp).hi;
}

void testHealerCap()
{
    // Zatah: WHM13 + RDM16 + RDM18 at avg 16: the WHM is the main healer, the window is the avg-15 party's.
    const std::vector<Member> zatah{ { partycomp::kWHM, 13 }, { partycomp::kRDM, 16 }, { partycomp::kRDM, 18 }, { 1, 17 }, { 1, 16 }, { 2, 16 } };
    const auto                zh = pullsafe::mainHealerLevel(zatah);
    check(zh == 13, "Zatah: the main healer is the WHM13");
    check(pullsafe::ceilingLevel(16, zh) == 15, "Zatah: sized as avg 15");
    check(fullTop(pullsafe::ceilingLevel(16, zh)) == fullTop(15) && fullTop(15) < fullTop(16), "Zatah: the top is the avg-15 party's, not 16's");
    check(fullTop(15) == 21 && fullTop(16) == 22, "Zatah: the live line 'avg 16: pulls up to lv21' is the capped top (uncapped is lv22)");
    // Ferris: WHM11 + RDM18 at avg 16: 11 + 2 = 13, clamped to 16 - 2 = 14.
    const std::vector<Member> ferris{ { partycomp::kWHM, 11 }, { partycomp::kRDM, 18 }, { 1, 17 }, { 1, 16 }, { 2, 16 }, { 6, 18 } };
    check(pullsafe::ceilingLevel(16, pullsafe::mainHealerLevel(ferris)) == 14, "Ferris: sized as avg 14 (the 2-level clamp)");
    check(fullTop(14) == 20, "Ferris: pulls up to lv20");
    // The window line says the cap.
    check(pullsafe::sizedNote(16, 13) == ", healer lv13: sized as avg 15", "line: Zatah's note");
    check(pullsafe::sizedNote(16, 11) == ", healer lv11: sized as avg 14", "line: Ferris's note");
    check(pullsafe::sizedNote(17, 15).empty(), "line: WHM15 at avg 17 is not a cap (15 + 2)");
    check(pullsafe::sizedNote(16, std::nullopt).empty(), "line: no healer, no note");
    // The line is said again when the top moves while Full (a healer lost, a level gained), not only on open/close.
    // Review fix: a top move while Full is said at most once per kWindowRelogMs; open / close always.
    constexpr std::int64_t kT = 1'000'000;
    check(pullsafe::windowLineDue(true, 1, 1, 22, 21, kT, kT + pullsafe::kWindowRelogMs), "line: Full, top 22 -> 21 after 60 s: said again");
    check(!pullsafe::windowLineDue(true, 1, 1, 22, 21, kT, kT + pullsafe::kWindowRelogMs - 1), "line: Full, top moves within 60 s: quiet");
    check(!pullsafe::windowLineDue(true, 1, 1, 21, 21, kT, kT + 10 * pullsafe::kWindowRelogMs), "line: Full, same top: quiet");
    check(pullsafe::windowLineDue(true, -1, 1, -1, 21, kT, kT + 1), "line: Full opens: said at once");
    check(pullsafe::windowLineDue(true, 1, 0, 21, 18, kT, kT + 1), "line: no longer Full: said at once");
    check(!pullsafe::windowLineDue(true, 0, 0, 18, 17, kT, kT + 10 * pullsafe::kWindowRelogMs), "line: not Full, top moves: quiet (as before)");
    check(!pullsafe::windowLineDue(false, 1, 1, 22, 21, kT, kT + 10 * pullsafe::kWindowRelogMs), "switch off: only open/close is said (old rule)");
    check(!pullsafe::windowLineDue(false, -1, 0, -1, 18, kT, kT + 1), "switch off: never-Full is quiet (old rule)");
}

void testPartyLinks()
{
    // Rauois (Valkurm, avg 15 at the pull): Damselfly lv20 is VT and links; a second Damselfly on the path.
    const int avg = 15;
    check(conAt(avg, 20) == SoloCon::VeryTough, "Rauois: Damselfly lv20 is VT at avg 15");
    pullsafe::TargetFacts fly;
    fly.on          = true;
    fly.con         = conAt(avg, 20);
    fly.familyLinks = true;
    fly.tableCamp   = true;
    fly.rowTarget   = true;
    check(pullsafe::needsScan(true, fly.con, true), "a linking family at VT is scanned");
    fly.linkers = 1;
    check(pullsafe::refuseOf(fly) == pullsafe::Refuse::Link, "Rauois: VT Damselfly with a linker on its path: refused");
    fly.linkers   = 0;
    fly.aggroNear = true;
    check(pullsafe::refuseOf(fly) == pullsafe::Refuse::Aggro, "VT linking family with an aggressive mob in link range: refused");
    fly.aggroNear = false;
    check(pullsafe::refuseOf(fly) == pullsafe::Refuse::None, "a lone VT Damselfly is pullable");
    // Tough also scanned; Even Match and below not.
    check(pullsafe::needsScan(true, SoloCon::Tough, true), "Tough linking family: scanned");
    check(!pullsafe::needsScan(true, SoloCon::EvenMatch, true), "Even Match: not scanned");
    check(!pullsafe::needsScan(true, SoloCon::DecentChallenge, true), "Decent: not scanned");
    // Unlinked families keep today's rule (IT only).
    check(!pullsafe::needsScan(true, SoloCon::VeryTough, false), "VT unlinked family: today's rule (no scan)");
    check(pullsafe::needsScan(true, SoloCon::IncrediblyTough, false), "IT unlinked family: scanned as before");
    // Off-row stays an IT rule only.
    pullsafe::TargetFacts offRow = fly;
    offRow.rowTarget = false;
    check(pullsafe::refuseOf(offRow) == pullsafe::Refuse::None, "VT off-row linking mob: off-row is IT only");
    offRow.con = SoloCon::IncrediblyTough;
    check(pullsafe::refuseOf(offRow) == pullsafe::Refuse::OffRow, "IT off-row: refused (as before)");
    // Switch off: nothing.
    pullsafe::TargetFacts off = fly;
    off.on      = false;
    off.linkers = 3;
    check(pullsafe::refuseOf(off) == pullsafe::Refuse::None, "switch off: never refused");
    check(!pullsafe::needsScan(false, SoloCon::VeryTough, true), "switch off: no scan");
    // The skip line names the con.
    check(std::string(pullsafe::refuseText(pullsafe::Refuse::Link, SoloCon::IncrediblyTough)) == "an IT pull with a linking mob on its path", "text: IT as before");
    check(std::string(pullsafe::refuseText(pullsafe::Refuse::Link, SoloCon::VeryTough)) == "a VT pull of a linking family with a linking mob on its path",
          "text: VT link");
    check(std::string(pullsafe::refuseText(pullsafe::Refuse::Aggro, SoloCon::Tough)) == "a T pull of a linking family with an aggressive mob in link range",
          "text: T aggro");
    // Census by con.
    pullsafe::Census c;
    pullsafe::noteRefusal(c, pullsafe::Refuse::Link, 1, SoloCon::Tough);
    pullsafe::noteRefusal(c, pullsafe::Refuse::Link, 2, SoloCon::VeryTough);
    pullsafe::noteRefusal(c, pullsafe::Refuse::Aggro, 3, SoloCon::VeryTough);
    pullsafe::noteRefusal(c, pullsafe::Refuse::Link, 3, SoloCon::VeryTough); // the same mob: once
    pullsafe::noteRefusal(c, pullsafe::Refuse::Link, 4, SoloCon::IncrediblyTough);
    pullsafe::noteRefusal(c, pullsafe::Refuse::OffRow, 5, SoloCon::IncrediblyTough);
    check(pullsafe::censusText(c) == "bots: pullsafe hour: it-pulls 0, refused link 4 (T 1, VT 2, IT 1), healer cap 0, off-row 1", "census: " + pullsafe::censusText(c));
}

void testLoneLinks()
{
    using namespace soloprey;
    // Bot at the origin, target 20 yalms east; link radius 10.
    check(mateLinks(25.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f), "a mate 5 yalms past the target links");
    check(mateLinks(10.0f, 0.0f, 8.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f), "a mate 8 yalms off the path links");
    check(!mateLinks(10.0f, 0.0f, 12.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f), "a mate 12 yalms off the path does not");
    check(!mateLinks(35.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f), "a mate 15 yalms past the target does not");
    check(!mateLinks(-15.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f), "a mate 15 yalms behind the bot does not");
    check(!mateLinks(20.0f, 15.0f, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f), "a mate 15 yalms above (another floor) does not");
    check(mateLinks(20.0f, 0.0f, 3.0f, 20.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 10.0f), "bot standing on the target: the ring around it");

    // The bounded wait.
    LinkWait w;
    check(linkWaitStep(w, true, 1'000) == WaitStep::Start, "wait: first refusal starts the wait");
    check(linkWaitStep(w, true, 60'000) == WaitStep::Wait, "wait: still waiting at 59 s");
    check(linkWaitStep(w, true, 1'000 + kLinkWaitMs) == WaitStep::GiveUp, "wait: gives up at 2 min");
    check(w.since == 0, "wait: cleared after the give-up");
    check(linkWaitStep(w, true, 2'000 + kLinkWaitMs) == WaitStep::Start, "wait: a new pick starts a new wait");
    check(linkWaitStep(w, false, 3'000 + kLinkWaitMs) == WaitStep::None && w.since == 0, "wait: a safe pick ends it");

    // Review fix: the "another spot" move skips spawns near a spot this farm already refused, so a third spawn is tried;
    // with every known spawn refused there is none (the caller ends the farm with "no mob").
    {
        const Xz              bot{ 0.0f, 0.0f };
        const std::vector<Xz> spawns{ { 60.0f, 0.0f }, { 120.0f, 0.0f }, { 200.0f, 0.0f }, { 5.0f, 0.0f } };
        std::vector<Xz>       refused;
        check(pickOtherSpawn(spawns, bot, refused, 30.0f) == 0, "spot: nearest spawn outside hunt range");
        noteRefusedSpot(refused, { 0.0f, 0.0f });
        noteRefusedSpot(refused, { 61.0f, 2.0f }); // A refused, then B (spawn 0's field)
        check(pickOtherSpawn(spawns, { 61.0f, 2.0f }, refused, 30.0f) == 1, "spot: from B, A and B are out: the third spawn");
        noteRefusedSpot(refused, { 118.0f, 0.0f });
        check(pickOtherSpawn(spawns, { 118.0f, 0.0f }, refused, 30.0f) == 2, "spot: then the fourth field");
        noteRefusedSpot(refused, { 200.0f, 1.0f });
        check(pickOtherSpawn(spawns, { 200.0f, 1.0f }, refused, 30.0f) == -1, "spot: every known spawn refused: none (farm ends)");
        std::vector<Xz> many;
        for (int i = 0; i < 40; ++i)
        {
            noteRefusedSpot(many, { static_cast<float>(i * 100), 0.0f });
        }
        check(many.size() == kRefusedSpotsMax, "spot: the list is bounded");
    }

    // The zone-118 list: only Bogy (aggressive at night, kills without linking). The rabbits and dhalmels are the link rule's.
    check(familyAvoided(kBuburimu, "Bogy", "Bogy"), "list: Bogy kept (aggro avoid)");
    check(!familyAvoided(kBuburimu, "Mighty Rarab", "Mighty_Rarab"), "list: Mighty Rarab now the general link rule");
    check(!familyAvoided(kBuburimu, "Bull Dhalmel", "Bull_Dhalmel"), "list: Bull Dhalmel now the general link rule");

    // Census.
    Census census;
    census.add(Refuse::Link, 1, 100);
    census.add(Refuse::Link, 1, 100);
    census.add(Refuse::Link, 2, 100);
    census.add(Refuse::Family, 3, 7);
    census.addWait();
    census.addWait();
    census.addGaveUp();
    census.addGrant();
    check(census.line() == "bots: soloprey hour: refused 3 (window 0, rest 0, family 1, link 2), link waits 2, gave up 1, farm grants 1", "census: " + census.line());
    census.clear();
    check(census.line() == "bots: soloprey hour: refused 0 (window 0, rest 0, family 0, link 0), link waits 0, gave up 0, farm grants 0", "census cleared");
}

void testFarmDeaths()
{
    using namespace soloprey;
    constexpr std::int64_t kH = 60 * 60 * 1000;
    FarmDeathBook          book;
    check(book.note(1, 880, 10 * kH) == 1, "farm deaths: first death");
    check(book.note(1, 881, 10 * kH + 1) == 1, "farm deaths: another item counts on its own");
    check(book.note(2, 880, 10 * kH + 2) == 1, "farm deaths: another bot counts on its own");
    check(book.note(1, 880, 12 * kH + 1) == 1, "farm deaths: 2 h + 1 ms later: the first has aged out");
    check(book.note(1, 880, 13 * kH) == 2, "farm deaths: second within 2 h");
    check(farmZoneDeath(true, 103, 103) && !farmZoneDeath(true, 103, 102) && !farmZoneDeath(false, 0, 103),
          "farm deaths: only a death in the farm's zone counts (not on the walk there)");
    check(grantDue(book.note(3, 5, 1), true), "grant: fix69 one death grants");
    check(grantDue(2, true), "grant: two deaths with grants on");
    check(grantText("Ann", "Crab Apron x1", "farm too hard solo") == "bots: Ann granted Crab Apron x1 (unblock: farm too hard solo, review later)", "grant: fix69 too-hard text");
    check(!grantDue(2, false), "grant: grants off, never");
    book.ban(1, 880, 13 * kH);
    check(book.banned(1, 880, 13 * kH + 1), "ban: the same farm is not started again");
    check(!book.banned(1, 881, 13 * kH + 1), "ban: another item is fine");
    check(!book.banned(2, 880, 13 * kH + 1), "ban: another bot is fine");
    check(book.banned(1, 880, 19 * kH - 1), "ban: still on at 5 h 59");
    check(!book.banned(1, 880, 19 * kH), "ban: over at 6 h");
    check(book.note(1, 880, 13 * kH + 5) == 1, "ban: the grant cleared that farm's deaths");
    check(grantQty(10, 3) == 7 && grantQty(6, 9) == 1 && grantQty(0, 0) == 1, "grant: what the goal still needs, at least 1");
    check(grantText("Ann", "Hare Meat x7") == "bots: Ann granted Hare Meat x7 (unblock: died farming it, review later)", "grant: the line");
}

} // namespace

int main()
{
    testHealerCap();
    testPartyLinks();
    testLoneLinks();
    testFarmDeaths();
    std::cout << "linksafe_test: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
