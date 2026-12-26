// LINKSCAN (LINK_SCAN_ALL): bot_pull_safe.h with the link rule of bot_party_ready.h and the clock of bot_pull_clock.h.
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/linkscan_test.cc -o /tmp/linkscan_test && /tmp/linkscan_test

#include "bot_prey_window.h"
#include "bot_pull_clock.h"
#include "bot_pull_safe.h"
#include "tests/base_exp_table.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots;

auto conAt(const int level, const int mob) -> SoloCon
{
    return preywin::conOf(level, mob, [](const int a, const int b) -> std::uint32_t { return testexp::baseExp(a, b); });
}

// The study's case: Sadfly lv27, party of six at 28, one mate 8 yalms off the path (link radius 10).
auto sadfly(const bool nobodySleeps) -> pullsafe::TargetFacts
{
    pullsafe::TargetFacts f;
    f.on          = true;
    f.con         = conAt(28, 27);
    f.familyLinks = true;
    f.linkAll     = nobodySleeps;
    f.linkers     = partyready::linksOnPath(8.0f * 8.0f, pullsafe::scanRadius(true, 10.0f), 0.0f) ? 1 : 0;
    return f;
}

void study()
{
    check(conAt(28, 27) <= SoloCon::EvenMatch, "a lv27 fly is Even Match or lower to an average of 28");
    check(partyready::linkRule(6, 1, 27, 33) == partyready::LinkRule::Ok, "the link rule lets six take it with one mate");
    check(sadfly(true).linkers == 1, "a mate 8 yalms away is on the path");
    check(pullsafe::refuseOf(sadfly(false)) == pullsafe::Refuse::None, "somebody can sleep, or the switch is off: pulled as before");
    check(pullsafe::refuseOf(sadfly(true)) == pullsafe::Refuse::Link, "nobody can sleep: refused");
    auto lone    = sadfly(true);
    lone.linkers = 0;
    check(pullsafe::refuseOf(lone) == pullsafe::Refuse::None, "a lone fly is still pulled");
    lone.aggroNear = true;
    check(pullsafe::refuseOf(lone) == pullsafe::Refuse::None, "the aggressive-neighbour rule keeps its cons");
    auto worm        = sadfly(true);
    worm.familyLinks = false;
    check(pullsafe::refuseOf(worm) == pullsafe::Refuse::None, "a family that does not link: unchanged");
    auto off = sadfly(true);
    off.on   = false;
    check(pullsafe::refuseOf(off) == pullsafe::Refuse::None, "not judged by PULL_SAFE (solo, asked for, a real player's party): unchanged");
    bool same = true;
    for (int c = 0; c <= static_cast<int>(SoloCon::IncrediblyTough); ++c)
    {
        const auto con = static_cast<SoloCon>(c);
        same           = same && pullsafe::needsScan(true, con, true) == (con > SoloCon::EvenMatch) && pullsafe::needsScan(true, con, true, true) &&
               pullsafe::needsScan(true, con, false, true) == pullsafe::needsScan(true, con, false);
    }
    check(same, "without it the scan's cons are as before, with it every con of a linking family");
    check(std::string(pullsafe::refuseText(pullsafe::Refuse::Link, SoloCon::EvenMatch, true)).find("nobody here can sleep one") != std::string::npos,
          "the skip line says why");
}

// One look a second: the dry step reads the camp clock, then the look steps it, as pull() does.
struct Camp
{
    pullclock::Clock  clock;
    pullsafe::LinkDry dry;
    std::int64_t      now{ 1000 };

    auto look(const bool refused, const pullclock::Reason why) -> bool
    {
        now += 1000;
        const bool lifted = pullsafe::linkDryStep(dry, refused, clock.idleMs);
        pullclock::step(clock, why, now);
        return lifted;
    }
    auto run(const int seconds, const bool refused, const pullclock::Reason why) -> int
    {
        int lifts = 0;
        for (int i = 0; i < seconds; ++i)
        {
            lifts += look(refused, why) ? 1 : 0;
        }
        return lifts;
    }
};

void starving()
{
    using pullclock::Reason;
    Camp c;
    check(c.run(175, true, Reason::OnlyUnsafe) == 0 && !c.dry.lifted, "under 3 minutes of refusals: the rule holds");
    check(c.run(10, true, Reason::OnlyUnsafe) == 1 && c.dry.lifted, "3 minutes: lifted, said once");
    check(pullclock::dueOf(c.clock) == pullclock::Due::None, "before the camp clock moves the party");
    check(c.run(600, true, Reason::OnlyUnsafe) == 0 && c.dry.lifted, "it stays lifted at this camp");

    Camp empty;
    empty.run(170, false, Reason::NothingUp);
    check(empty.run(60, true, Reason::OnlyUnsafe) == 0, "time with nothing up is not this rule's");

    Camp rest;
    rest.run(100, true, Reason::OnlyUnsafe);
    rest.run(600, true, Reason::Resting);
    check(!rest.dry.lifted, "a rest does not count");
    check(rest.run(90, true, Reason::OnlyUnsafe) == 1, "and does not start it over");

    Camp pulled;
    pulled.run(150, true, Reason::OnlyUnsafe);
    pulled.look(false, Reason::Pulled);
    check(pulled.run(150, true, Reason::OnlyUnsafe) == 0, "a landed pull starts it over");
}

// One pullable fly whose mate comes near on every trip: 30 s out, dropped at the opening, hidden for 2 min, again.
void onePullable()
{
    using pullclock::Reason;
    Camp         c;
    std::int64_t liftedAt = 0;
    const auto   start    = c.now;
    for (int cycle = 0; cycle < 5 && liftedAt == 0; ++cycle)
    {
        const auto left = c.now;
        c.now += 30'000;
        pullclock::onPullFailed(c.clock, left, c.now);
        bool dropped = true;
        for (int s = 0; s < 120 && liftedAt == 0; ++s)
        {
            liftedAt = c.look(pullsafe::linkRefused(dropped, false, false, true), Reason::NothingUp) ? c.now : 0;
            dropped  = false;
        }
        if (liftedAt == 0)
        {
            c.look(pullsafe::linkRefused(false, true, false, false), Reason::Resting); // it is picked again
        }
    }
    check(liftedAt != 0 && liftedAt - start < 4 * 60'000, "one pullable linker, dropped at each opening: lifted within 4 minutes");
    check(pullclock::dueOf(c.clock) == pullclock::Due::None, "before the camp clock moves the party");
    check(!pullsafe::linkRefused(false, true, true, true), "something else to pull: not refused");
    check(!pullsafe::linkRefused(false, false, false, false), "nothing up at all: not this rule's");
}

void census()
{
    pullsafe::Census c;
    const auto       label = [](const std::uint16_t f) { return f == 1 ? std::string("Fly") : std::string("Bat"); };
    check(pullsafe::linkScanText(c, label) == "bots: linkscan hour: refused none; lifted at 0 camps", "an empty hour");
    c.linkAll[1] = { 10, 11 };
    c.linkAll[2] = { 20 };
    c.linkLifts  = 1;
    check(pullsafe::linkScanText(c, label) == "bots: linkscan hour: refused Fly 2, Bat 1; lifted at 1 camps", "by family");
    pullsafe::censusReset(c, 5);
    check(c.linkAll.empty() && c.linkLifts == 0, "the next hour starts empty");
}

} // namespace

int main()
{
    study();
    starving();
    onePullable();
    census();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
