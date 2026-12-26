// PARTY_COHESION. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_cohesion_test.cc -o /tmp/party_cohesion_test && /tmp/party_cohesion_test

#include "bot_cohesion.h"

#include <iostream>
#include <string>
#include <vector>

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

namespace co = bots::cohesion;

// Beryl, Qufim, 41.5.74: the leader homepointed to Bastok, 5 members still at the Qufim camp.
auto beryl() -> co::HandFacts
{
    co::HandFacts f;
    f.on         = true;
    f.botOnly    = true;
    f.campHeld   = true;
    f.leaderAway = true;
    f.atCamp     = 5;
    f.nowMs      = 3'600'000;
    f.leaderReady = true;
    f.awayMs      = co::kSettleMs;
    return f;
}

auto member(const std::uint32_t id, const int level, const bool healer, const bool tank) -> co::Heir
{
    co::Heir h;
    h.id     = id;
    h.level  = level;
    h.healer = healer;
    h.tank   = tank;
    h.ok     = true;
    return h;
}

// Rikura, Gusgen, 41.5.74: a camped member of a bot party.
auto sayomu(const co::Drift kind) -> co::DriftFacts
{
    co::DriftFacts f;
    f.on     = true;
    f.camped = true;
    f.kind   = kind;
    return f;
}

