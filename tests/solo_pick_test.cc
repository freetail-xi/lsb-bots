// Con gate and the death memory. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/solo_pick_test.cc -o /tmp/solo_pick_test && /tmp/solo_pick_test

#include "bot_solo_pick.h"

#include <chrono>
#include <iostream>
#include <string>

using bots::campPreyCounts;
using bots::charmedHi;
using bots::clearHuntFocus;
using bots::crowdPickHi;
using bots::huntToughest;
using bots::nameAvoided;
using bots::orderedThisMob;
using bots::pickingHi;
using bots::preyPickOk;
using bots::rememberDeath;

namespace
{

auto fail(const std::string& line) -> void
{
    std::cerr << "FAIL " << line << "\n";
}

} // namespace

int main()
{
    using bots::SoloCon;
    using bots::soloConAllowed;
    int failed = 0;

    const std::uint8_t cons[] = {
        static_cast<std::uint8_t>(SoloCon::TooWeak),
        static_cast<std::uint8_t>(SoloCon::IncrediblyEasyPrey),
        static_cast<std::uint8_t>(SoloCon::EasyPrey),
        static_cast<std::uint8_t>(SoloCon::DecentChallenge),
        static_cast<std::uint8_t>(SoloCon::EvenMatch),
        static_cast<std::uint8_t>(SoloCon::Tough),
        static_cast<std::uint8_t>(SoloCon::VeryTough),
        static_cast<std::uint8_t>(SoloCon::IncrediblyTough),
    };
    for (const std::uint8_t con : cons)
    {
        for (const bool party : { false, true })
        {
            for (const bool ordered : { false, true })
            {
                const bool want = party || ordered || con <= static_cast<std::uint8_t>(SoloCon::EvenMatch);
                if (soloConAllowed(con, party, ordered) != want)
                {
                    fail("con " + std::to_string(con) + " party " + std::to_string(party) + " ordered " + std::to_string(ordered));
                    ++failed;
                }
            }
        }
    }
    // A value past the table is still not a solo pick.
    if (soloConAllowed(200, false, false))
    {
        fail("unknown con allowed");
        ++failed;
    }
    if (!soloConAllowed(200, true, false) || !soloConAllowed(200, false, true))
    {
        fail("party or order rejected an unknown con");
        ++failed;
    }

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::time_point{};
    bots::SoloDeaths book(3);
    book.remember(7, 108, "Onyx_Quadav", t0);
    if (!book.avoids(7, 108, "Onyx Quadav", t0 + std::chrono::minutes(29)))
    {
        fail("death still remembered inside 30 min");
        ++failed;
    }
    if (book.avoids(7, 108, "onyx quadav", t0 + bots::kSoloDeathFor))
    {
        fail("death remembered at 30 min");
        ++failed;
    }
    if (book.avoids(7, 109, "Onyx Quadav", t0) || book.avoids(8, 108, "Onyx Quadav", t0) || book.avoids(7, 108, "Amethyst Quadav", t0))
    {
        fail("death matched another bot, zone, or name");
        ++failed;
    }

    book.remember(7, 108, "old", t0);
    book.remember(7, 108, "new", t0 + bots::kSoloDeathFor);
    if (book.size() != 1 || book.avoids(7, 108, "old", t0 + bots::kSoloDeathFor) || !book.avoids(7, 108, "new", t0 + bots::kSoloDeathFor))
    {
        fail("expired row was kept");
        ++failed;
    }

    bots::SoloDeaths full(3);
    full.remember(1, 1, "a", t0);
    full.remember(1, 1, "b", t0);
    full.remember(1, 1, "c", t0);
    full.remember(1, 1, "b", t0 + std::chrono::minutes(1));
    full.remember(1, 1, "d", t0 + std::chrono::minutes(1));
    if (full.size() != full.cap() || full.avoids(1, 1, "a", t0) || !full.avoids(1, 1, "b", t0) || !full.avoids(1, 1, "d", t0))
    {
        fail("book grew past its cap or dropped the refreshed name");
        ++failed;
    }
    const auto before = full.size();
    full.remember(1, 1, "___", t0);
    full.remember(0, 1, "e", t0);
    if (full.size() != before)
    {
        fail("empty name or bot 0 was stored");
        ++failed;
    }

    // SAFE_SOLO_PICKS off. One row per function the switch changes, and the result is the
    // answer from before the gate (f7026fb). A Tough avoided mob is still allowed.
    const auto tough = static_cast<std::uint8_t>(SoloCon::Tough);
    const auto even  = static_cast<std::uint8_t>(SoloCon::EvenMatch);
    struct Row
    {
        const char* fn;
        int         got;
        int         want;
    };
    const Row off[] = {
        { "crowdPickHi", crowdPickHi(false, false), 1 },
        { "huntToughest", huntToughest(false, false, false), 1 },
        { "pickingHi", pickingHi(2, true, false), 2 },
        { "charmedHi", charmedHi(true, false), 2 },
        { "preyPickOk", preyPickOk(false, false, false, tough, true, false) ? 1 : 0, 1 },
        { "campPreyCounts", campPreyCounts(false, true) ? 1 : 0, 1 },
        { "clearHuntFocus", clearHuntFocus(false, false, false, false, false, false, false) ? 1 : 0, 0 },
        { "rememberDeath", rememberDeath(false, false) ? 1 : 0, 0 },
        { "orderedThisMob", preyPickOk(false, false, orderedThisMob(5, 9), tough, true, false) ? 1 : 0, 1 },
    };
    for (const auto& row : off)
    {
        if (row.got != row.want)
        {
            fail(std::string(row.fn) + " off path");
            ++failed;
        }
    }

    bots::DeathLook closed;
    bots::soloDeathBook().remember(7, 108, "Onyx Quadav", t0);
    if (nameAvoided(closed, 108, "Onyx Quadav", "Onyx_Quadav"))
    {
        fail("nameAvoided off path");
        ++failed;
    }
    bots::DeathLook open;
    open.on   = true;
    open.bot  = 7;
    open.tick = t0;
    if (!nameAvoided(open, 108, "Onyx Quadav", "other"))
    {
        fail("nameAvoided missed a stored name");
        ++failed;
    }
    if (nameAvoided(open, 109, "Onyx Quadav", "Onyx Quadav"))
    {
        fail("nameAvoided matched another zone");
        ++failed;
    }

    const Row on[] = {
        { "crowdPickHi on", crowdPickHi(false, true), 0 },
        { "crowdPickHi weak", crowdPickHi(true, false), 0 },
        { "huntToughest on", huntToughest(false, false, true), 0 },
        { "huntToughest party", huntToughest(true, false, true), 1 },
        { "huntToughest big", huntToughest(true, true, true), 3 },
        { "huntToughest big off", huntToughest(true, true, false), 3 },
        { "pickingHi on", pickingHi(2, true, true), 0 },
        { "pickingHi party", pickingHi(2, false, true), 2 },
        { "pickingHi low mage", pickingHi(-1, true, true), -1 },
        { "charmedHi on", charmedHi(true, true), 0 },
        { "charmedHi party", charmedHi(false, true), 2 },
        { "preyPickOk tough", preyPickOk(true, false, false, tough, false, false) ? 1 : 0, 0 },
        { "preyPickOk even", preyPickOk(true, false, false, even, false, false) ? 1 : 0, 1 },
        { "preyPickOk ordered", preyPickOk(true, false, true, tough, true, false) ? 1 : 0, 1 },
        { "preyPickOk other order", preyPickOk(true, false, orderedThisMob(5, 9), tough, false, false) ? 1 : 0, 0 },
        { "preyPickOk party", preyPickOk(true, true, false, tough, true, false) ? 1 : 0, 1 },
        { "preyPickOk nm", preyPickOk(true, false, false, tough, false, true) ? 1 : 0, 1 },
        { "preyPickOk nm death", preyPickOk(true, false, false, even, true, true) ? 1 : 0, 0 },
        { "campPreyCounts on", campPreyCounts(true, true) ? 1 : 0, 0 },
        { "campPreyCounts live", campPreyCounts(true, false) ? 1 : 0, 1 },
        { "clearHuntFocus on", clearHuntFocus(true, false, false, false, false, false, false) ? 1 : 0, 1 },
        { "clearHuntFocus order", clearHuntFocus(true, false, true, false, false, false, false) ? 1 : 0, 0 },
        { "rememberDeath on", rememberDeath(true, false) ? 1 : 0, 1 },
        { "rememberDeath party", rememberDeath(true, true) ? 1 : 0, 0 },
        { "orderedThisMob hit", orderedThisMob(5, 5) ? 1 : 0, 1 },
        { "orderedThisMob miss", orderedThisMob(5, 9) ? 1 : 0, 0 },
        { "orderedThisMob zero", orderedThisMob(0, 0) ? 1 : 0, 0 },
    };
    for (const auto& row : on)
    {
        if (row.got != row.want)
        {
            fail(std::string(row.fn));
            ++failed;
        }
    }

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
