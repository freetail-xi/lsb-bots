// HEALERLOOT (HEALER_LOOT_FIRST): bot_healer_loot.h, with bot_sell_loot.h for what is spare. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/healerloot_test.cc -o /tmp/healerloot_test && /tmp/healerloot_test

#include "bot_healer_loot.h"
#include "bot_quest_items_data.h"
#include "bot_sell_loot.h"

#include <iostream>
#include <map>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::healerloot;

constexpr std::uint32_t kTarget = 660;

auto whm(const std::uint32_t id = 1) -> Healer
{
    Healer h;
    h.id    = id;
    h.job   = 3;
    h.level = 15;
    h.here  = true;
    h.free  = 20;
    h.gil   = 200;
    return h;
}

auto rdm(const std::uint32_t id = 2) -> Healer
{
    auto h = whm(id);
    h.job  = 5;
    return h;
}

// One drop in the pool, answered the way bot_ai.cpp asks: one member at a time, on what stands now.
// The server's rule (treasure_pool.cpp): once all have answered the highest lot wins; with no lot, one who has not passed.
struct Pool
{
    std::vector<Healer>          party;
    std::uint32_t                current{};
    bool                         spare{ true };
    Company                      company{};
    Roster                       roster{ true, 3, 0 };
    std::map<std::uint32_t, int> answers{}; // id -> 0 a pass, 1 a lot

    auto lot(const std::uint32_t id) const -> bool
    {
        const auto it = answers.find(id);
        return it != answers.end() && it->second == 1;
    }
    auto ask(const std::uint32_t id) -> Answer
    {
        if (playerHere(company) || playerListed(roster))
        {
            return Answer::Leave;
        }
        current = pick(party, current, kTarget);
        for (const auto& h : party)
        {
            if (h.id != current)
            {
                continue;
            }
            Drop d;
            d.healer    = id == current;
            d.answered  = answers.contains(id);
            d.healerLot = lot(current);
            d.spare     = spare;
            for (const auto& [who, what] : answers)
            {
                d.otherLot = d.otherLot || (what == 1 && who != current);
            }
            const auto out = answer(d, h, kTarget);
            if (out != Answer::Leave)
            {
                answers[id] = out == Answer::Lot ? 1 : 0;
            }
            return out;
        }
        return Answer::Leave;
    }
    void round()
    {
        for (const auto& h : party)
        {
            ask(h.id);
        }
    }
    // Somebody can still be given it.
    auto taken() const -> bool
    {
        for (const auto& h : party)
        {
            if (lot(h.id) || !answers.contains(h.id))
            {
                return true;
            }
        }
        return false;
    }
};

auto fighter(const std::uint32_t id) -> Healer
{
    auto h = whm(id);
    h.job  = 1;
    return h;
}

void who()
{
    auto h = whm();
    check(needs(h), "a white mage at 15 without Cure II is a healer to fund");
    h.level = 11;
    check(needs(h), "a white mage at 11");
    h.level = 10;
    check(!needs(h), "not a white mage at 10");
    h       = rdm();
    h.level = 14;
    check(needs(h), "a red mage at 14");
    h.level = 13;
    check(!needs(h), "not a red mage at 13");
    h     = whm();
    h.job = 7;
    check(!needs(h), "not a paladin");
    h       = whm();
    h.known = true;
    check(!needs(h) && stopOf(h, kTarget) == Stop::Learned, "not one who knows Cure II");
    h        = whm();
    h.scroll = true;
    check(!needs(h) && stopOf(h, kTarget) == Stop::Learned, "not one who holds the scroll");
}

void two()
{
    auto w = whm(9);
    auto r = rdm(2);
    w.gil  = 500;
    r.gil  = 5;
    check(pick(std::vector{ r, w }, 0, kTarget) == 9, "two healers: the white mage first, though richer");
    auto w2 = whm(4);
    w2.gil  = 100;
    check(pick(std::vector{ w, w2 }, 0, kTarget) == 4, "two white mages: the lower purse");
    w2.gil = 500;
    check(pick(std::vector{ w, w2 }, 0, kTarget) == 4 && pick(std::vector{ w2, w }, 0, kTarget) == 4, "the same purse: one answer, whatever the order");
    w2.gil = 600;
    check(pick(std::vector{ w, w2 }, 4, kTarget) == 4, "the chosen one stays when its purse passes the other's");
    check(pick(std::vector{ w, r }, 2, kTarget) == 2, "and when a white mage joins later");
    w2.gil = 660;
    check(pick(std::vector{ w, w2 }, 4, kTarget) == 9, "done: the other healer is next");
    w.dead = true;
    check(pick(std::vector{ w, r }, 9, kTarget) == 9, "down: it stays the chosen one, no swap");
    check(pick(std::vector{ w, r }, 0, kTarget) == 2, "a new choice is one who can lot now");
    w      = whm(9);
    w.free = 2;
    check(pick(std::vector{ w, r }, 9, kTarget) == 2, "bag full: it is done for now, and the other healer is next");
    check(pick(std::vector{ fighter(1), fighter(2) }, 0, kTarget) == 0, "no healer, no choice");

    // Ten drops: one healer gets them all.
    std::uint32_t current = 0;
    bool          same    = true;
    std::vector   party{ rdm(2), rdm(3) };
    for (int i = 0; i < 10; ++i)
    {
        current = pick(party, current, kTarget);
        same    = same && current == 2;
        party[0].held += 40;
    }
    check(same, "ten drops in a row go to the same one of two");
}

