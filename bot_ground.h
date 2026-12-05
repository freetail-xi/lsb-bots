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

#include <array>
#include <cmath>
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
    // S415 R11: groundNearest (PATH_GUARD on) through nearestFloor.
    std::int64_t nearSearches{}; // nearestFloor calls
    std::int64_t nearQueries{};  // point queries actually made (4 a call before R11)
};

// This minute's settle searches (bot_move.cpp groundBelow / groundNearest add, the module's minute line takes).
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

// S415 R11: settle's floor search with PATH_GUARD on (bot_move.cpp groundNearest), with fewer point queries and the
// same answer.
//
// groundNearest asks XiMesh::query at four heights, y-8, y-4, y and y+2 (y grows downward), and keeps the hit
// closest to the bot's y (strictly closer than the best so far, which starts at 6 yalms, so a tie goes to the earlier
// probe). query(p) is the first floor at or below p: the smallest floor height f with f >= p - eps (XiMeshImpl::query
// keeps triY >= y - kFloorEpsilon, eps 0.01, and the smallest of them over the 3x3 cells). So, as with floorBisect's
// rays, a query already made answers others:
//   - query(q) found nothing: nothing at or below q, so no lower probe finds anything;
//   - query(q) found f, and f >= p - eps for a lower probe p: query(p) is f too;
//   - a lower probe r is known: query(p) is r's answer or a floor in [p - eps, r - eps), and the gaps such a floor can
//     have are bounded below (rounding is monotone, so the float gap keeps the bound). When that bound is above the
//     closest known gap (or at 6 or more), the probe cannot change the answer and is not made.
// The probes run in the order y-4, y, y-8, y+2 (a bot on an open floor: y-4 finds the floor under it and answers y,
// and y-8 and y+2 cannot be closer), then the old selection runs over the four answers in the old order. Same result,
// bit for bit, whenever query is that successor function; tests/ground_test.cc compares old and new.
inline constexpr float kNearestEps = 0.01f; // XiMeshImpl::query's kFloorEpsilon
inline constexpr float kNearestGap = 6.0f;  // a floor this far off or more is never taken

// query(p) -> std::optional<float>: the floor height XiMesh::query returns for probe height p (nullopt: no hit).
template <class Query>
auto nearestFloor(const float y, Query&& query, FloorStats* stats = nullptr, const float eps = kNearestEps) -> float
{
    enum class Known : std::uint8_t
    {
        No,
        Miss,
        Hit,
    };
    const std::array<float, 4> probes{ y - 8.0f, y - 4.0f, y, y + 2.0f };
    std::array<Known, 4>       known{ Known::No, Known::No, Known::No, Known::No };
    std::array<float, 4>       value{};
    std::int64_t               queries = 0;
    for (const int i : { 1, 2, 0, 3 })
    {
        const float lo = probes[i] - eps; // the query's own bound: a floor counts when f >= lo
        // A known probe above this one answers it.
        bool done = false;
        for (int q = 0; q < i && !done; ++q)
        {
            if (known[q] == Known::Miss)
            {
                known[i] = Known::Miss;
                done     = true;
            }
            else if (known[q] == Known::Hit && value[q] >= lo)
            {
                known[i] = Known::Hit;
                value[i] = value[q];
                done     = true;
            }
        }
        if (done)
        {
            continue;
        }
        // A floor this probe could add that is not known yet lies in [lo, hi): hi is the bound of the closest known
        // probe below it (its answer, or nothing, covers everything from there down).
        float hi = std::numeric_limits<float>::infinity();
        for (int r = i + 1; r < 4; ++r)
        {
            if (known[r] != Known::No)
            {
                hi = probes[r] - eps;
                break;
            }
        }
        float bound = 0.0f; // the smallest gap such a floor can have
        if (lo >= y)
        {
            bound = lo - y;
        }
        else if (hi <= y)
        {
            bound = y - hi;
        }
        float bestGap = kNearestGap;
        for (int k = 0; k < 4; ++k)
        {
            if (known[k] == Known::Hit)
            {
                bestGap = std::min(bestGap, std::fabs(value[k] - y));
            }
        }
        if (bound >= kNearestGap || bound > bestGap)
        {
            continue; // cannot be closer, nor tie with a lower floor
        }
        ++queries;
        if (const std::optional<float> hit = query(probes[i]))
        {
            known[i] = Known::Hit;
            value[i] = *hit;
        }
        else
        {
            known[i] = Known::Miss;
        }
    }
    // The old selection, in the old probe order.
    float best    = y;
    float bestGap = kNearestGap;
    for (int i = 0; i < 4; ++i)
    {
        if (known[i] != Known::Hit)
        {
            continue;
        }
        const float gap = std::fabs(value[i] - y);
        if (gap < bestGap)
        {
            bestGap = gap;
            best    = value[i];
        }
    }
    if (stats != nullptr)
    {
        ++stats->nearSearches;
        stats->nearQueries += queries;
    }
    return best;
}

} // namespace bots::ground
