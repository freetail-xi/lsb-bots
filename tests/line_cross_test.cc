// LINE_CROSS_FIX: a zone line whose landing is cut off is not a road (bot_party_local.h kIslandLandings).
// The search keeps one label per zone, as bot_route.cpp's planner does, so the cheapest line INTO Jugner sets where the
// next leg starts. It has no dungeon tiers, warps or services. Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/line_cross_test.cc -o /tmp/lc && /tmp/lc

#include "bot_party_local.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{

struct P
{
    float x;
    float y;
    float z;
};

struct Line
{
    int         from;
    std::string tag;
    int         to;
    P           origin;
    P           landing;
};

#include "tests/valkurm_ghelsba_lines.h"

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    if (ok)
    {
        ++gPassed;
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

auto indexOf(const std::string& name) -> int
{
    for (std::size_t i = 0; i < kZoneNames.size(); ++i)
    {
        if (kZoneNames[i] == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const int kCarp   = indexOf("carpenters_landing");
const int kJugner = indexOf("jugner_forest");

// The table has no line ids and its own zone numbers: the two zones and the line under test are mapped to the server's.
auto closed(const bool on, const Line& line) -> bool
{
    if (line.from != kCarp || line.to != kJugner)
    {
        return false;
    }
    const std::uint32_t id = line.tag == "z022" ? 842150010u : 808595578u;
    return bots::partylocal::islandLanding(on, bots::partylocal::kCarpentersLanding, bots::partylocal::kJugnerForest, id);
}

struct Road
{
    std::vector<float>       dist;
    std::vector<std::string> via; // the line each zone was entered by
};

auto roads(const int start, const P& at, const bool on) -> Road
{
    const auto        n = kZoneNames.size();
    Road              out{ std::vector<float>(n, std::numeric_limits<float>::infinity()), std::vector<std::string>(n) };
    std::vector<P>    entry(n, at);
    std::vector<char> done(n, 0);
    out.dist[static_cast<std::size_t>(start)] = 0.0f;
    for (;;)
    {
        std::size_t u = n;
        for (std::size_t i = 0; i < n; ++i)
        {
            if (done[i] == 0 && std::isfinite(out.dist[i]) && (u == n || out.dist[i] < out.dist[u]))
            {
                u = i;
            }
        }
        if (u == n)
        {
            return out;
        }
        done[u] = 1;
        for (const auto& line : kLines)
        {
            if (line.from != static_cast<int>(u) || closed(on, line))
            {
                continue;
            }
            const auto  v    = static_cast<std::size_t>(line.to);
            const float next = out.dist[u] + std::hypot(line.origin.x - entry[u].x, line.origin.z - entry[u].z);
            if (done[v] == 0 && next < out.dist[v])
            {
                out.dist[v] = next;
                out.via[v]  = line.tag;
                entry[v]    = line.landing;
            }
        }
    }
}

} // namespace

int main()
{
    using namespace bots::partylocal;
    // A walk behind a real player keeps the line; every other walk does not.
    const RealFollowFacts none{};
    const RealFollowFacts led{ .playerFollow = true, .withPlayer = false, .realInGroup = false, .huntFollow = false };
    const RealFollowFacts away{ .playerFollow = false, .withPlayer = true, .realInGroup = false, .huntFollow = false };
    const RealFollowFacts group{ .playerFollow = false, .withPlayer = false, .realInGroup = true, .huntFollow = false };
    const RealFollowFacts hunt{ .playerFollow = false, .withPlayer = false, .realInGroup = false, .huntFollow = true };
    check(followsRealPlayer("pfollow", led) && followsRealPlayer("follow", led), "a member of a player-led party");
    check(followsRealPlayer("pfollow", group), "a follow order, a filler healer or a subjob party: a player in the group");
    check(followsRealPlayer("pfollow", away), "a player on another map process");
    check(followsRealPlayer("hunt help", hunt), "a hunt help that walks with its player");
    check(!followsRealPlayer("hunt help", none), "a hunt help on the way to an NM camp is not a follow");
    check(!followsRealPlayer("pfollow", none) && !followsRealPlayer("follow", none), "a bot party's own follow is not");
    for (const char* own : { "camp", "recruit", "party", "farm", "mission", "bag", "shop", "citizen", "subhelp", "starter" })
    {
        check(!followsRealPlayer(own, group) && !followsRealPlayer(own, led), std::string("own trip: ") + own);
    }

    check(kCarp >= 0 && kJugner >= 0, "the table has both zones");
    check(islandLanding(true, kCarpentersLanding, kJugnerForest, 842150010u), "on: z022 is closed");
    check(!islandLanding(false, kCarpentersLanding, kJugnerForest, 842150010u), "off: z022 is a road");
    check(!islandLanding(true, kCarpentersLanding, kJugnerForest, 808595578u), "on: z020 stays a road");
    check(!deadLine(kCarpentersLanding, "z022", 842150010u) && !deadLineWarps(true, kCarpentersLanding, "z022", 842150010u),
          "z022 is not a dead line, so grants never warp a bot onto its landing");

    const auto jugner = static_cast<std::size_t>(kJugner);
    const P    north{ -479.6f, -8.1f, 665.4f }; // Carpenters' Landing, in from Northern San d'Oria
    const auto before = roads(kCarp, north, false);
    const auto after  = roads(kCarp, north, true);
    check(before.via[jugner] == "z022", "the bug: the cheapest line into Jugner is z022 (" + before.via[jugner] + ")");
    check(after.via[jugner] == "z020", "on: Jugner is entered by z020 (" + after.via[jugner] + ")");
    std::cout << "Carpenters north landing to Jugner: " << before.dist[jugner] << " -> " << after.dist[jugner] << " yalms straight\n";

    // Nothing is cut off: every zone reached from every zone before is reached after.
    int lost = 0;
    for (std::size_t s = 0; s < kZoneNames.size(); ++s)
    {
        const auto a = roads(static_cast<int>(s), P{ 0.0f, 0.0f, 0.0f }, false);
        const auto b = roads(static_cast<int>(s), P{ 0.0f, 0.0f, 0.0f }, true);
        for (std::size_t z = 0; z < kZoneNames.size(); ++z)
        {
            lost += std::isfinite(a.dist[z]) && !std::isfinite(b.dist[z]) ? 1 : 0;
        }
    }
    check(lost == 0, "no zone loses its road (" + std::to_string(lost) + ")");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
