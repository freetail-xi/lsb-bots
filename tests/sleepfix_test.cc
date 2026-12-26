// SLEEPFIX (PARTY_SLEEP_FIX): bot_sleep_fix.h. Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/sleepfix_test.cc -o /tmp/sleepfix_test && /tmp/sleepfix_test

#include "bot_shops_data.h"
#include "bot_sleep_fix.h"

#include <cstring>
#include <iostream>
#include <set>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::sleepfix;

void buying()
{
    // Every row must name a vendor the module can walk to, and an item the generated table does not have.
    bool vendors = true;
    for (const auto& row : kRanked)
    {
        bool found = false;
        for (const auto& vendor : bots::shops::kVendors)
        {
            found = found || (vendor.zone == row.zone && vendor.name == row.vendor);
        }
        vendors = vendors && found && rankedItem(row.item) && row.place == 2;
    }
    check(vendors, "every row is a known vendor and place 2");
    bool generated = false;
    for (const auto& offer : bots::shops::kOffers)
    {
        generated = generated || rankedItem(offer.item);
    }
    check(!generated, "the generated table sells neither scroll");
    check(rankedAt(235, "Zaira", kSleepScroll) != nullptr && rankedAt(235, "Zaira", kSleepScroll)->price == 2500, "Zaira sells Sleep");
    check(rankedAt(235, "Sororo", kSleepScroll) == nullptr && rankedAt(240, "Zaira", kSleepScroll) == nullptr, "not another vendor, not another town");
    check(kSleepScroll == kSleep + 4608 && kPoisonScroll == kPoison + 4608, "scroll ids");

    check(onShelf(2, 1, false) && onShelf(2, 2, false) && !onShelf(2, 3, false) && !onShelf(2, 0, false), "place 2: first or second");
    check(onShelf(3, 3, false) && onShelf(1, 1, true) && !onShelf(1, 1, false) && !onShelf(1, 2, true), "place 3 always, place 1 for its citizens");
    check(sleepLevel(4) == 20 && sleepLevel(5) == 25 && sleepLevel(3) == 0, "levels");
}

void stagger()
{
    BuyBook      book;
    std::int64_t now     = 1'000;
    int          started = 0;
    for (int i = 0; i < 172; ++i) // everyone asks in the same second
    {
        if (buyTurn(book, 235, now))
        {
            noteBuy(book, 235, now);
            ++started;
        }
    }
    check(started == 1, "172 asks at once: one walk");
    check(buyTurn(book, 240, now), "another town has its own turn");
    check(!buyTurn(book, 235, now + kBuyGapMs - 1) && buyTurn(book, 235, now + kBuyGapMs), "the next after the gap");
    check(!holdsGear(1249, 2500) && holdsGear(1250, 2500) && !holdsGear(5000, 0) && !holdsGear(2500, 2500), "gear waits from half the price until the purse covers it");
    check(buyWhileSaving(92, 2500) && !buyWhileSaving(360, 2500), "Poison while saving, not the next nuke");
}

void purse()
{
    check(kKeepGil == 500 && sleepNeed(2500) == 3000, "500 gil stay behind");
    check(!covers(2510, 2500) && !covers(2999, 2500) && covers(3000, 2500), "not down to the last coins");
    check(!covers(3000, 2625) && covers(3125, 2625), "at the counter's own price");
    check(!covers(5000, 0), "no price, no purchase");
    check(holdsGear(2999, sleepNeed(2500)) && !holdsGear(3000, sleepNeed(2500)), "gear waits until the purse covers both");
}

void earmark()
{
    check(queueing(true, true, false, 5) && queueing(true, true, true, 0), "turn taken or bag full: wait without an earmark");
    check(!queueing(true, true, true, 5) && !queueing(true, false, false, 5) && !queueing(false, true, false, 5), "its turn, still short, or another scroll: as usual");
    check(!fundHolds(true, kSleepScroll) && fundHolds(true, 4772) && !fundHolds(true, 0), "gil set aside for Sleep blocks no gear");
    check(fundHolds(false, kSleepScroll), "off: any earmark blocks");
}

