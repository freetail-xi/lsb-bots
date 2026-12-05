// S415 R10: settle's floor search (bot_ground.h floorBisect) gives the old bisection's answer with fewer rays.
// Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/ground_test.cc -o /tmp/ground_test && /tmp/ground_test

#include "bot_ground.h"

#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <string>

using bots::ground::FloorStats;
using bots::ground::floorBisect;

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = "")
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

// bot_move.cpp groundBelow before R10, with the ray as a predicate.
template <class Blocked>
auto oldGround(const float y, Blocked&& blocked, int& rays) -> float
{
    const float top  = y - 1.5f;
    float       low  = top;
    float       high = y + 6.0f;
    const auto  ray  = [&](const float to)
    {
        ++rays;
        return blocked(to);
    };
    if (!ray(high))
    {
        return y;
    }
    for (int step = 0; step < 12; ++step)
    {
        const float mid = (low + high) / 2.0f;
        if (ray(mid))
        {
            high = mid;
        }
        else
        {
            low = mid;
        }
    }
    return high;
}

auto newGround(const float y, const std::optional<float> guess, auto&& blocked, FloorStats& stats) -> float
{
    return floorBisect(y - 1.5f, y + 6.0f, guess, blocked, &stats).value_or(y);
}

void sameAnswer()
{
    std::mt19937                          rng(1234);
    std::uniform_real_distribution<float> posY(-200.0f, 200.0f);
    std::uniform_real_distribution<float> off(-1.4f, 8.0f);   // floor from just under top to past high (no floor)
    std::uniform_real_distribution<float> near(-0.05f, 0.05f); // a path step leaves the bot near the floor
    int        mismatch = 0;
    int        oldRays  = 0;
    FloorStats near_;
    FloorStats far_;
    for (int i = 0; i < 200000; ++i)
    {
        const float y      = posY(rng);
        const bool  onIt   = (i % 2) == 0;
        const float floorY = onIt ? y + near(rng) : y + off(rng);
        // A monotone ray: blocked once the ray from top reaches the floor.
        const auto blocked = [&](const float to) { return to >= floorY; };
        int        rays    = 0;
        const auto want    = oldGround(y, blocked, rays);
        oldRays += rays;
        const auto got = newGround(y, y, blocked, onIt ? near_ : far_);
        if (got != want) // bit for bit
        {
            ++mismatch;
        }
    }
    check(mismatch == 0, "same floor as the old bisection, bit for bit", std::to_string(mismatch) + " mismatches in 200000");
    const double nearPer = static_cast<double>(near_.rays) / static_cast<double>(near_.searches);
    const double farPer  = static_cast<double>(far_.rays) / static_cast<double>(far_.searches);
    check(nearPer <= 9.0, "bot on the floor: rays per search", std::to_string(nearPer) + " (old " + std::to_string(oldRays / 200000.0) + " overall)");
    check(farPer <= 15.0, "floor anywhere: never more than 2 over the old count", std::to_string(farPer));
    check(near_.held == near_.searches, "guess held for every bot within the band", std::to_string(near_.held));
}

void noFloor()
{
    FloorStats stats;
    const auto clear = [](const float) { return false; };
    check(newGround(10.0f, 10.0f, clear, stats) == 10.0f, "no floor below: keeps the bot's y");
    check(stats.rays == 2, "no floor: the guess ray and the ray to high", std::to_string(stats.rays));
    FloorStats none;
    check(newGround(10.0f, std::nullopt, clear, none) == 10.0f && none.rays == 1, "no guess: the old single ray");
}

void worstCase()
{
    // Every floor height from just under top to high: the same answer, and never more than 2 rays over the old 13.
    int        worst = 0;
    for (float d = -1.49f; d < 6.0f; d += 0.01f)
    {
        const float y      = 50.0f;
        const float floorY = y + d;
        const auto  blocked = [&](const float to) { return to >= floorY; };
        FloorStats  one;
        int         rays = 0;
        const auto  want = oldGround(y, blocked, rays);
        const auto  got  = newGround(y, y, blocked, one);
        worst            = std::max<int>(worst, static_cast<int>(one.rays));
        if (got != want)
        {
            ++gFailed;
            std::cout << "FAIL  sweep mismatch at " << d << "\n";
            return;
        }
    }
    check(worst <= 15, "sweep of floor heights: same answer, at most 15 rays", std::to_string(worst));
}

int main()
{
    sameAnswer();
    noFloor();
    worstCase();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
