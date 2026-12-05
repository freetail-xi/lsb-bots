//
// S415 R10: settle's floor search (bot_move.cpp groundBelow) with fewer collision rays and the same answer.
// No server types. tests/ground_test.cc compiles this header on its own.
//
// groundBelow casts a downward ray from top (1.5 yalms above the bot; y grows downward) to high (6 below), and when
// it is blocked bisects 12 times between top and high: 13 rays for every bot that moved in x/z this tick. At 784
// online with ~200 bots walking that was ~650 rays a tick, most of the navmesh query count.
//
// blocked(y) = "the ray from top down to y hits the collision mesh" only grows with y (a longer ray from the same
// start contains the shorter one), so the bisection's answer is fixed by where the first floor below top is. A ray
// already cast tells the answer for every later probe above (clear) or below (blocked) it. floorBisect runs the
// very same probes in the same order (the same float mids) but first casts two rays a little above and below a
// guess (the bot's own height: a path step leaves it on or next to the floor), and then casts a ray only for a mid
// that falls between the closest known clear and blocked heights. Same result, bit for bit, whenever blocked is
// monotone; with the floor inside the guess band ~8.6 rays instead of 13 (test), on a bad guess at most 2 more.
//

#pragma once

#include <cstdint>
#include <limits>
#include <optional>

namespace bots::ground
{

inline constexpr int   kBisectSteps = 12;     // groundBelow's bisection steps (unchanged)
inline constexpr float kGuessBand   = 0.0625f; // the two guess rays sit this far above and below the guess

struct FloorStats
{
    std::int64_t searches{}; // floorBisect calls
    std::int64_t rays{};     // rays actually cast
    std::int64_t held{};     // the floor was inside the guess band (both guess rays agreed with it)
};

// This minute's settle searches (bot_move.cpp groundBelow adds, the module's minute line takes).
inline FloorStats gMinute;

// The old loop's answer, by construction: nullopt when the ray to high is clear (the caller keeps the bot's y),
// else the bisection's high after steps halvings. blocked(y) casts one ray from top to y.
template <class Blocked>
auto floorBisect(const float top, float high, const std::optional<float> guess, Blocked&& blocked, FloorStats* stats = nullptr, const int steps = kBisectSteps,
                 const float band = kGuessBand) -> std::optional<float>
{
    float knownBlocked = std::numeric_limits<float>::infinity();  // smallest y known blocked
    float knownClear   = -std::numeric_limits<float>::infinity(); // largest y known clear
    std::int64_t rays  = 0;
    const auto   ask   = [&](const float y) -> bool
    {
        if (y >= knownBlocked)
        {
            return true;
        }
        if (y <= knownClear)
        {
            return false;
        }
        ++rays;
        if (blocked(y))
        {
            knownBlocked = y;
            return true;
        }
        knownClear = y;
        return false;
    };
    bool held = false;
    if (guess && *guess + band < high && *guess - band > top)
    {
        // Below the guess first: clear there means the floor is lower still and the ray above the guess is not needed.
        if (ask(*guess + band))
        {
            held = !ask(*guess - band);
        }
    }
    std::optional<float> out;
    if (ask(high))
    {
        float low = top;
        for (int step = 0; step < steps; ++step)
        {
            const float mid = (low + high) / 2.0f;
            if (ask(mid))
            {
                high = mid;
            }
            else
            {
                low = mid;
            }
        }
        out = high;
    }
    if (stats != nullptr)
    {
        ++stats->searches;
        stats->rays += rays;
        stats->held += held ? 1 : 0;
    }
    return out;
}

} // namespace bots::ground
