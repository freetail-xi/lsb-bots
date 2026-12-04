// Con gate and the death memory. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/solo_pick_test.cc -o /tmp/solo_pick_test && /tmp/solo_pick_test

#include "bot_solo_pick.h"

#include <chrono>
#include <iostream>
#include <string>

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

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
