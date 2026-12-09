// S415 R10: settle's floor search (bot_ground.h floorBisect) gives the old bisection's answer with fewer rays.
// S415 R11: groundNearest's (bot_ground.h nearestFloor) gives the old four queries' answer with fewer queries.
// Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/ground_test.cc -o /tmp/ground_test && /tmp/ground_test

#include "bot_ground.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

using bots::ground::FloorStats;
using bots::ground::floorBisect;
using bots::ground::nearestFloor;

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


// S415 R11: bot_move.cpp groundNearest before R11, with XiMesh::query as a function of the probe height.
template <class Query>
auto oldNearest(const float y, Query&& query, int& queries) -> float
{
    float best    = y;
    float bestGap = 6.0f;
    for (const float probe : { y - 8.0f, y - 4.0f, y, y + 2.0f })
    {
        ++queries;
        if (const std::optional<float> hit = query(probe))
        {
            const float gap = std::fabs(*hit - y);
            if (gap < bestGap)
            {
                bestGap = gap;
                best    = *hit;
            }
        }
    }
    return best;
}

// XiMeshImpl::query on one column: the smallest floor f with f >= probe - 0.01 (y grows downward).
auto columnQuery(const std::vector<float>& floors)
{
    return [&floors](const float probe) -> std::optional<float>
    {
        std::optional<float> best;
        for (const float f : floors)
        {
            if (f >= probe - 0.01f && (!best || f < *best))
            {
                best = f;
            }
        }
        return best;
    };
}

void nearestSameAnswer()
{
    std::mt19937                          rng(4321);
    std::uniform_real_distribution<float> posY(-300.0f, 300.0f);
    std::uniform_real_distribution<float> spread(-12.0f, 12.0f); // decks above and below, some past every probe
    std::uniform_real_distribution<float> near(-0.08f, 0.08f);   // the bot's own floor after a path step
    std::uniform_int_distribution<int>    count(0, 4);
    std::uniform_int_distribution<int>    kind(0, 9);
    std::uniform_real_distribution<float> edge(0.0f, 0.06f);
    std::uniform_int_distribution<int>    steps(-768, 768);       // dyadic offsets: exact ties and probe bounds
    int        mismatch = 0;
    std::int64_t oldQueries = 0;
    FloorStats onFloor;
    FloorStats anywhere;
    const int  cases = 400000;
    for (int i = 0; i < cases; ++i)
    {
        const int   shape = kind(rng);
        const float y     = shape == 7 ? static_cast<float>(steps(rng)) / 4.0f : posY(rng);
        std::vector<float> floors;
        const bool         walking = shape <= 3;
        if (walking)
        {
            floors.push_back(y + near(rng));
        }
        for (int n = count(rng); n > 0; --n)
        {
            switch (shape)
            {
                case 4: // exactly on a probe's bound, or one float either side of it
                {
                    const float probes[] = { y - 8.0f, y - 4.0f, y, y + 2.0f };
                    float       f        = probes[std::uniform_int_distribution<int>(0, 3)(rng)] - 0.01f;
                    const int   nudge    = std::uniform_int_distribution<int>(-1, 1)(rng);
                    if (nudge != 0)
                    {
                        f = std::nextafter(f, nudge > 0 ? 1e9f : -1e9f);
                    }
                    floors.push_back(f);
                    break;
                }
                case 5: // a mirrored pair: the same gap above and below (the tie rule)
                case 7:
                {
                    const float g = static_cast<float>(std::uniform_int_distribution<int>(0, 32)(rng)) / 8.0f;
                    floors.push_back(y - g);
                    floors.push_back(y + g);
                    break;
                }
                case 8: // y+2's skip bound (~1.99): a floor above near that gap and one just past the bound below
                    floors.push_back(y - (1.97f + edge(rng)));
                    floors.push_back(y + 2.0f - 0.01f + edge(rng) - 0.01f);
                    break;
                case 9: // y-8's skip bound (~4.01): a floor just past y-4's reach and one below near that gap
                    floors.push_back(y - 4.0f - 0.01f - edge(rng));
                    floors.push_back(y + 4.0f + edge(rng) - 0.01f);
                    break;
                case 6: // around the 6 yalm limit
                {
                    const float d = 6.0f + static_cast<float>(std::uniform_int_distribution<int>(-2, 2)(rng)) / 64.0f;
                    floors.push_back(std::uniform_int_distribution<int>(0, 1)(rng) ? y + d : y - d);
                    break;
                }
                default:
                    floors.push_back(y + spread(rng));
                    break;
            }
        }
        const auto query   = columnQuery(floors);
        int        queries = 0;
        const auto want    = oldNearest(y, query, queries);
        oldQueries += queries;
        const auto got = nearestFloor(y, query, walking ? &onFloor : &anywhere);
        if (std::bit_cast<std::uint32_t>(got) != std::bit_cast<std::uint32_t>(want))
        {
            ++mismatch;
        }
    }
    check(mismatch == 0, "nearest: same floor as the four old queries, bit for bit", std::to_string(mismatch) + " mismatches in " + std::to_string(cases));
    const double walkPer = static_cast<double>(onFloor.nearQueries) / static_cast<double>(onFloor.nearSearches);
    const double anyPer  = static_cast<double>(anywhere.nearQueries) / static_cast<double>(anywhere.nearSearches);
    check(walkPer <= 2.0, "nearest, bot on its floor: queries per search", std::to_string(walkPer) + " (old 4)");
    check(anyPer <= 4.0, "nearest, any column: never more than the old 4", std::to_string(anyPer) + " (old " + std::to_string(static_cast<double>(oldQueries) / cases) + ")");
}