int main()
{
    // Item 1: the hand-off rule.
    check(co::handDue(beryl()), "Beryl: leader away, 5 at camp: hand off");
    {
        auto f = beryl();
        f.on   = false;
        check(!co::handDue(f), "off: no hand-off");
    }
    {
        auto f    = beryl();
        f.botOnly = false;
        check(!co::handDue(f), "a real player in the party: no hand-off");
    }
    {
        auto f   = beryl();
        f.atCamp = 2;
        check(!co::handDue(f), "2 at camp: keep today's behaviour");
        f.atCamp = co::kMinAtCamp;
        check(co::handDue(f), "3 at camp: hand off");
    }
    {
        auto f       = beryl();
        f.leaderAway = false;
        check(!co::handDue(f), "leader at the camp zone: no hand-off");
    }
    {
        auto f     = beryl();
        f.campHeld = false;
        check(!co::handDue(f), "no camp and no head-out: no hand-off");
    }
    {
        auto f       = beryl();
        f.lastHandMs = f.nowMs - co::kHandGapMs + 1;
        check(!co::handDue(f), "a hand-off under 10 min ago: hold");
        f.lastHandMs = f.nowMs - co::kHandGapMs;
        check(co::handDue(f), "10 min after the last hand-off: hand off again");
    }

    // Fix round 2: settle time, a leader still zoning or in an event.
    {
        auto f   = beryl();
        f.awayMs = co::kSettleMs - 1;
        check(!co::handDue(f), "away under 45 s: wait");
        f.awayMs = co::kSettleMs;
        check(co::handDue(f), "away 45 s: hand off");
    }
    {
        auto f        = beryl();
        f.leaderReady = false;
        check(!co::handDue(f), "leader zoning or in an event: no hand-off");
    }
    {
        co::AwayClock c;
        c = co::stepAway(c, true, 1000);
        check(co::awayAgeMs(c, 1000) == 0, "first away look starts the clock");
        c = co::stepAway(c, true, 1000 + co::kSettleMs);
        check(co::awayAgeMs(c, 1000 + co::kSettleMs) == co::kSettleMs, "the clock keeps its start");
        c = co::stepAway(c, false, 2000 + co::kSettleMs);
        check(co::awayAgeMs(c, 2000 + co::kSettleMs) == 0, "back at the camp zone clears it");
        c = co::stepAway(c, true, 5000 + co::kSettleMs);
        check(co::awayAgeMs(c, 6000 + co::kSettleMs) == 1000, "away again starts over");
    }
    // Fix round 1: the hand did not land (the server dropped the 0x077): no cleanup, no stamp, no log.
    check(!co::handLanded(true), "still the leader after the send: the hand did not land");
    check(co::handLanded(false), "another leader after the send: clean up");

    // Heir: healer or tank first, then the highest level.
    {
        std::vector<co::Heir> at{ member(1, 24, false, false), member(2, 21, true, false), member(3, 23, false, true) };
        check(co::pickHeir(at) == 3, "tank lv23 over healer lv21 and a lv24 damage dealer");
    }
    {
        std::vector<co::Heir> at{ member(1, 24, false, false), member(2, 21, true, false) };
        check(co::pickHeir(at) == 2, "healer over a higher damage dealer");
    }
    {
        std::vector<co::Heir> at{ member(1, 22, false, false), member(2, 24, false, false), member(3, 23, false, false) };
        check(co::pickHeir(at) == 2, "no healer or tank: the highest level");
    }
    {
        std::vector<co::Heir> at{ member(7, 22, true, false), member(5, 22, true, false) };
        check(co::pickHeir(at) == 5, "a tie: the lower id, so the pick is stable");
    }
    {
        auto a = member(1, 30, true, true);
        a.ok   = false;
        std::vector<co::Heir> at{ a, member(2, 20, false, false) };
        check(co::pickHeir(at) == 2, "a member who cannot lead is skipped");
    }
    {
        auto a = member(1, 30, true, true);
        a.ok   = false;
        std::vector<co::Heir> at{ a };
        check(co::pickHeir(at) == 0, "nobody can lead: 0, keep today's behaviour");
    }

    // Item 2: no drift from a running camp.
    check(co::driftBlocked(sayomu(co::Drift::Shop)), "camped member: the wage shop trip is blocked");
    check(co::driftBlocked(sayomu(co::Drift::Zone)), "camped member: the outpost supply walk is blocked");
    check(co::driftBlocked(sayomu(co::Drift::Farm)), "camped member: a farm is blocked");
    check(co::driftBlocked(sayomu(co::Drift::Citizen)), "camped member: a citizen trip is blocked");
    {
        auto f = sayomu(co::Drift::Shop);
        f.on   = false;
        check(!co::driftBlocked(f), "off: the shop trip goes, today's behaviour");
    }
    {
        auto f       = sayomu(co::Drift::Zone);
        f.realPlayer = true;
        check(!co::driftBlocked(f), "a real player in the party: unchanged");
    }
    {
        auto f   = sayomu(co::Drift::Zone);
        f.helper = true;
        check(!co::driftBlocked(f), "a subjob helper: unchanged");
    }
    {
        auto f   = sayomu(co::Drift::Shop);
        f.camped = false;
        check(!co::driftBlocked(f), "party not camped (walking, forming): not this hold");
    }

    // Fix round 4: the wage trip is refused before it is built.
    check(co::wageMayBuild(true, false, false), "between pulls, no trip, not held: build");
    check(!co::wageMayBuild(true, false, true), "camped member: not built at all");
    check(!co::wageMayBuild(false, false, false), "not between pulls: no build");
    check(!co::wageMayBuild(true, true, false), "a trip already set: no second build");

    // Item 3: the hour line. SMALLFIX: distinct bots per kind, not every blocked call; split at camp / head-out.
    {
        co::Hour h;
        h.noteHand();
        for (int tick = 0; tick < 600; ++tick)
        {
            h.noteDrift(co::Drift::Shop, 11, false); // one bot asking every tick (.76 "shop 1203")
        }
        h.noteDrift(co::Drift::Shop, 12, false);
        h.noteDrift(co::Drift::Zone, 13, true);
        h.noteDrift(co::Drift::Zone, 13, true);
        const auto line = co::hourLine(h);
        check(line == "bots: party cohesion hour: hand-offs 1, blocked drifts shop 2 farm 0 citizen 0 zone 1 (bots at camp 2, head-out 1)",
              "hour line text: distinct bots, at camp / head-out split");
        h.noteDrift(co::Drift::Farm, 11, false);
        check(co::hourLine(h).ends_with("farm 1 citizen 0 zone 1 (bots at camp 2, head-out 1)"), "a second kind counts the bot there once more, not at camp");
        h.noteDrift(co::Drift::Count, 99, true);
        check(co::hourLine(h).ends_with("(bots at camp 2, head-out 1)"), "no kind past Count");
        h.clear();
        check(co::hourLine(h) == "bots: party cohesion hour: hand-offs 0, blocked drifts shop 0 farm 0 citizen 0 zone 0 (bots at camp 0, head-out 0)",
              "hour clears");
    }

    // Item 4: the blocked line names the head-out walk.
    check(std::string(co::driftWhere(true)) == "is heading out", "head-out: heading out");
    check(std::string(co::driftWhere(false)) == "is camped", "at camp: camped");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
