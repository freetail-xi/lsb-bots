// S415 R27 item 4: the idle-party reason classifier (bot_idle_party.h). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/idle_party_test.cc -o /tmp/idle_party_test && /tmp/idle_party_test

#include "bot_idle_party.h"

#include <iostream>
#include <string>

namespace
{
int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    (ok ? gPassed : gFailed) += 1;
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::idleparty;

auto camp() -> Facts
{
    Facts f;
    f.hasCamp = true;
    f.members = 2;
    return f;
}
} // namespace

int main()
{
    {
        auto f    = camp();
        f.waitKey = "toofew:2";
        const auto v = classify(f);
        check(v.state == State::AtCamp && v.reason == "too few here (2)" && v.category == "too few here", "camp, too few here (2)");
    }
    {
        auto f    = camp();
        f.waitKey = "rest full";
        check(classify(f).reason == "rest to full", "camp, rest to full");
    }
    {
        auto f     = camp();
        f.waitKey  = "away:Sevden";
        f.away     = "Sevden";
        f.awayZone = 241;
        check(classify(f).reason == "waiting for Sevden to arrive (zone 241)", "camp, away member with its zone");
        f.away.clear();
        check(classify(f).reason == "waiting for Sevden to arrive", "camp, away key without a member found");
    }
    {
        auto f    = camp();
        f.waitKey = "ready:mp:Ajido";
        const auto v = classify(f);
        check(v.reason == "ready hold ready:mp:Ajido" && v.category == "ready hold", "camp, ready hold");
        f.waitKey = "dead:Shishilaru";
        check(classify(f).category == "ready hold", "camp, dead member is a ready hold");
    }
    {
        auto f     = camp();
        f.nothing  = true;
        f.capTop   = 10;
        f.shortCap = true;
        f.compCap  = true;
        check(classify(f).reason == "nothing pullable (cap lv10, short/comp)", "camp, nothing pullable with caps");
        f.shortCap = f.compCap = false;
        check(classify(f).reason == "nothing pullable (cap lv10)", "camp, nothing pullable, no cap named");
        f.waitKey = "nothing";
        f.linkCap = true;
        check(classify(f).reason == "nothing pullable (cap lv10, link)", "camp, the 'nothing' wait key");
    }
    {
        auto f      = camp();
        f.gathering = true;
        f.waitKey   = "gather:2/4";
        const auto v = classify(f);
        check(v.state == State::Gathering && v.reason == "waiting for the party (2/4 at camp)", "gathering at camp");
    }
    {
        auto f = camp();
        check(classify(f).reason == "unknown", "camp, no fact: unknown");
        f.waitKey = "fight";
        check(classify(f).reason == "fighting", "camp, fighting");
    }
    {
        auto f = camp();
        f.busy = "mission";
        f.waitKey = "toofew:1";
        check(classify(f).reason == "leader busy (mission)", "leader busy beats every hold");
    }
    {
        Facts f;
        f.recruiting = true;
        f.members    = 4;
        check(classify(f).state == State::Forming && classify(f).reason == "recruiting (4 members)", "forming, recruiting");
        f.note = "no healer / recruiting";
        check(classify(f).reason == "no healer / recruiting", "forming, the healer hold note");
    }
    {
        Facts f;
        f.heading  = true;
        f.recruiting = true;
        f.away     = "Fatah";
        f.awayZone = 0;
        const auto heading = classify(f);
        check(heading.state == State::Heading && heading.reason == "no camp yet (heading out / walking)" && heading.category == "no camp yet",
              "heading, no pull: no camp yet, not waiting for the member");
        f.away.clear();
        check(classify(f).reason == "on the way to camp", "heading, nothing else");
    }
    {
        Facts f;
        f.arrived = true;
        f.here    = 3;
        f.members = 6;
        f.away    = "Rongel";
        f.town    = false;
        const auto v = classify(f);
        check(v.state == State::Arrived && v.reason == "arrived, waiting for members (3 here)" && v.category == "arrived waiting",
              "arrived, waiting for members, not in the field with no camp");
        check(stateName(v.state, false) != "in the field with no camp", "arrived state is not the no-camp name");
        f.busy = "shop";
        check(classify(f).reason == "leader busy (shop)", "arrived, leader busy still wins");
    }
    {
        Facts f;
        f.town = true;
        f.note = "no camp to head to";
        check(classify(f).state == State::NoCamp && classify(f).reason == "no camp to head to", "town, no camp to head to");
        check(stateName(State::NoCamp, true) == "in town with no camp" && stateName(State::NoCamp, false) == "in the field with no camp", "no-camp names");
        f.note.clear();
        check(classify(f).reason == "unknown", "town, nothing known: unknown");
    }
    {
        const std::int64_t m = 60'000;
        check(!lineDue(0, 0, 9 * m), "idle 9 min: no line");
        check(lineDue(0, 0, 10 * m), "idle 10 min: a line");
        check(!lineDue(0, 10 * m, 10 * m + 59'999) && lineDue(0, 10 * m, 11 * m), "one line per minute");
        check(!lineDue(12 * m, 11 * m, 13 * m), "a pull restarts idle");
    }
    {
        std::map<std::string, int> c{ { "at camp", 3 }, { "forming (recruiting)", 1 }, { "gathering at camp", 3 } };
        check(countsText(c) == "at camp 3, gathering at camp 3, forming (recruiting) 1", "summary counts, largest first");
        check(countsText({}) == "none", "summary, empty");
    }

    // ---- S415 R32: a leader's shop trip ----
    {
        using bots::idleparty::LeadShopFacts;
        using bots::idleparty::leadDropsShop;
        LeadShopFacts f;
        f.on    = true;
        f.leads = true;
        check(!leadDropsShop(f), "R32 shop: leader recruiting in town, trip begun after, same zone: kept");
        f.tripBefore = true;
        check(leadDropsShop(f), "R32 shop: trip from before the recruit row: dropped (begins recruiting)");
        f.tripBefore = false;
        f.campOrOut  = true;
        check(leadDropsShop(f), "R32 shop: party holds a camp / heads out: dropped");
        f.campOrOut = false;
        f.otherZone = true;
        check(leadDropsShop(f), "R32 shop: vendor in another zone: dropped");
        f.leads = false;
        check(!leadDropsShop(f), "R32 shop: not leading: the member rules (onShopTrip) apply, not this");
        f.leads = true;
        f.on    = false;
        check(!leadDropsShop(f), "R32 shop: switch off: kept");
        f.on        = true;
        f.campOrOut = true;
        f.errand    = true;
        check(!leadDropsShop(f), "R33 shop: the first-spell errand at camp, other zone: kept (item 6)");
        f.tripBefore = true;
        check(!leadDropsShop(f), "R33 shop: the first-spell errand begun before the row: kept");
        f.errand = false;
        check(leadDropsShop(f), "R33 shop: not an errand: dropped as before");
    }
    {
        Facts f;
        f.subhelp = true;
        f.members = 6;
        f.town    = false;
        const auto v = classify(f);
        check(v.reason == "subjob help farm" && v.category == "subjob help farm", "subjob help farm reason");
        check(stateName(v.state, f.town) == "subjob help farm", "subjob help farm state");
        check(stateName(v.state, f.town) != "in the field with no camp", "subjob help is not a no-camp party");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