void tries()
{
    constexpr std::int64_t t0 = 10'000'000;
    Tries                  t;
    noteFinished(t, t0);
    noteFinished(t, t0 + 1);
    check(mayTry(t, t0 + 2), "two resists: once more");
    noteFinished(t, t0 + 2);
    check(!mayTry(t, t0 + 2 + kForgetMs), "three: left alone for two minutes");
    check(mayTry(t, t0 + 3 + kForgetMs) && t.casts == 0, "then forgotten, a respawn with the same id included");

    Tries b;
    noteBroken(b, t0);
    noteBroken(b, t0);
    check(b.casts == 0 && mayTry(b, t0), "two interrupted casts cost nothing");
    noteBroken(b, t0);
    check(b.casts == 1 && b.broken == 0, "the third in a row is a try");
    int casts = 3;
    while (mayTry(b, t0) && casts < 100)
    {
        noteBroken(b, t0);
        ++casts;
    }
    check(casts == kTries * kBrokenIsTry, "nine interrupted casts are the end of it");
    Tries c;
    noteBroken(c, t0);
    noteBroken(c, t0);
    noteFinished(c, t0);
    noteBroken(c, t0);
    check(c.casts == 1, "a finished cast ends the row");
}

void casting()
{
    check(sleepable({}), "an ordinary add");
    check(!sleepable({ .immune = true }) && !sleepable({ .rank = 11 }) && sleepable({ .rank = 6 }), "skeletons no, bats yes");
    check(!sleepable({ .dot = true }), "Poison would wake it");
    check(!sleepable({ .claimed = true }), "one sleeper per monster");
    check(!sleepable({ .playerFights = true }), "a real player's fight");
    check(playerFights({ .engagedOnIt = true }) && playerFights({ .castingAtIt = true }) && playerFights({ .ownsClaim = true }), "swinging, casting, claimed");
    check(!playerFights({}) && !playerFights({ .engagedElsewhere = true, .ownsClaim = true }), "busy with another one");

    check(castEnd(true, false) == CastEnd::Casting && castEnd(true, true) == CastEnd::Casting, "still casting");
    check(castEnd(false, true) == CastEnd::Finished && castEnd(false, false) == CastEnd::Interrupted, "only a finished cast has a recast");

    const SealFacts blm{ .blackMage = true, .level = 24 };
    check(sealFirst(blm), "seal first");
    auto s   = blm;
    s.active = true;
    check(!sealFirst(s), "already up: cast");
    s       = blm;
    s.level = 14;
    check(!sealFirst(s), "not learned");
    s      = blm;
    s.song = true;
    check(!sealFirst(s) && !sealFirst({ .level = 40 }), "not for a song, not for another job");
    s           = blm;
    s.forbidden = true;
    check(!sealFirst(s), "told not to");
}

void training()
{
    const TrainFacts ok{ .blackMage = true, .inParty = true, .tankHolds = true, .awake = 1, .mpp = 80, .mobHpp = 70, .skill = 3, .cap = 69 };
    check(trains(ok), "a calm fight");
    const auto no = [&](auto change, const char* name)
    {
        auto f = ok;
        change(f);
        check(!trains(f), name);
    };
    no([](auto& f) { f.blackMage = false; }, "only a black mage");
    no([](auto& f) { f.inParty = false; }, "only in a party");
    no([](auto& f) { f.tankHolds = false; }, "not before the tank has it");
    no([](auto& f) { f.holdBack = true; }, "not when close to taking hate");
    no([](auto& f) { f.cureOwed = true; }, "not with someone hurt");
    no([](auto& f) { f.awake = 2; }, "not with an add up");
    no([](auto& f) { f.mpp = 59; }, "MP for nukes first");
    no([](auto& f) { f.mobHpp = 39; }, "not on a dying one");
    no([](auto& f) { f.mobHpp = 96; }, "not on a fresh pull");
    no([](auto& f) { f.skill = 69; }, "capped");
}

} // namespace

auto main() -> int
{
    buying();
    stagger();
    purse();
    earmark();
    tries();
    casting();
    training();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