void nearestCases()
{
    // An open floor right under the bot: y-4 finds it and answers y; y-8 and y+2 cannot be closer.
    {
        const std::vector<float> floors{ 50.03f };
        FloorStats               stats;
        int                      q    = 0;
        const bool               same = nearestFloor(50.0f, columnQuery(floors), &stats) == oldNearest(50.0f, columnQuery(floors), q);
        check(same && stats.nearQueries == 1,
              "open floor: 1 query", std::to_string(stats.nearQueries));
    }
    // A deck 5 above and the floor just above the bot (stepping uphill): y-4 then y; y-8 and y+2 are skipped.
    {
        const std::vector<float> floors{ 45.0f, 49.95f, 58.0f };
        FloorStats               stats;
        int                      q    = 0;
        const bool               same = nearestFloor(50.0f, columnQuery(floors), &stats) == oldNearest(50.0f, columnQuery(floors), q);
        check(same && stats.nearQueries == 2,
              "uphill under a deck: 2 queries", std::to_string(stats.nearQueries));
    }
    // Nothing anywhere: the bot keeps its y (y-4 and y-8 both empty, y and y+2 follow).
    {
        const std::vector<float> floors;
        FloorStats               stats;
        const bool               kept = nearestFloor(50.0f, columnQuery(floors), &stats) == 50.0f;
        check(kept && stats.nearQueries == 2, "no floor: keeps y, 2 queries",
              std::to_string(stats.nearQueries));
    }
    // A tie: 1 above and 1 below. The old loop keeps the earlier probe's (upper) floor.
    {
        const std::vector<float> floors{ 49.0f, 51.0f };
        int                      q = 0;
        check(nearestFloor(50.0f, columnQuery(floors)) == 49.0f && oldNearest(50.0f, columnQuery(floors), q) == 49.0f, "tie: the upper floor, as before");
    }
}

void nearestSweep()
{
    // Two floors swept over every pair of heights around the bot: always the old answer.
    int mismatch = 0;
    int worst    = 0;
    for (float a = -10.0f; a <= 10.0f; a += 0.125f)
    {
        for (float b = a; b <= 10.0f; b += 0.25f)
        {
            const float              y = 20.0f;
            const std::vector<float> floors{ y + a, y + b };
            FloorStats               stats;
            int                      q = 0;
            if (nearestFloor(y, columnQuery(floors), &stats) != oldNearest(y, columnQuery(floors), q))
            {
                ++mismatch;
            }
            worst = std::max<int>(worst, static_cast<int>(stats.nearQueries));
        }
    }
    check(mismatch == 0 && worst <= 4, "nearest: two-floor sweep, same answer, at most 4 queries", std::to_string(mismatch) + " mismatches, worst " + std::to_string(worst));
}

int main()
{
    sameAnswer();
    noFloor();
    worstCase();
    nearestSameAnswer();
    nearestCases();
    nearestSweep();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
