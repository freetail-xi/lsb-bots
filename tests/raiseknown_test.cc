// RAISETRUE (RAISE_KNOWN_FIX): bot_raise_known.h. Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/raiseknown_test.cc -o /tmp/raiseknown_test && /tmp/raiseknown_test

#include "bot_raise_known.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::raiseknown;

void reaching()
{
    const Facts whm{ .learned = true, .mp = 200, .maxMp = 250, .cost = 150 };
    check(reach(whm) == Reach::Now, "knows it and has the MP");
    auto f    = whm;
    f.learned = false;
    check(reach(f) == Reach::No, "a white mage without the scroll, at full MP: no");
    f    = whm;
    f.mp = 125;
    check(reach(f) == Reach::Rest, "at half MP: after a rest");
    f.mp = 0;
    check(reach(f) == Reach::Rest, "from nothing: still a rest away");
    f       = whm;
    f.mp    = 100;
    f.maxMp = 140;
    check(reach(f) == Reach::No, "a pool that never holds 150: no");
    f          = whm;
    f.silenced = true;
    check(reach(f) == Reach::Rest, "silenced: not now");
    check(reach({ .learned = true, .mp = 0, .maxMp = 900, .cost = 600 }) == Reach::No, "too far to rest for");
    check(restSeconds(0) == 0 && restSeconds(12) == 20 && restSeconds(13) == 30 && restSeconds(150) == 110, "the server's resting ticks");
}

void asking()
{
    for (const auto* line : { "raise", "Raise me pls", "rr", "can i get a raise?", "raise plz!", "who can raise", "need a raise", "rez me" })
    {
        check(asks(line), std::string("asks: ") + line);
    }
    for (const auto* line : { "praise the sun", "don't raise me", "no raise, hping", "thanks for the raise", "raise ty", "ouch", "", "arr matey" })
    {
        check(!asks(line), std::string("does not ask: ") + line);
    }
}

void answering()
{
    check(willRaise(Reach::Now, "Alder") == "raising Alder", "now");
    check(willRaise(Reach::Rest, "Alder") == "raising Alder soon, resting for the MP first", "after a rest, and it says so");
    const auto none = nobodyCan("");
    check(none.find("can't") == std::string::npos && none.find("home point") != std::string::npos && none.find("shout") != std::string::npos, "nobody: what the player can do");
    check(nobodyCan("Birch") == "sorry, none of us bots can raise. Birch knows it", "a real player in the party can");
    check(none.size() <= 100, "one chat line");
}

void choosing()
{
    // The asker is the one lying there, or stands beside another player's body.
    check(answers(true, true, "raise me"), "a dead player asks");
    check(answers(true, true, "can someone raise Birch"), "a living player asks for another");
    check(!answers(true, false, "raise me"), "nobody is down: an ordinary line");
    check(!answers(false, true, "raise me"), "a bot's line is not a request");

    check(pick({}) == -1, "no bots");
    check(pick({ { Reach::No, 0, 1.0f }, { Reach::No, 4, 1.0f } }) == -1, "a white mage without the scroll and a warrior: nobody");
    check(pick({ { Reach::No, 0, 1.0f }, { Reach::Rest, 1, 9.0f } }) == 1, "another bot in the party can: that one answers");
    check(pick({ { Reach::Rest, 0, 1.0f }, { Reach::Now, 3, 30.0f } }) == 1, "now before after a rest");
    check(pick({ { Reach::Now, 1, 1.0f }, { Reach::Now, 0, 30.0f } }) == 1, "then the better job");
    check(pick({ { Reach::Now, 0, 9.0f }, { Reach::Now, 0, 3.0f } }) == 1, "then the nearer");
}