void what()
{
    namespace sl = bots::sellloot;
    sl::Facts f;
    f.price          = 15;
    f.category       = 41;
    const auto spare = [](const sl::Facts& facts) { return sl::keepWhy(facts) == sl::Keep::Sell; };
    const auto given = [&](const sl::Facts& facts)
    {
        Pool pool{ { whm(1), fighter(2), fighter(3) } };
        pool.spare = spare(facts);
        pool.round();
        pool.round();
        return pool.answers.size() == 3 && pool.lot(1);
    };
    check(given(f), "a plain hide: the healer lots and the others pass");
    const auto kept = [&](void (*set)(sl::Facts&))
    {
        auto g = f;
        set(g);
        return !given(g);
    };
    check(kept([](sl::Facts& g) { g.rare = true; }), "never: rare");
    check(kept([](sl::Facts& g) { g.exclusive = true; }), "never: exclusive");
    check(kept([](sl::Facts& g) { g.quest = true; }), "never: a quest or mission item");
    check(kept([](sl::Facts& g) { g.equipment = true; }), "never: gear a member may wear");
    check(kept([](sl::Facts& g) { g.craft = true; }), "never: a crystal or an ingredient a member's craft uses");
    check(kept([](sl::Facts& g) { g.newScroll = true; g.category = 28; }), "never: a scroll a member does not know");
    check(kept([](sl::Facts& g) { g.wanted = true; }), "never: what a member is after");
    check(kept([](sl::Facts& g) { g.price = 0; }), "never: what no vendor buys");
    check(bots::questitems::wanted(16656) && bots::questitems::wanted(541), "the quest list has the orcish axe and a subjob item");
}

void ends()
{
    auto h = whm();
    h.gil  = 400;
    h.held = 259;
    check(stopOf(h, kTarget) == Stop::None, "659 of 660: goes on");
    h.held = 260;
    check(stopOf(h, kTarget) == Stop::Price, "gil and loot reach the target: done");
    h      = whm();
    h.held = 0xFFFFFFFFu;
    check(stopOf(h, kTarget) == Stop::Price, "a huge pile does not wrap around");
    h      = whm();
    h.free = 5;
    check(stopOf(h, kTarget) == Stop::None, "five free slots: goes on");
    h.free = 4;
    check(stopOf(h, kTarget) == Stop::Bag, "four: shared");
    h      = whm();
    h.dead = true;
    check(stopOf(h, kTarget) == Stop::Down, "down: shared");
    h      = whm();
    h.here = false;
    check(stopOf(h, kTarget) == Stop::Away, "another zone: shared");
    h       = whm();
    h.level = 9;
    check(stopOf(h, kTarget) == Stop::Gone, "changed job or level: done");

    Drop d;
    d.healer       = true;
    d.spare        = true;
    h              = whm();
    h.gil          = 600;
    d.pendingGil   = 59;
    d.pendingSlots = 1;
    check(answer(d, h, kTarget) == Answer::Lot, "open lots worth 59 with 600 in hand: one more");
    d.pendingGil = 60;
    check(answer(d, h, kTarget) == Answer::Leave, "open lots already cover the price: no more");
    d.pendingGil = 0;
    h.free       = 5;
    check(answer(d, h, kTarget) == Answer::Leave, "an open lot takes the fifth free slot: no more");
}

void nobodyLeftOut()
{
    // The others ask before the healer has lotted.
    Pool pool{ { fighter(2), fighter(3), whm(1) } };
    check(pool.ask(2) == Answer::Leave && pool.ask(3) == Answer::Leave, "nobody passes before the healer's lot");
    check(pool.ask(1) == Answer::Lot, "the healer lots");
    check(pool.ask(2) == Answer::Pass && pool.ask(3) == Answer::Pass, "then the others pass");
    check(pool.ask(1) == Answer::Leave && pool.taken(), "one answer each, and the healer takes it");

    const auto shared = [](void (*set)(Healer&), const char* name)
    {
        Pool one{ { whm(1), fighter(2), fighter(3) } };
        set(one.party[0]);
        one.round();
        one.round();
        check(one.answers.empty() && one.taken(), name);
    };
    shared([](Healer& h) { h.free = 4; }, "healer full: nobody lots or passes");
    shared([](Healer& h) { h.free = 0; }, "healer with no slot at all: nobody lots or passes");
    shared([](Healer& h) { h.dead = true; }, "healer down: nobody lots or passes");
    shared([](Healer& h) { h.here = false; }, "healer away: nobody lots or passes");
    shared([](Healer& h) { h.gil = 660; }, "healer can pay: nobody lots or passes");

    // It goes down, or leaves (the server drops its lot), between the first pass and the last.
    Pool mid{ { whm(1), fighter(2), fighter(3) } };
    mid.ask(1);
    mid.ask(2);
    mid.party[0].dead = true;
    check(mid.ask(3) == Answer::Leave && mid.taken(), "healer down midway: the rest keep their claim");
    mid.party[0].dead = false;
    mid.party[0].here = false;
    mid.answers.erase(1);
    check(mid.ask(3) == Answer::Leave && mid.taken(), "healer gone midway: the rest keep their claim");

    // Another member lotted for its own reason.
    Pool other{ { whm(1), fighter(2), fighter(3) } };
    other.answers[2] = 1;
    other.round();
    check(other.answers.size() == 1, "another member's lot: left alone");

    // The healer passed (a mission rule): its answer is not a lot.
    Pool passed{ { whm(1), fighter(2) } };
    passed.answers[1] = 0;
    check(passed.ask(2) == Answer::Leave && passed.taken(), "a pass by the healer is not a lot");
}

