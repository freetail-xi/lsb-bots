// FAR_DEEP_SEARCH: the rules round the module's deeper far search (bot_far_deep_query.h), without Detour or server types.
// tests/fardeep_test.cc compiles this header alone.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace bots::fardeep
{

// Search nodes. The server's query has 2048, and long roads run out of it. On the public meshes, every arrival to every exit
// of 93 zones: with 12288 the walk crosses all but 2 of 111 pairs that have a road and trap today (8192 leaves 10).
inline constexpr int   kNodes      = 12288;
inline constexpr int   kPolys      = 1024;   // corridor and corner limit. The longest road seen has 651 polygons (the server's limit is 512)
inline constexpr float kGoalReach  = 8.0f;   // a whole path that ends farther than this from its goal was cut short
inline constexpr float kNearerGain = 20.0f;  // bot_route.cpp kFarChainGain: a partial end is worth walking when it is this much nearer
inline constexpr float kStandFar   = 200.0f; // farther than this from the line (flat) the far planner goes before a known stand

// The server's search reached the goal: nothing to add.
inline constexpr auto enough(const bool found, const bool partial, const float endToGoal) -> bool
{
    return found && !partial && endToGoal <= kGoalReach;
}

struct Result
{
    bool  found{};
    bool  partial{};
    float endFlat{}; // its end to the goal, flat
};

// Whether the deep result replaces the server's. Whole: yes. Partial: only when it ran out of nodes too (the goal may be
// farther on) and ends nearer by kNearerGain. A partial that ran out of ground means the goal is cut off: today's result stays.
inline constexpr auto takeDeep(const Result& deep, const bool deepOutOfNodes, const Result& server) -> bool
{
    if (!deep.found)
    {
        return false;
    }
    if (!deep.partial)
    {
        return true;
    }
    return deepOutOfNodes && (!server.found || deep.endFlat + kNearerGain <= server.endFlat);
}

// A stand judged from across the zone sends the bot at the line by the server's search alone.
inline constexpr auto plannerBeforeStand(const bool on, const float flatToLine) -> bool
{
    return on && flatToLine > kStandFar;
}

// The stand was put off for a far plan, and that plan is final without a route to follow: take the stand after all.
inline constexpr auto backToStand(const bool putOff, const bool planned, const bool followed, const bool waiting) -> bool
{
    return putOff && planned && !followed && !waiting;
}

// Counts for the hourly line.
struct Hour
{
    std::int64_t searches{}; // forward far searches while the switch was on
    std::int64_t short_{};   // of those, the server's search did not reach the goal
    std::int64_t whole{};    // of those, the deep search did
    std::int64_t nearer{};   // of those, it ended nearer and its partial path was taken
    std::int64_t noMesh{};   // no Detour mesh to search: today's result
    std::int64_t deepNs{};
    std::int64_t worstNs{};

    void noteDeep(const std::int64_t ns)
    {
        deepNs += ns;
        worstNs = std::max(worstNs, ns);
    }
};

inline auto hourLine(const Hour& hour) -> std::string
{
    const auto   runs = hour.short_ - hour.noMesh;
    const double mean = runs > 0 ? static_cast<double>(hour.deepNs) / 1e6 / static_cast<double>(runs) : 0.0;
    char         text[256];
    std::snprintf(text, sizeof(text), "bots: far deep hour: searches %lld, 2048 nodes short %lld, now whole %lld, nearer %lld, no mesh %lld, deep avg %.2f ms worst %.2f ms",
                  static_cast<long long>(hour.searches), static_cast<long long>(hour.short_), static_cast<long long>(hour.whole), static_cast<long long>(hour.nearer),
                  static_cast<long long>(hour.noMesh), mean, static_cast<double>(hour.worstNs) / 1e6);
    return text;
}

} // namespace bots::fardeep