// One bot, one body, one look every 0.4 s. broken: how many casts are interrupted before one gets through. Returns the seconds until
// the first finished cast, or -1 when it gave up.
auto play(int broken, Attempt& a, std::int64_t now) -> int
{
    const auto start = now;
    for (; now - start < 10 * 60'000; now += 400)
    {
        const auto s = step(a, now);
        if (s == Step::GiveUp || s == Step::Done)
        {
            return -1;
        }
        if (s == Step::Go)
        {
            castStarted(a, now);
            const bool ok = broken-- <= 0;
            now += ok ? 15'000 : 4'000;
            a.seen = now; // the errand holds still during the cast
            castEnded(a, now, ok);
            if (ok)
            {
                return static_cast<int>((now - start) / 1000);
            }
        }
    }
    return -2;
}

void retrying()
{
    constexpr std::int64_t t0 = 50'000'000;
    Attempt                a;
    check(play(0, a, t0) == 15, "nothing goes wrong: 15 seconds");
    a = {};
    const int one = play(1, a, t0);
    check(one > 15 && one <= 35, "one interrupted cast: tried again after ten seconds, not ten minutes");
    a = {};
    check(play(2, a, t0) > 0, "two interrupted: the third gets through");
    a = {};
    check(play(9, a, t0) == -1 && a.gaveUp, "three interrupted: it gives up");
    check(step(a, a.seen + 400) == Step::Done, "and says so once");
    a = {};
    check(play(0, a, t0) == 15, "asked again: it starts over");

    Attempt far;
    step(far, t0);
    std::int64_t now = t0;
    while (step(far, now) == Step::Go && now - t0 < 5 * 60'000)
    {
        now += 400;
    }
    check(now - t0 > kReachMs && now - t0 < kReachMs + 1000, "never gets there: given up after two minutes");

    Attempt declined;
    step(declined, t0);
    castStarted(declined, t0);
    castEnded(declined, t0 + 15'000, true);
    check(step(declined, t0 + 16'000) == Step::Leave, "offered and not taken: the bot does not stand there");
    const auto line = gaveUpLine("Alder");
    check(line.find("couldn't") != std::string::npos && line.find("home point") != std::string::npos && line.size() <= 110, "the honest line");
}

void turns()
{
    // Two players down, one healer: the first is offered, then the second gets the next look.
    constexpr std::int64_t t0 = 90'000'000;
    Attempt                first;
    Attempt                second;
    step(first, t0);
    castStarted(first, t0);
    castEnded(first, t0 + 15'000, true);
    check(step(first, t0 + 15'400) == Step::Leave && step(second, t0 + 15'400) == Step::Go, "the second body is next");
    // Raise is on recast for a minute. The clock for the second one is longer.
    check(step(second, t0 + 16'000) == Step::Go && kReachMs > 60'000 + 15'000, "its clock outlasts the recast");
    check(nextInLine("Alder", "Birch") == "raising Alder first, then Birch", "and is told so, not sent home");
    check(willRaise(Reach::Now, "Alder", true) == "raising Alder after this fight", "in a fight it says when");
}

void askingAgain()
{
    constexpr std::int64_t t0 = 70'000'000;
    Attempt                a;
    check(askAgain(a, t0), "a first request");
    step(a, t0);
    castStarted(a, t0);
    castEnded(a, t0 + 15'000, true);
    check(step(a, t0 + 20'000) == Step::Leave, "turned down: no new offer by itself for two minutes");
    check(askAgain(a, t0 + 21'000) && step(a, t0 + 21'400) == Step::Go, "asked again: a fresh offer at once");

    // It declines and asks for ever, sitting on the menu for a minute each time.
    int          offers = 0;
    std::int64_t now    = t0;
    Attempt      b;
    for (; now - t0 < 9 * 60'000; now += 61'000)
    {
        if (askAgain(b, now) && step(b, now) == Step::Go)
        {
            castStarted(b, now);
            castEnded(b, now + 15'000, true);
            ++offers;
        }
    }
    check(offers <= kAsksMax + kOffersMax, "asking for ever: a bounded number of raises"); // the last restart still has its own offers
    check(!askAgain(b, now) && step(b, now) != Step::Go, "then no, and no cast either");
    check(askAgain(b, t0 + 25 * 60'000), "ten minutes later it may ask again");

    // It asks every second while every cast is interrupted.
    Attempt c;
    int     casts = 0;
    step(c, t0);
    for (now = t0; now - t0 < 9 * 60'000; now += 1'000)
    {
        askAgain(c, now);
        if (step(c, now) == Step::Go)
        {
            castStarted(c, now);
            askAgain(c, now + 1'000);
            now += 4'000;
            castEnded(c, now, false);
            ++casts;
        }
    }
    check(casts <= kBrokenMax * (kAsksMax + 1), "asking every second does not clear the interrupted count");
    check(enoughLine("Alder").find("home point") != std::string::npos && enoughLine("Alder").size() <= 110, "and it says why");
}

} // namespace

auto main() -> int
{
    reaching();
    asking();
    answering();
    choosing();
    retrying();
    turns();
    askingAgain();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