void playerJoins()
{
    Pool pool{ { whm(1), fighter(2), fighter(3) } };
    pool.ask(1);
    pool.ask(2);
    pool.company.party = true;
    check(pool.ask(3) == Answer::Leave && pool.answers.size() == 2, "a real player joins midway: no more passes");
    check(pool.lot(1), "the lot that stands stays: a client cannot pass on what it lotted");

    const auto shared = [](void (*set)(Pool&), const char* name)
    {
        Pool one{ { whm(1), fighter(2), fighter(3) } };
        set(one);
        one.round();
        one.round();
        check(one.answers.empty(), name);
    };
    shared([](Pool& p) { p.company.pool = true; }, "a real player in the pool: shared");
    shared([](Pool& p) { p.company.party = true; }, "a real player in the party or alliance here: shared");
    shared([](Pool& p) { p.company.zoning = true; }, "any member was with a player a moment ago: shared");
    shared([](Pool& p) { p.roster = { true, 4, 1 }; }, "one row that is not a pool bot, on any map process: shared");
    shared([](Pool& p) { p.roster = { false, 0, 0 }; }, "the query failed: shared");
    shared([](Pool& p) { p.roster = { true, 0, 0 }; }, "no rows for this party: shared");
    check(!playerListed({ true, 18, 0 }), "an alliance of pool bots is bots only");

    const std::chrono::steady_clock::time_point t{ std::chrono::seconds(5) };
    check(Mark{ 852, t } == Mark{ 852, t }, "the same drop");
    check(!(Mark{ 852, t } == Mark{ 852, t + std::chrono::seconds(9) }), "the same item in the same slot later is another drop");
}

void price()
{
    check(noFamePrice(650, 1.0) == 682, "Cure II without fame: 682, as shop.lua charges at price rank 6");
    check(noFamePrice(650, 2.0) == 1364 && noFamePrice(650, 0.5) == 341, "times SHOP_PRICE");
    check(noFamePrice(650, 0.0) == 682, "a SHOP_PRICE of 0 is not a free scroll");
    check(targetGil(10, 1.0) == 692, "above the floor");
    auto h = whm();
    h.gil  = 691;
    check(stopOf(h, targetGil(10, 1.0)) == Stop::None, "691: goes on");
    h.gil = 692;
    check(stopOf(h, targetGil(10, 1.0)) == Stop::Price, "692: done");
}

void zoning()
{
    using std::chrono::seconds;
    const auto        w = whm(9);
    const auto        r = rdm(2);
    const std::vector soon{ r, missing(w, seconds(59)) };
    check(stopOf(missing(w, seconds(59)), kTarget) == Stop::Away && pick(soon, 9, kTarget) == 9, "off the member list for 59 s: away, still the one");
    const std::vector late{ r, missing(w, kAway) };
    check(stopOf(missing(w, kAway), kTarget) == Stop::Gone && pick(late, 9, kTarget) == 2, "for a minute: gone, the other healer is next");
}

void answeredOnce()
{
    Pool pool{ { whm(1), fighter(2), fighter(3) } };
    pool.ask(1);
    check(pool.ask(2) == Answer::Pass && pool.ask(2) == Answer::Leave, "a member that passed does not pass again");
}

void lines()
{
    check(hourLine({ 12, 640, 2 }) == "bots: healer loot hour: 12 items passed, about 640 gil, 2 healers reached the price of Cure II", "the hourly line");
    bool named = true;
    for (int i = 1; i <= static_cast<int>(Stop::Quiet); ++i)
    {
        named = named && *stopText(static_cast<Stop>(i)) != '\0';
    }
    check(named, "every reason to stop has a text");
}

} // namespace

int main()
{
    who();
    two();
    what();
    ends();
    nobodyLeftOut();
    playerJoins();
    answeredOnce();
    price();
    zoning();
    lines();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
