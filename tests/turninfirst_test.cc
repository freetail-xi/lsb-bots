// MISSION_TURNIN_FIRST: g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/turninfirst_test.cc -o <file> && <file>
#include "bot_turnin_first.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

namespace
{
constexpr std::int64_t kSec = 1000;
constexpr std::int64_t kMin = 60 * kSec;

int failed = 0;
int passed = 0;

void check(const bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++passed : ++failed;
}
} // namespace

int main()
{
    using bots::turninfirst::Look;
    using bots::turninfirst::yields;

    // Goldeth 20:03: logs in at Southern San d'Oria holding 1112, the 1-2 trade current, no licence farm yet.
    // Login: no trip set, the mission check is due (missionNext passed).
    const Look goldeth{ true, true, true, true, true, false, false, true, false };
    check(yields(goldeth), "holding the turn-in: the licence / job runner yields to the trade");

    Look off = goldeth;
    off.on   = false;
    check(!yields(off), "switch off: the runner goes first as before");

    Look farm = goldeth;
    farm.holding = false;
    check(!yields(farm), "the scales not held yet (farm leg): no yield");

    Look tomb = goldeth;
    tomb.turninStep = false;
    check(!yields(tomb), "tomb step (no items): no yield");

    Look running = goldeth;
    running.ownRunning = true;
    check(!yields(running), "a grass farm or job trip already running: left alone");

    Look gate = goldeth;
    gate.nationRuns = false;
    check(!yields(gate), "the goal says no nation missions: no yield (the bot would idle)");

    Look citizen = goldeth;
    citizen.errandBot = false;
    check(!yields(citizen), "not a mission bot: no yield");

    // FAMWIN fix round 1: the nation runner must be able to take it now.
    Look backoff = goldeth;
    backoff.backoffOver = false;
    check(!yields(backoff), "mission backoff in the future, no trip set: no yield (the runners are not starved)");
    Look tripSet = backoff;
    tripSet.tripSet = true;
    check(yields(tripSet), "a nation trip set: yields while the backoff runs");

    Look held = goldeth;
    held.held = true;
    check(!yields(held), "a party, camp or real-player hold: no yield");

    using bots::turninfirst::Book;
    using bots::turninfirst::clock;
    using bots::turninfirst::kGiveUpMs;
    using bots::turninfirst::Spot;
    using bots::turninfirst::Verdict;

    // 20 min of steady ticks at one spot from t; the last verdict.
    const auto stand = [](Book& book, const std::uint32_t id, const std::uint16_t step, std::int64_t& t, const std::int64_t ms, const Spot& at) {
        auto last = Verdict::Yield;
        for (const auto end = t + ms; t < end;)
        {
            t += kSec;
            last = clock(book, id, step, t, at);
        }
        return last;
    };
    {
        Book         book;
        const Spot   here{};
        std::int64_t t = 1'000'000;
        check(clock(book, 7, 6, t, here) == Verdict::YieldFirst, "first yield on a step: say the line");
        check(stand(book, 7, 6, t, kGiveUpMs - kSec, here) == Verdict::Yield, "just under 20 min: still yields");
        check(stand(book, 7, 6, t, kSec, here) == Verdict::GiveUp, "20 min of yielding: give up, once");
        check(stand(book, 7, 6, t, kSec, here) == Verdict::No, "after the give-up: no yield, no second line");
        check(clock(book, 7, 9, t, here) == Verdict::YieldFirst, "a new step starts its own clock");
        check(clock(book, 8, 6, t, here) == Verdict::YieldFirst, "another bot has its own row");
        bots::turninfirst::forget(book, 7);
        check(!book.bots.contains(7) && book.bots.contains(8), "logout forgets the bot's row only");
    }

    // The runner order of think, a second a tick: the licence runner (turninFirst first, then its farm), then onMission.
    struct Sim
    {
        Book         book;
        std::int64_t now{ 1'000'000'000 };
        std::int64_t missionNext{};
        std::int64_t failUntil{};
        std::int64_t staggerMs{};  // poolStagger: charId % 120 s, once, at onMission's first check
        std::int64_t gapUntil{};   // onMission finds the bot fighting until then: 30 s gaps
        bool         staggered{};
        bool         party{};
        bool         farm{};
        bool         trip{};
        int          said{};
        int          gaveUp{};

        void tick()
        {
            now += kSec;
            if (!farm && !trip)
            {
                const Look look{ true, true, true, true, true, false, false, bots::turninfirst::nationSoon(now, missionNext, failUntil), party };
                bool yield = yields(look);
                if (yield)
                {
                    const auto v = clock(book, 7, 6, now, Spot{});
                    said += v == Verdict::YieldFirst ? 1 : 0;
                    gaveUp += v == Verdict::GiveUp ? 1 : 0;
                    yield = v == Verdict::Yield || v == Verdict::YieldFirst;
                }
                farm = !yield && !party; // a pool bot in a party starts no licence walk
            }
            if (farm || trip)
            {
                return;
            }
            if (party)
            {
                missionNext = std::max(missionNext, now + 30 * kSec);
                return;
            }
            if (now < missionNext)
            {
                return;
            }
            if (!staggered)
            {
                staggered   = true;
                missionNext = now + staggerMs;
                return;
            }
            if (now < gapUntil)
            {
                missionNext = now + 30 * kSec;
                return;
            }
            trip = true;
        }
        void run(const std::int64_t ms)
        {
            for (const auto end = now + ms; now < end;)
            {
                tick();
            }
        }
    };
    {
        Sim s;
        s.staggerMs = 119 * kSec;
        s.run(3 * kMin);
        check(s.trip && !s.farm, "login stagger of 119 s: the turn-in trip starts, not the grass farm");
        check(s.said == 1 && s.gaveUp == 0, "one line through the stagger");
    }
    {
        Sim s;
        s.gapUntil = s.now + 3 * kMin;
        s.run(5 * kMin);
        check(s.trip && !s.farm, "30 s gaps while fighting: the trip still wins");
    }
    {
        Sim s;
        s.gapUntil = s.now + 60 * kMin;
        s.run(30 * kMin);
        check(s.farm && s.gaveUp == 1, "gaps without end: the 20 min cap still frees the licence runner");
    }
    {
        Sim s;
        s.staggered   = true;
        s.missionNext = s.failUntil = s.now + 5 * kMin; // stopTrip
        s.tick();
        check(s.farm, "a stopTrip backoff: the licence runner goes at once");
    }
    {
        Sim s;
        s.staggered   = true;
        s.missionNext = s.failUntil = s.now + 30 * kSec; // stopTrip with MOVE_MISSIONS off
        s.tick();
        check(s.farm, "a stopTrip backoff of 30 s is told apart from a 30 s gap");
    }
    {
        Sim s;
        s.staggered   = true;
        s.missionNext = s.now + 60 * kMin; // the hour after a loss, no stopTrip
        s.tick();
        check(s.farm, "an hour's wait is not a start delay");
    }
    {
        Sim s;
        s.staggered = true;
        s.party     = true;
        s.run(60 * kMin);
        check(!s.farm && s.said == 0 && s.gaveUp == 0, "an hour in a party: no yield, no line, no give-up");
        s.party = false;
        s.run(2 * kMin);
        check(s.trip && !s.farm, "the party ends: the turn-in goes first");
    }
    {
        // Held in the middle: only the yielding time counts.
        Book         book;
        const Spot   here{};
        std::int64_t t = 1'000'000;
        clock(book, 7, 6, t, here);
        stand(book, 7, 6, t, 15 * kMin, here);
        t += 60 * kMin;
        check(stand(book, 7, 6, t, 4 * kMin, here) == Verdict::Yield, "15 min, an hour held, 4 min: still yields");
        check(stand(book, 7, 6, t, 2 * kMin, here) != Verdict::Yield, "21 min of yielding: over");
    }
    {
        // Goldeth's 40 min walk home with the nation trip set.
        Book         book;
        std::int64_t t = 1'000'000;
        Spot         walk{ true, 120, 0.0f, 0.0f };
        clock(book, 7, 6, t, walk);
        auto last = Verdict::Yield;
        for (int s = 0; s < 40 * 60; ++s)
        {
            t += kSec;
            walk.x += 5.0f;
            last = clock(book, 7, 6, t, walk);
            if (last != Verdict::Yield)
            {
                break;
            }
        }
        check(last == Verdict::Yield, "a 40 min walk that keeps moving is not given up");
        check(stand(book, 7, 6, t, 9 * kMin, walk) == Verdict::Yield, "stopped for 9 min (a ferry, a fight): still yields");
        check(stand(book, 7, 6, t, kMin, walk) == Verdict::GiveUp, "no progress for 10 min past the cap: gives up");
    }
    {
        Book         book;
        std::int64_t t = 1'000'000;
        Spot         walk{ true, 120, 0.0f, 0.0f };
        clock(book, 7, 6, t, walk);
        stand(book, 7, 6, t, 15 * kMin, walk);
        walk.x = 500.0f;
        stand(book, 7, 6, t, 6 * kMin, walk);
        walk.tripSet = false;
        check(stand(book, 7, 6, t, kSec, walk) == Verdict::GiveUp, "the trip dropped past the cap: gives up");
    }

    std::printf("%d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
