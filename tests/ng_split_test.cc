// S415 R29: North Gustaberg as two planner nodes (bot_party_local.h NgNodes / lineTarget), on a tiny synthetic zone graph
// built from the zone.yaml lines (server-ref data/zones: north_gustaberg, south_gustaberg, port_bastok, konschtat_highlands,
// dangruf_wadi, bastok_markets). The search below is the planner's shape (one label per node, lines priced by the
// straight walk from the node's entry to the line plus a zone change), not the planner itself.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/ng_split_test.cc -o /tmp/ng_split_test && /tmp/ng_split_test

#include "bot_party_local.h"
#include "bot_recruit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots::partylocal;

constexpr std::uint16_t kZones      = 300;
constexpr std::uint16_t kNG         = 106;
constexpr std::uint16_t kSG         = 107;
constexpr std::uint16_t kKonschtat  = 108;
constexpr std::uint16_t kOldton     = 11;
constexpr std::uint16_t kGusgen     = 196;
constexpr std::uint16_t kValkurm    = 103;
constexpr std::uint16_t kSelbina    = 248;
constexpr std::uint16_t kDangruf    = 191;
constexpr std::uint16_t kMarkets    = 235;
constexpr std::uint16_t kPortBastok = 236;

struct P
{
    float x{}, y{}, z{};
};

struct Line
{
    std::uint16_t from{};
    std::string   tag;
    std::uint16_t to{};
    P             origin;
    P             land;
};

// zone.yaml: from = origin, at = landing in the other zone.
const std::vector<Line> kLines = {
    // North Gustaberg
    { kNG, "z2y0", kPortBastok, { 660.046f, -3.085f, 302.725f }, { 142.002f, 4.969f, -2.008f } },
    { kNG, "z2y2", kSG, { 0.735f, -5.555f, -79.065f }, { 0.840f, -5.027f, 76.838f } },
    { kNG, "z2y4", kSG, { -440.639f, 33.094f, -276.308f }, { -440.502f, 35.486f, -121.753f } },
    { kNG, "z2y6", kKonschtat, { -518.828f, 33.034f, 592.074f }, { 101.543f, -75.453f, -607.531f } },
    { kNG, "z2ya", kDangruf, { -697.012f, 92.175f, 311.829f }, { 2.871f, -2.986f, 619.342f } },
    // into North Gustaberg
    { kPortBastok, "z6k0", kNG, { 150.300f, 5.934f, 6.330f }, { 660.004f, -2.478f, 306.236f } },
    { kSG, "z2z4", kNG, { 0.877f, -6.763f, 80.156f }, { 0.020f, -4.409f, -75.405f } },
    { kSG, "z2z6", kNG, { -440.465f, 33.268f, -118.436f }, { -440.792f, 35.531f, -272.901f } },
    { kKonschtat, "z300", kNG, { 101.199f, -77.595f, -611.982f }, { -518.867f, 35.538f, 588.640f } },
    { kDangruf, "z5b2", kNG, { 7.124f, -6.431f, 619.315f }, { -694.542f, 93.097f, 314.168f } },
    // S415 R31: North Gustaberg <-> Oldton Movalpolos (a dungeon), Oldton <-> Gusgen Mines <-> Konschtat, Konschtat <->
    // Valkurm Dunes <-> Selbina (server-ref zone.yaml)
    { kNG, "z2yc", kOldton, { 580.986f, -17.809f, 695.899f }, { -322.031f, 6.251f, -259.946f } },
    { kNG, "z2ye", kOldton, { 461.255f, -8.139f, 736.063f }, { -304.061f, -8.651f, -99.272f } },
    { kOldton, "z0b0", kNG, { -325.112f, 4.409f, -259.658f }, { 575.589f, -16.677f, 692.864f } },
    { kOldton, "z0b2", kNG, { -307.079f, -10.849f, -100.008f }, { 455.859f, -6.690f, 733.027f } },
    { kOldton, "z0b4", kGusgen, { -375.326f, -14.094f, 464.797f }, { 100.007f, -61.630f, -237.441f } },
    { kGusgen, "z5g2", kOldton, { 100.204f, -63.562f, -240.494f }, { -372.562f, -12.814f, 462.226f } },
    { kGusgen, "z5g0", kKonschtat, { 44.028f, -71.118f, -340.120f }, { 703.532f, 17.044f, 216.502f } },
    { kKonschtat, "z306", kGusgen, { 707.646f, 16.174f, 217.545f }, { 45.982f, -69.651f, -340.094f } },
    { kKonschtat, "z304", kValkurm, { -160.469f, 64.883f, 887.731f }, { 919.989f, -2.101f, -436.816f } },
    { kValkurm, "z2v0", kKonschtat, { 919.212f, -4.639f, -440.003f }, { -160.124f, 68.250f, 883.812f } },
    { kValkurm, "z2v4", kSelbina, { 60.003f, -7.529f, -154.537f }, { 17.981f, -16.806f, 99.830f } },
    { kSelbina, "z6w0", kValkurm, { 16.895f, -19.333f, 104.284f }, { 60.989f, -4.898f, -151.001f } },
    // Bastok Markets <-> South Gustaberg (positions only matter for the price)
    { kMarkets, "zmsg", kSG, { -360.0f, -10.0f, -170.0f }, { 400.0f, 0.0f, -380.0f } },
    { kSG, "zsgm", kMarkets, { 405.0f, 0.0f, -385.0f }, { -355.0f, -10.0f, -165.0f } },
};

auto walk(const P& a, const P& b) -> float
{
    return std::hypot(a.x - b.x, a.z - b.z) / 5.0f + 10.0f; // seconds at 5 yalms/s, plus the zone change
}

// S415 R34b: the zones zone.yaml types [dungeon] among this file's (server-ref data/zones): Oldton, Newton, Gusgen, Dangruf
// Wadi, Palborough, Zeruhn Mines, Korroloka, Kuftal, Gustav. Mine Shaft #2716 has no type.
constexpr std::uint16_t kZeruhn = 172, kKorroloka = 173, kKuftal = 174, kGustav = 212, kTeriggan = 113, kWestAltepa = 125, kBastokMines = 234;
constexpr std::uint16_t kPashhow = 109, kRolanberry = 110, kBatallia = 105, kJugner = 104, kLaTheine = 102;

auto dungeonZone(const std::uint16_t zone) -> bool
{
    return zone == kOldton || zone == 12 || zone == kGusgen || zone == kDangruf || zone == 143 || zone == kZeruhn || zone == kKorroloka ||
           zone == kKuftal || zone == kGustav;
}

struct Result
{
    std::vector<std::string> tags;
    bool                     found{};
    float                    seconds{};
    int                      dungeons{}; // S415 R34c: counted dungeons on the road (the goal node's tier)
    bool                     dungeonPass{};
};

// One label per node; a node's lines are those lineTarget lets out of it; a landing picks the node by its y.
// oldtonRule: S415 R31's oldtonThrough (the planner's exitOpen / relax skip); false is the R30 planner.
// deadRule: S415 R34's one-way dead lines (partylocal::deadLine: Konschtat z304 -> Valkurm); false is the R31 planner.
// lines: the graph (kLines, or kLines plus R34's long road round by the desert).
// countPass (S415 R34c): 0 off (no dungeon count), 1 the first pass (no counted dungeon), 2 the dungeon pass (nodes.tiers
// set: one tier per counted dungeon, lineTarget refuses past the last).
auto planPass(const NgNodes& nodes, const std::uint16_t startZone, const P& at, const std::uint16_t goal, const bool split, const bool oldtonRule,
              const bool deadRule, const std::vector<Line>& lines, const int countPass) -> Result
{
    const auto          width = nodes.width();
    std::vector<float>  dist(width, std::numeric_limits<float>::infinity());
    std::vector<int>    via(width, -1);
    std::vector<int>    prev(width, -1);
    std::vector<P>      entry(width);
    std::vector<char>   done(width, 0);
    const auto          start = split ? nodes.nodeOf(startZone, false, at.y) : startZone;
    dist[start]               = 0.0f;
    entry[start]              = at;
    for (;;)
    {
        int best = -1;
        for (int i = 0; i < width; ++i)
        {
            if (done[i] == 0 && dist[i] < std::numeric_limits<float>::infinity() && (best < 0 || dist[i] < dist[best]))
            {
                best = i;
            }
        }
        if (best < 0)
        {
            return {};
        }
        const auto u = static_cast<std::uint16_t>(best);
        done[u]      = 1;
        if (nodes.zone(u) == goal)
        {
            Result r;
            r.found    = true;
            r.seconds  = dist[u];
            r.dungeons = split ? nodes.tier(u) : 0;
            for (int n = u; n != start; n = prev[n])
            {
                r.tags.insert(r.tags.begin(), lines[static_cast<std::size_t>(via[n])].tag);
            }
            return r;
        }
        for (std::size_t li = 0; li < lines.size(); ++li)
        {
            const auto& line = lines[li];
            if (line.from != nodes.zone(u))
            {
                continue;
            }
            if (oldtonRule && oldtonThrough(line.to, goal))
            {
                continue;
            }
            if (deadRule && deadLine(line.from, line.tag))
            {
                continue;
            }
            const bool counted = countPass != 0 && dungeonZone(line.to) && !dungeonFree(line.to, goal);
            if (counted && countPass == 1)
            {
                continue;
            }
            std::uint16_t v = line.to;
            if (split)
            {
                const auto target = nodes.lineTarget(u, line.tag, line.to, line.land.y, counted);
                if (!target)
                {
                    continue;
                }
                v = *target;
            }
            else if (ngLineOffStand(line.from, line.tag, entry[u].y) && ngTerraceLine(line.from, line.tag))
            {
                continue; // R28's blanket skip on a single North Gustaberg node (only the terrace lines, off the terrace)
            }
            const float next = dist[u] + walk(entry[u], line.origin);
            if (done[v] == 0 && next < dist[v])
            {
                dist[v]  = next;
                via[v]   = static_cast<int>(li);
                prev[v]  = u;
                entry[v] = line.land;
            }
        }
    }
}

constexpr float kCapSeconds = 30.0f * 60.0f; // MOVE_HOP_MINUTES 30

// The planner's shape. countRule (S415 R34c): first a road with no counted dungeon, kept when under the cap; else the
// dungeon pass (at most kMaxRoadDungeons). false: no count (the planner before R34c).
auto plan(const NgNodes& nodes, const std::uint16_t startZone, const P& at, const std::uint16_t goal, const bool split = true, const bool oldtonRule = true,
          const bool deadRule = true, const std::vector<Line>& lines = kLines, const bool countRule = true) -> Result
{
    if (!countRule)
    {
        return planPass(nodes, startZone, at, goal, split, oldtonRule, deadRule, lines, 0);
    }
    const auto first = planPass(nodes, startZone, at, goal, split, oldtonRule, deadRule, lines, 1);
    if (first.found && first.seconds <= kCapSeconds)
    {
        return first;
    }
    NgNodes tiered = nodes;
    tiered.tiers   = static_cast<std::uint8_t>(kMaxRoadDungeons + 1);
    auto second    = planPass(tiered, startZone, at, goal, split, oldtonRule, deadRule, lines, 2);
    second.dungeonPass = true;
    return second;
}

auto joined(const std::vector<std::string>& tags) -> std::string
{
    std::string out;
    for (const auto& t : tags)
    {
        out += (out.empty() ? "" : " ") + t;
    }
    return out;
}

// S415 R34: reachFrom's shape (zone-level BFS from `start`, first arrival wins, no goal), with or without R34's rules
// (deadLine, oldtonSealed). Hops to `goal`, -1 unreached. skipTo: lines into that zone are left out (a scenario knob).
auto reachHops(const std::uint16_t start, const std::uint16_t goal, const bool rules, const std::uint16_t skipTo = 0) -> int
{
    std::vector<int>           hops(kZones, -1);
    std::vector<std::uint16_t> queue{ start };
    hops[start] = 0;
    for (std::size_t i = 0; i < queue.size(); ++i)
    {
        const auto at = queue[i];
        for (const auto& line : kLines)
        {
            if (line.from != at || hops[line.to] >= 0 || line.to == skipTo)
            {
                continue;
            }
            if (rules && (deadLine(line.from, line.tag) || oldtonSealed(start, at, line.to)))
            {
                continue;
            }
            hops[line.to] = hops[at] + 1;
            queue.push_back(line.to);
        }
    }
    return hops[goal];
}

// S415 R34: footReach's toward shape (recruitFootHops / recruitRoadBlocked / camp reach): a BFS from the CAMP outward,
// each line crossed from -> to standing for a walker going to -> from. Hops for a walker standing in `at`, -1 unreached.
auto towardHops(const std::uint16_t camp, const std::uint16_t at, const bool rules) -> int
{
    std::vector<int>           hops(kZones, -1);
    std::vector<std::uint16_t> queue{ camp };
    hops[camp] = 0;
    for (std::size_t i = 0; i < queue.size(); ++i)
    {
        const auto here = queue[i];
        for (const auto& line : kLines)
        {
            if (line.from != here || hops[line.to] >= 0)
            {
                continue;
            }
            if (rules && (deadBack(line.from, line.to) || oldtonSealed(camp, here, line.to)))
            {
                continue;
            }
            hops[line.to] = hops[here] + 1;
            queue.push_back(line.to);
        }
    }
    return hops[at];
}

// S415 R34c: reachFrom's state BFS (zone x counted dungeons passed through, at most kMaxRoadDungeons; dead lines and the
// Oldton seal) over `lines`. Hops to `goal`, -1 unreached. count false: no dungeon count.
auto reachCountHops(const std::vector<Line>& lines, const std::uint16_t start, const std::uint16_t goal, const bool count) -> int
{
    struct S
    {
        std::uint16_t zone;
        int           hops;
        int           used;
    };
    std::vector<int>  hops(kZones, -1);
    std::vector<char> seen(static_cast<std::size_t>(kZones) * (kMaxRoadDungeons + 1), 0);
    std::vector<S>    queue{ { start, 0, 0 } };
    hops[start] = 0;
    seen[start] = 1;
    for (std::size_t i = 0; i < queue.size(); ++i)
    {
        const auto node = queue[i];
        if (node.hops >= 16)
        {
            continue;
        }
        const bool here = count && node.zone != start && dungeonZone(node.zone);
        for (const auto& line : lines)
        {
            if (line.from != node.zone || deadLine(line.from, line.tag) || oldtonSealed(start, node.zone, line.to))
            {
                continue;
            }
            const int used = node.used + (here && !dungeonFreeStep(node.zone, line.to) ? 1 : 0);
            if (used > kMaxRoadDungeons)
            {
                continue;
            }
            const auto state = static_cast<std::size_t>(used) * kZones + line.to;
            if (seen[state] != 0)
            {
                continue;
            }
            seen[state] = 1;
            if (hops[line.to] < 0)
            {
                hops[line.to] = node.hops + 1;
            }
            queue.push_back({ line.to, node.hops + 1, used });
        }
    }
    return hops[goal];
}

// S415 R34c: footReach toward a camp (recruitFootHops: camp reach, recruit bands): Dijkstra from the camp over the lines
// taken backwards (this file's graph holds one direction): a line A -> B is the walker's way from A into B, so expanding
// B pays B if it is a counted dungeon (not the camp's zone, nor one it lies behind) by moving A up a tier, at most
// kMaxRoadDungeons. ep[B] is where the walker leaves B (the next line's origin). Seconds for a walker in `at`, or -1.
auto towardSeconds(const std::vector<Line>& lines, const std::uint16_t camp, const std::uint16_t at) -> float
{
    constexpr int     kT = kMaxRoadDungeons + 1;
    const std::size_t width = static_cast<std::size_t>(kZones) * kT;
    std::vector<float> dist(width, std::numeric_limits<float>::infinity());
    std::vector<P>     ep(width);
    std::vector<char>  done(width, 0);
    dist[camp] = 0.0f;
    for (;;)
    {
        int best = -1;
        for (std::size_t i = 0; i < width; ++i)
        {
            if (done[i] == 0 && dist[i] < std::numeric_limits<float>::infinity() && (best < 0 || dist[i] < dist[static_cast<std::size_t>(best)]))
            {
                best = static_cast<int>(i);
            }
        }
        if (best < 0)
        {
            break;
        }
        const auto u       = static_cast<std::size_t>(best);
        done[u]            = 1;
        const auto zone    = static_cast<std::uint16_t>(u % kZones);
        const int  tier    = static_cast<int>(u / kZones);
        const bool counted = dungeonZone(zone) && !dungeonFree(zone, camp);
        for (const auto& line : lines)
        {
            if (line.to != zone || deadLine(line.from, line.tag) || oldtonSealed(camp, zone, line.from))
            {
                continue;
            }
            const int t = tier + (counted ? 1 : 0);
            if (t >= kT)
            {
                continue;
            }
            const auto  v    = static_cast<std::size_t>(t) * kZones + line.from;
            const float next = dist[u] + (u == camp ? 10.0f : walk(line.land, ep[u]));
            if (done[v] == 0 && next < dist[v])
            {
                dist[v] = next;
                ep[v]   = line.origin;
            }
        }
    }
    float best = std::numeric_limits<float>::infinity();
    for (int t = 0; t < kT; ++t)
    {
        best = std::min(best, dist[static_cast<std::size_t>(t) * kZones + at]);
    }
    return best < std::numeric_limits<float>::infinity() ? best : -1.0f;
}

} // namespace

int main()
{
    // ---- the layout ----
    const NgNodes one{ kZones, false };
    check(one.width() == kZones + 1 && one.base() == kZones && one.terrace(false) == kZones, "one layer: the terrace node is MAX_ZONEID");
    check(one.zone(one.terrace(false)) == kNG && one.isTerrace(kZones) && !one.isTerrace(kNG), "the terrace node is North Gustaberg's");
    check(!one.layer1(kZones) && !one.layer1(kNG) && one.zone(42) == 42, "one layer: nothing is on layer 1");
    check(one.terrace(true) == kZones, "one layer: no layer-1 terrace node");
    const NgNodes two{ kZones, true };
    check(two.width() == 2 * kZones + 2 && two.terrace(false) == 2 * kZones && two.terrace(true) == 2 * kZones + 1, "two layers: two terrace nodes after both layers");
    check(two.layer1(kZones + 5) && two.zone(kZones + 5) == 5 && !two.layer1(5), "two layers: layer 1 is zone + MAX_ZONEID");
    check(!two.layer1(two.terrace(false)) && two.layer1(two.terrace(true)), "two layers: each terrace node keeps its layer");
    check(two.zone(two.terrace(true)) == kNG, "the layer-1 terrace node is North Gustaberg's");
    check(two.nodeOf(kNG, true, 40.0f) == two.terrace(true), "a warp landing on the terrace (outpost, y 40) is the layer-1 terrace node");
    check(two.nodeOf(kNG, true, -2.5f) == kNG + kZones, "a layer-1 lowland landing is NG + MAX_ZONEID");
    check(two.nodeOf(kKonschtat, false, 35.5f) == kKonschtat, "y only splits North Gustaberg");

    // ---- landings (zone.yaml) ----
    for (const auto& line : kLines)
    {
        if (line.to != kNG)
        {
            continue;
        }
        const bool terrace = one.nodeOf(kNG, false, line.land.y) == one.terrace(false);
        const bool want    = line.tag == "z2z6" || line.tag == "z300";
        check(terrace == want, "landing " + line.tag + (want ? " is on the terrace" : " is off the terrace"));
    }
    // lines out of each node
    check(one.lineTarget(kNG, "z2y6", kKonschtat, -75.0f) == std::nullopt, "the lowland node has no Konschtat line");
    check(one.lineTarget(kNG, "z2y4", kSG, 35.5f) == std::nullopt, "nor SG's west line");
    check(one.lineTarget(one.terrace(false), "z2y6", kKonschtat, -75.0f) == std::optional<std::uint16_t>(kKonschtat), "the terrace has the Konschtat line");
    check(one.lineTarget(one.terrace(false), "z2y0", kPortBastok, 5.0f) == std::nullopt, "R29 (8): the terrace has no Port Bastok line");
    check(one.lineTarget(one.terrace(false), "z2y2", kSG, -5.0f) == std::nullopt, "R29 (8): nor SG's lowland line");
    check(one.lineTarget(kSG, "z2z6", kNG, 35.531f) == std::optional<std::uint16_t>(one.terrace(false)), "SG's west line lands on the terrace node");
    check(one.lineTarget(kSG, "z2z4", kNG, -4.409f) == std::optional<std::uint16_t>(kNG), "SG's lowland line lands on the lowland node");
    check(two.lineTarget(two.terrace(true), "z2y6", kKonschtat, -75.0f) == std::optional<std::uint16_t>(kKonschtat + kZones), "layer 1 stays layer 1");

    // ---- routes (finding 1 / 8) ----
    const auto pb = plan(one, kPortBastok, { 140.0f, 5.0f, 0.0f }, kKonschtat);
    check(pb.found && joined(pb.tags) == "z6k0 z2y2 z2z6 z2y6", "Port Bastok -> Konschtat: NG lowland, SG, SG's west line, terrace, z2y6 (" + joined(pb.tags) + ")");
    const auto bm = plan(one, kMarkets, { -300.0f, -10.0f, -100.0f }, kKonschtat);
    check(bm.found && joined(bm.tags) == "zmsg z2z6 z2y6", "Bastok Markets -> Konschtat: by SG's west line (" + joined(bm.tags) + ")");
    const auto low = plan(one, kNG, { -537.5f, 3.3f, 577.5f }, kKonschtat);
    check(low.found && joined(low.tags) == "z2y2 z2z6 z2y6", "NG lowland stuck spot -> Konschtat: lowland -> z2y2 -> SG -> z2z6 -> terrace -> z2y6 (" + joined(low.tags) + ")");
    const auto sgLow = plan(one, kSG, { 0.8f, -5.0f, 76.8f }, kKonschtat);
    check(sgLow.found && sgLow.tags.size() == 2 && sgLow.tags.front() == "z2z6", "SG lowland -> Konschtat: SG's west line, not z2z4 (" + joined(sgLow.tags) + ")");
    const auto dangruf = plan(one, kDangruf, { 0.0f, -3.0f, 600.0f }, kKonschtat);
    check(dangruf.found && joined(dangruf.tags) == "z5b2 z2y2 z2z6 z2y6", "Dangruf (plateau arrival) -> Konschtat: round by SG (" + joined(dangruf.tags) + ")");
    const auto back = plan(one, kKonschtat, { 100.0f, -77.0f, -600.0f }, kPortBastok);
    check(back.found && joined(back.tags) == "z300 z2y4 z2z4 z2y0", "R29 (8): Konschtat -> Port Bastok: terrace, SG, NG lowland, z2y0 (" + joined(back.tags) + ")");
    const auto outpost = plan(one, kNG, { -584.0f, 40.0f, 51.0f }, kPortBastok);
    check(outpost.found && outpost.tags.front() == "z2y4", "R29 (8): the NG outpost (terrace) -> Port Bastok leaves by SG's west line, not z2y0 (" + joined(outpost.tags) + ")");
    const auto terraceUp = plan(one, kNG, { -500.0f, 40.0f, 500.0f }, kKonschtat);
    check(terraceUp.found && joined(terraceUp.tags) == "z2y6", "the terrace -> Konschtat: z2y6 at once");
    const auto two1 = plan(two, kPortBastok, { 140.0f, 5.0f, 0.0f }, kKonschtat);
    check(two1.found && joined(two1.tags) == "z6k0 z2y2 z2z6 z2y6", "two layers: the same Port Bastok -> Konschtat plan");

    // ---- R28's single node (the bug the split fixes) ----
    const auto r28 = plan(one, kPortBastok, { 140.0f, 5.0f, 0.0f }, kKonschtat, false);
    check(!r28.found, "R28 (one NG node + blanket skip): Port Bastok -> Konschtat had no route");
    const auto r28bm = plan(one, kMarkets, { -300.0f, -10.0f, -100.0f }, kKonschtat, false);
    check(!r28bm.found, "R28: Bastok Markets -> Konschtat: NG settled from its cheaper lowland arrival (z2z4), no route (finding 1)");

    // ---- R30 (1): the level a bot entered North Gustaberg on, not its y mid-zone ----
    // Landings recorded at zone-in (ngEntryTerrace): y picks the level, as nodeOf does for the planner.
    for (const auto& line : kLines)
    {
        if (line.to == kNG)
        {
            const auto level = ngEntryTerrace(kNG, line.land.y, false);
            check(level.has_value() && *level == (line.tag == "z2z6" || line.tag == "z300"), "R30: zone-in by " + line.tag + " records its landing level");
        }
    }
    check(!ngEntryTerrace(kNG, 40.0f, true).has_value(), "R30: a login in North Gustaberg records no entry (judged by position)");
    check(!ngEntryTerrace(kSG, 35.5f, false).has_value(), "R30: another zone records nothing");
    check(ngEntryTerrace(kNG, 40.0f, false) == std::optional<bool>(true), "R30: a warp landing at the NG guide / outpost (y 40) records the terrace");
    // The audit's scenario: from Dangruf (z5b2, plateau, y 93.1) toward z2y2; the walk stalls on the slope at y ~45.
    const P    slope{ -600.0f, 45.0f, 330.0f };
    const auto entered = ngEntryTerrace(kNG, 93.097f, false);
    check(entered == std::optional<bool>(false), "R30: the Dangruf landing is the lowland / plateau node");
    const float standY = ngStandY(kNG, entered, slope.x, slope.y, slope.z);
    check(one.nodeOf(kNG, false, standY) == kNG, "R30: on the slope (y 45) the bot is still on the lowland / plateau node it entered on");
    check(one.nodeOf(kNG, false, slope.y) == one.terrace(false), "R29 (the bug): the slope's y alone read as terrace");
    check(!ngLineOffStand(kNG, "z2y2", standY) && !ngLineOffStand(kNG, "z2y0", standY) && !ngLineOffStand(kNG, "z2ya", standY),
          "R30: the next-line pick on the slope keeps the lowland lines (z2y2, z2y0, z2ya)");
    check(ngLineOffStand(kNG, "z2y4", standY) && ngLineOffStand(kNG, "z2y6", standY), "R30: ... and not the terrace lines (cliffs away)");
    check(ngLineOffStand(kNG, "z2y2", slope.y), "R29 (the bug): by y the slope dropped z2y2");
    const auto stuck = plan(one, kNG, { slope.x, standY, slope.z }, kSG);
    check(stuck.found && joined(stuck.tags) == "z2y2", "R30: the stuck replan on the slope plans z2y2 from the lowland node (" + joined(stuck.tags) + ")");
    const auto stuckOld = plan(one, kNG, slope, kSG);
    check(stuckOld.found && joined(stuckOld.tags) == "z2y4", "R29 (the bug): from the slope's y it planned z2y4 (" + joined(stuckOld.tags) + ")");
    check(ngStandY(kNG, std::optional<bool>(true), -440.8f, 35.5f, -272.9f) == kNgTerraceY, "R30: entered on the terrace (z2z6): terrace");
    check(ngStandY(kNG, std::optional<bool>(true), -537.5f, 3.3f, 577.5f) == kNgTerraceY, "R30: the entry wins over the position (the level is kept, cliffs between)");
    check(ngStandY(kSG, std::nullopt, 1.0f, 33.0f, 2.0f) == 33.0f, "R30: outside North Gustaberg: its own y");
    // No entry (login): y band AND the terrace's x/z envelope.
    check(ngTerraceAt(-581.84f, 40.0f, 53.14f) && ngTerraceAt(-584.687f, 39.107f, 54.281f), "R30: the NG guide and outpost stand on the terrace");
    check(ngTerraceAt(-440.792f, 35.531f, -272.901f) && ngTerraceAt(-518.867f, 35.538f, 588.640f), "R30: both terrace landings are in the envelope");
    check(ngTerraceAt(-440.639f, 33.094f, -276.308f) && ngTerraceAt(-518.828f, 33.034f, 592.074f), "R30: both terrace line origins too");
    check(ngTerraceAt(-450.0f, 40.0f, 300.0f), "R30: the middle of the terrace (w_406)");
    check(!ngTerraceAt(-150.0f, 45.0f, 400.0f), "R30: a slope point at y 45 east of the terrace is not terrace");
    check(!ngTerraceAt(-450.0f, 40.0f, 700.0f) && !ngTerraceAt(-450.0f, 40.0f, -350.0f), "R30: nor north / south of it");
    check(!ngTerraceAt(-537.5f, 3.3f, 577.5f) && !ngTerraceAt(-445.9f, 97.1f, 440.5f), "R30: the lowland stuck spot and the plateau rim are not");
    check(ngStandY(kNG, std::nullopt, -150.0f, 45.0f, 400.0f) == kNgLowlandY, "R30: a login on an eastern slope: lowland");
    check(ngStandY(kNG, std::nullopt, -581.84f, 40.0f, 53.14f) == kNgTerraceY, "R30: a login at the guide: terrace");

    // ---- R30 (2): a next-best line into North Gustaberg lands on the failed line's level ----
    {
        const auto landY = [](const std::string& tag) -> float
        {
            for (const auto& line : kLines)
            {
                if (line.tag == tag)
                {
                    return line.land.y;
                }
            }
            return 0.0f;
        };
        check(!ngSameLanding(kNG, landY("z2z6"), landY("z2z4")), "R30: z2z6 (terrace) stalled: z2z4 (lowland) is no alternative (the next hop z2y6 is on the terrace)");
        check(!ngSameLanding(kNG, landY("z2z4"), landY("z2z6")), "R30: and the other way round");
        check(ngSameLanding(kNG, landY("z300"), landY("z2z6")), "R30: two terrace landings match");
        check(ngSameLanding(kNG, landY("z2z4"), landY("z6k0")) && ngSameLanding(kNG, landY("z2z4"), landY("z5b2")), "R30: lowland / plateau landings match");
        check(ngSameLanding(kSG, landY("z2y4"), landY("z2y2")), "R30: into another zone: any line (South Gustaberg is one node)");
        // The scenario: SG's lines to NG once z2z6 is blocked; the pick's filter leaves none, so the walk replans.
        int offered = 0;
        for (const auto& line : kLines)
        {
            if (line.from == kSG && line.to == kNG && line.tag != "z2z6" && ngSameLanding(kNG, landY("z2z6"), line.land.y))
            {
                ++offered;
            }
        }
        check(offered == 0, "R30: Port Bastok -> Konschtat, z2z6 stalled in SG: no same-level alternative (replan)");
    }

    // ---- R30 (6): a guide / crystal on the other level ----
    check(ngStandOffLevel(kNG, -581.84f, 40.0f, 53.14f, false), "R30: the NG guide (terrace) is not offered from the lowland node");
    check(!ngStandOffLevel(kNG, -581.84f, 40.0f, 53.14f, true), "R30: it is from the terrace node");
    check(!ngStandOffLevel(kNG, 312.0f, -10.9f, 28.5f, false) && ngStandOffLevel(kNG, 312.0f, -10.9f, 28.5f, true), "R30: a lowland stand: the lowland node only");
    check(!ngStandOffLevel(kSG, -581.84f, 40.0f, 53.14f, false), "R30: other zones: no level test");

    // ---- R30 (7): recruit banding per candidate node (a Konschtat camp) ----
    {
        const auto lowHops     = static_cast<int>(plan(one, kNG, { 0.0f, ngStandY(kNG, std::optional<bool>(false), 0.0f, -4.4f, -75.4f), -75.4f }, kKonschtat).tags.size());
        const auto terraceHops = static_cast<int>(plan(one, kNG, { -440.8f, ngStandY(kNG, std::optional<bool>(true), -440.8f, 35.5f, -272.9f), -272.9f }, kKonschtat).tags.size());
        check(lowHops == 3 && terraceHops == 1, "R30: to Konschtat, an NG lowland candidate is 3 hops, a terrace one 1");
        const auto bands = bots::recruitBands({ bots::RecruitZone{ kNG, terraceHops }, bots::RecruitZone{ kSG, 2 }, bots::RecruitZone{ kNG, lowHops } });
        check(bands.size() == 3 && bands[0].hops == 1 && bands[0].zones == std::vector<std::uint16_t>{ kNG } && bands[1].zones == std::vector<std::uint16_t>{ kSG } &&
                  bands[2].hops == 3 && bands[2].zones == std::vector<std::uint16_t>{ kNG },
              "R30: North Gustaberg sits in band 1 (terrace candidates) and band 3 (lowland ones), South Gustaberg between");
    }
    // ---- R31: North Gustaberg's Oldton lines are a road only to Oldton ----
    {
        const P pbAt{ 140.0f, 5.0f, 0.0f };
        const auto oldSel = plan(one, kPortBastok, pbAt, kSelbina, true, false, false, kLines, false);
        check(oldSel.found && oldSel.tags.size() > 1 && oldSel.tags[1] == "z2yc",
              "R31 (the bug): R30's planner sends Port Bastok -> Selbina through Oldton (" + joined(oldSel.tags) + ")");
        const auto sel = plan(one, kPortBastok, pbAt, kSelbina, true, true, false);
        check(sel.found && joined(sel.tags) == "z6k0 z2y2 z2z6 z2y6 z304 z2v4", "R31: Port Bastok -> Selbina: lowland, SG, z2z6, terrace, Konschtat, Valkurm (" + joined(sel.tags) + ")");
        const auto val = plan(one, kPortBastok, pbAt, kValkurm, true, true, false);
        check(val.found && joined(val.tags) == "z6k0 z2y2 z2z6 z2y6 z304", "R31: Port Bastok -> Valkurm by SG's west line (" + joined(val.tags) + ")");
        const auto kon = plan(one, kPortBastok, pbAt, kKonschtat);
        check(kon.found && joined(kon.tags) == "z6k0 z2y2 z2z6 z2y6", "R31: Port Bastok -> Konschtat unchanged (" + joined(kon.tags) + ")");
        const auto konOld = plan(one, kPortBastok, pbAt, kKonschtat, true, false, true, kLines, false);
        check(konOld.found && joined(konOld.tags) == "z6k0 z2yc z0b4 z5g0", "R31 (the bug): R30's Port Bastok -> Konschtat crossed Oldton too (" + joined(konOld.tags) + ")");
        const auto ngSel = plan(one, kNG, { 457.0f, ngStandY(kNG, std::optional<bool>(false), 457.0f, -22.3f, 734.5f), 734.5f }, kSelbina, true, true, false);
        check(ngSel.found && ngSel.tags.front() == "z2y2", "R31: from the live stuck spot under z2ye (NG lowland) -> Selbina leaves by z2y2 (" + joined(ngSel.tags) + ")");
        const auto gus = plan(one, kPortBastok, pbAt, kGusgen);
        check(gus.found && joined(gus.tags) == "z6k0 z2y2 z2z6 z2y6 z306", "R31: Port Bastok -> Gusgen Mines: not through Oldton either (" + joined(gus.tags) + ")");
        const auto old = plan(one, kPortBastok, pbAt, kOldton);
        check(old.found && joined(old.tags) == "z6k0 z2yc", "R31: Port Bastok -> Oldton (the goal) still takes z2yc (" + joined(old.tags) + ")");
        const auto oldR30 = plan(one, kPortBastok, pbAt, kOldton, true, false);
        check(joined(oldR30.tags) == joined(old.tags), "R31: ... the same as R30's");
        const auto out = plan(one, kOldton, { -300.0f, 0.0f, -200.0f }, kPortBastok);
        check(out.found && joined(out.tags) == joined(plan(one, kOldton, { -300.0f, 0.0f, -200.0f }, kPortBastok, true, false).tags),
              "R31: a walk starting in Oldton leaves it as before (" + joined(out.tags) + ")");
        const auto selBack = plan(one, kSelbina, { 17.0f, -16.8f, 99.8f }, kPortBastok);
        check(selBack.found && joined(selBack.tags) == "z6w0 z2v0 z300 z2y4 z2z4 z2y0", "R31: Selbina -> Port Bastok (" + joined(selBack.tags) + ")");
        const auto selOld = plan(one, kSelbina, { 17.0f, -16.8f, 99.8f }, kPortBastok, true, false, true, kLines, false);
        check(selOld.found && joined(selOld.tags) == "z6w0 z2v0 z306 z5g2 z0b2 z2y0", "R31 (the bug): R30's Selbina -> Port Bastok crossed Oldton (" + joined(selOld.tags) + ")");
        const auto gusOld = plan(one, kGusgen, { 46.0f, -69.7f, -340.0f }, kPortBastok);
        check(gusOld.found && gusOld.tags.front() == "z5g0", "R31: Gusgen Mines -> Port Bastok goes up to Konschtat, not through Oldton (" + joined(gusOld.tags) + ")");
        check(oldtonThrough(kOldton, kSelbina) && oldtonThrough(kOldton, kKonschtat) && !oldtonThrough(kOldton, kOldton) && !oldtonThrough(kSG, kSelbina) &&
                  !oldtonThrough(kGusgen, kSelbina) && !oldtonThrough(kOldton, 12) && !oldtonThrough(kOldton, 13) &&
                  !oldtonThrough(kOldton, kSelbina, 12) && !oldtonThrough(kOldton, kSelbina, 13),
              "R31: a road only to Oldton itself and what lies behind it (Newton Movalpolos, Mine Shaft #2716)");
    }
    // ---- R34: Konschtat z304 -> Valkurm is not a walk edge (the way back, Valkurm z2v0, is) ----
    {
        check(kKonschtatHighlands == kKonschtat && kValkurmDunes == kValkurm, "R34: the table's zone ids are the graph's");
        check(deadLine(kKonschtat, "z304") && deadLine(kKonschtat, "zzzz", 875574138u) && deadLine(kKonschtat, "z304", 1u),
              "R34: Konschtat's z304 is dead, by tag or by the server's line id 875574138");
        check(!deadLine(kValkurm, "z2v0") && !deadLine(kKonschtat, "z300") && !deadLine(kKonschtat, "z306") && !deadLine(kKonschtat, "z302") &&
                  !deadLine(kValkurm, "z304") && !deadLine(kKonschtat, "zzzz", 0u),
              "R34: only that direction: Valkurm z2v0 -> Konschtat and Konschtat's other lines stay");
        int konToVal = 0;
        for (const auto& line : kLines)
        {
            konToVal += line.from == kKonschtat && line.to == kValkurm ? 1 : 0;
        }
        check(konToVal == 1, "R34: z304 is Konschtat's only Valkurm line (onlyLine, so a camp search drops the pair backwards)");
        check(deadBack(kValkurm, kKonschtat) && !deadBack(kKonschtat, kValkurm) && !deadBack(kKonschtat, kNG),
              "R34: deadBack: a search from the goal crossing Valkurm -> Konschtat stands for the dead Konschtat -> Valkurm walk");

        const P    pbAt{ 140.0f, 5.0f, 0.0f };
        const auto selR31 = plan(one, kPortBastok, pbAt, kSelbina, true, true, false);
        check(selR31.found && selR31.tags.size() == 6 && selR31.tags[4] == "z304", "R34 (the bug): R31's Port Bastok -> Selbina walks z304 (" + joined(selR31.tags) + ")");
        // On this graph Konschtat is the only way to Valkurm: no foot route, the walk's plan is "no line" / over the cap.
        check(!plan(one, kPortBastok, pbAt, kSelbina).found, "R34: Port Bastok -> Selbina: no foot route over these lines");
        check(!plan(one, kPortBastok, pbAt, kValkurm).found, "R34: Port Bastok -> Valkurm: none");
        check(!plan(one, kKonschtat, { 101.5f, -75.5f, -607.5f }, kValkurm).found, "R34: from the z2y6 landing in Konschtat -> Valkurm: none");
        check(!plan(two, kPortBastok, pbAt, kSelbina).found, "R34: two layers: the same");
        const auto kon = plan(one, kPortBastok, pbAt, kKonschtat);
        check(kon.found && joined(kon.tags) == "z6k0 z2y2 z2z6 z2y6", "R34: Port Bastok -> Konschtat unchanged (" + joined(kon.tags) + ")");
        const auto gus = plan(one, kPortBastok, pbAt, kGusgen);
        check(gus.found && joined(gus.tags) == "z6k0 z2y2 z2z6 z2y6 z306", "R34: Port Bastok -> Gusgen unchanged (" + joined(gus.tags) + ")");
        const auto back = plan(one, kSelbina, { 17.0f, -16.8f, 99.8f }, kPortBastok);
        check(back.found && joined(back.tags) == "z6w0 z2v0 z300 z2y4 z2z4 z2y0", "R34: Selbina -> Port Bastok (the working direction) unchanged (" + joined(back.tags) + ")");
        const auto valKon = plan(one, kValkurm, { 919.0f, -2.1f, -436.8f }, kKonschtat);
        check(valKon.found && joined(valKon.tags) == "z2v0", "R34: Valkurm -> Konschtat still walks z2v0");

        // The real graph has a long road round (server-ref zone.yaml, every line below a present-day line): Port Bastok ->
        // Bastok Markets -> Bastok Mines -> Zeruhn Mines -> Korroloka Tunnel -> Western Altepa -> Kuftal Tunnel -> Cape
        // Teriggan -> Gustav Tunnel -> Valkurm (z5w2). Priced straight (5 yalms/s + 10 s a line) it is ~21 min, under the
        // 30 min hop cap: that is what the planner offers now when no warp / ride is cheaper (three dungeons on the way).
        std::vector<Line>       world = kLines;
        world.insert(world.end(), {
            { kPortBastok, "z6k2", kMarkets, { -193.452f, 0.969f, -84.046f }, { -233.879f, -2.224f, 86.783f } },
            { kMarkets, "z6j0", kBastokMines, { -202.243f, 0.332f, -197.784f }, { -104.018f, 9.359f, 81.411f } },
            { kBastokMines, "z6i4", kZeruhn, { -196.032f, -10.599f, -21.883f }, { 20.510f, -1.583f, 4.019f } },
            { kZeruhn, "z4s2", kKorroloka, { -273.927f, 12.872f, -20.256f }, { 459.967f, -41.728f, 160.627f } },
            { kKorroloka, "z4t4", kWestAltepa, { -523.020f, -33.357f, 340.048f }, { 676.280f, 12.742f, -99.425f } },
            { kWestAltepa, "z3h8", kKuftal, { -19.832f, 12.931f, 443.826f }, { -20.008f, -22.161f, -242.030f } },
            { kKuftal, "z4u2", kTeriggan, { 20.418f, -23.369f, 280.014f }, { -219.149f, -1.742f, -324.096f } },
            { kTeriggan, "z356", kGustav, { 260.023f, 4.918f, 440.024f }, { -260.013f, -21.802f, -276.352f } },
            { kGustav, "z5w2", kValkurm, { 276.725f, -52.898f, 99.985f }, { -772.018f, -9.873f, 19.101f } },
        });
        const auto longSel = plan(one, kPortBastok, pbAt, kSelbina, true, true, true, world, false);
        check(longSel.found && joined(longSel.tags) == "z6k2 z6j0 z6i4 z4s2 z4t4 z3h8 z4u2 z356 z5w2 z2v4" && longSel.seconds > 20.0f * 60.0f &&
                  longSel.seconds < 30.0f * 60.0f,
              "R34: with the real road round, Port Bastok -> Selbina is 10 lines by the desert, " + std::to_string(static_cast<int>(longSel.seconds / 60.0f)) +
                  " min (" + joined(longSel.tags) + ")");
        const auto shortSel = plan(one, kPortBastok, pbAt, kSelbina, true, true, false, world, false);
        check(shortSel.found && shortSel.tags[4] == "z304" && shortSel.seconds < longSel.seconds, "R34: ... the R31 plan (z304) was the cheaper one");

        // ---- R34c: the dungeon count (R34b's toll is gone): at most 2 counted dungeons, a no-dungeon road first ----
        // The real lines round both ways: the desert (above) and the Jeuno ring (Konschtat z302 Pashhow z312 Rolanberry
        // z322 Batallia z2x0 Jugner z2w0 La Theine z2u4 Valkurm, all outdoors); Valkurm z2v6 Gustav z5w0 Cape Teriggan
        // z350 Kuftal z4u0 Western Altepa z3h4 Rabao; Lower Jeuno z6t2 Upper Jeuno z6s0 Batallia.
        constexpr std::uint16_t kUpperJeuno = 244, kLowerJeuno = 245, kRabao = 247;
        world.insert(world.end(), {
            { kKonschtat, "z302", kPashhow, { 520.100f, 26.451f, 752.858f }, { -543.423f, 22.197f, -647.550f } },
            { kPashhow, "z312", kRolanberry, { 551.257f, 20.719f, 697.035f }, { -117.506f, -3.282f, -920.604f } },
            { kRolanberry, "z322", kBatallia, { -38.664f, 14.566f, 640.092f }, { 479.744f, 3.338f, -359.840f } },
            { kBatallia, "z2x0", kJugner, { -444.042f, -16.166f, -240.077f }, { 584.034f, -8.476f, 558.296f } },
            { kJugner, "z2w0", kLaTheine, { -599.998f, -16.683f, -440.077f }, { 795.118f, 28.221f, -39.978f } },
            { kLaTheine, "z2u4", kValkurm, { 160.169f, 24.326f, -764.007f }, { 760.069f, -9.949f, 409.269f } },
            { kValkurm, "z2v6", kGustav, { -767.866f, -11.956f, 18.376f }, { 280.502f, -51.820f, 100.019f } },
            { kGustav, "z5w0", kTeriggan, { -260.017f, -23.161f, -280.011f }, { 260.398f, 5.823f, 435.661f } },
            { kTeriggan, "z350", kKuftal, { -218.710f, -3.046f, -328.023f }, { 20.370f, -21.104f, 275.782f } },
            { kKuftal, "z4u0", kWestAltepa, { -20.034f, -23.995f, -245.611f }, { -19.901f, 13.607f, 440.058f } },
            { kWestAltepa, "z3h4", kRabao, { 420.284f, 4.911f, 363.912f }, { -20.052f, 6.074f, -122.408f } },
            { kLowerJeuno, "z6t2", kUpperJeuno, { 0.177f, -6.280f, 59.589f }, { 7.042f, -0.642f, -53.100f } },
            { kUpperJeuno, "z6s0", kBatallia, { -106.095f, -4.637f, 189.999f }, { 486.298f, 4.169f, -159.953f } },
        });
        // The Bastok Markets <-> South Gustaberg pair above has made-up positions (only the R29 plan shape needed it); a
        // price here wants real ones, so it is left out (Port Bastok z6k2 still reaches Markets for the desert road).
        std::erase_if(world, [](const Line& line) { return line.tag == "zmsg" || line.tag == "zsgm"; });
        const auto mins = [](const Result& r) { return std::to_string(static_cast<int>(r.seconds / 60.0f + 0.5f)) + " min"; };
        const auto desc = [&](const Result& r) { return joined(r.tags) + ", " + mins(r) + ", " + std::to_string(r.dungeons) + " dungeon(s)" + (r.dungeonPass ? ", dungeon pass" : ""); };
        const P    lowerJeunoAt{ 0.0f, 0.0f, 0.0f };

        check(!dungeonFree(kZeruhn, kSelbina) && dungeonFree(kGustav, kGustav) && dungeonFree(kOldton, 12) && dungeonFree(kOldton, 13) && dungeonFree(12, 13) &&
                  !dungeonFree(12, kOldton) && !dungeonFree(kOldton, kSelbina) && dungeonFreeStep(kOldton, 12) && dungeonFreeStep(12, 13) && !dungeonFreeStep(kOldton, kNG) &&
                  !dungeonFreeStep(kGustav, kTeriggan),
              "R34c: dungeonFree / dungeonFreeStep: the goal and what it lies behind (Oldton for Newton / Mine Shaft, Newton for Mine Shaft)");
        check(kMaxRoadDungeons == 2, "R34c: at most 2 counted dungeons on a road");
        {
            NgNodes t = one;
            t.tiers   = 3;
            const auto n0 = t.nodeOf(kKuftal, false, 0.0f);
            const auto n1 = t.lineTarget(n0, "x", kGustav, 0.0f, true);
            const auto n2 = n1 ? t.lineTarget(*n1, "x", kTeriggan, 0.0f, true) : std::nullopt;
            const auto n3 = n2 ? t.lineTarget(*n2, "x", kKuftal, 0.0f, true) : std::nullopt;
            check(t.width() == 3 * one.width() && n1 && t.tier(*n1) == 1 && t.zone(*n1) == kGustav && n2 && t.tier(*n2) == 2 && !n3 &&
                      t.lineTarget(*n2, "x", kSG, 0.0f, false).has_value() && t.zone(t.terrace(false, 2)) == kNG && t.isTerrace(t.terrace(false, 2)),
                  "R34c: NgNodes tiers: a counted line goes up a tier, none past the third; zone / terrace per tier");
        }
        const auto pbSel = plan(one, kPortBastok, pbAt, kSelbina, true, true, true, world);
        check(pbSel.found && pbSel.dungeonPass && pbSel.seconds > kCapSeconds && pbSel.dungeons == 0 && pbSel.tags.size() > 4 && pbSel.tags[4] == "z302",
              "R34c: Port Bastok -> Selbina: the desert (4 dungeons) is not a road; the Jeuno ring is over the cap: Over, the instant move (" + desc(pbSel) + ")");
        const auto pbVal = plan(one, kPortBastok, pbAt, kValkurm, true, true, true, world);
        check(pbVal.found && pbVal.seconds > kCapSeconds && pbVal.dungeons == 0, "R34c: Port Bastok -> Valkurm: over the cap (" + desc(pbVal) + ")");
        const auto pbKon = plan(one, kPortBastok, pbAt, kKonschtat, true, true, true, world);
        check(pbKon.found && joined(pbKon.tags) == "z6k0 z2y2 z2z6 z2y6" && !pbKon.dungeonPass, "R34c: Port Bastok -> Konschtat unchanged (" + desc(pbKon) + ")");
        const auto konVal = plan(one, kKonschtat, { 101.5f, -75.5f, -607.5f }, kValkurm, true, true, true, world);
        check(konVal.found && !konVal.dungeonPass && joined(konVal.tags) == "z302 z312 z322 z2x0 z2w0 z2u4" && konVal.seconds <= kCapSeconds,
              "R34c: Konschtat (z2y6 landing) -> Valkurm: the Jeuno ring, first pass, under the cap (" + desc(konVal) + ")");
        const auto pbAlt = plan(one, kPortBastok, pbAt, kWestAltepa, true, true, true, world);
        check(pbAlt.found && pbAlt.dungeons == 2 && joined(pbAlt.tags) == "z6k2 z6j0 z6i4 z4s2 z4t4" && pbAlt.seconds <= kCapSeconds,
              "R34c: Port Bastok -> Western Altepa (Zeruhn + Korroloka): walkable (" + desc(pbAlt) + ")");
        const auto jeuRab = plan(one, kLowerJeuno, lowerJeunoAt, kRabao, true, true, true, world);
        check(jeuRab.found && jeuRab.dungeons == 2 && joined(jeuRab.tags) == "z6t2 z6s0 z2x0 z2w0 z2u4 z2v6 z5w0 z350 z4u0 z3h4" && jeuRab.seconds <= kCapSeconds,
              "R34c: Lower Jeuno -> Rabao (Gustav + Kuftal): walkable (" + desc(jeuRab) + ")");
        const auto valTer = plan(one, kValkurm, { 919.0f, -2.1f, -436.8f }, kTeriggan, true, true, true, world);
        check(valTer.found && joined(valTer.tags) == "z2v6 z5w0" && valTer.dungeons == 1 && valTer.seconds <= kCapSeconds,
              "R34c: Valkurm (z2v0 side) -> Cape Teriggan through Gustav: walkable (" + desc(valTer) + ")");
        const auto jeuTer = plan(one, kLowerJeuno, lowerJeunoAt, kTeriggan, true, true, true, world);
        check(jeuTer.found && jeuTer.dungeons == 1 && jeuTer.seconds <= kCapSeconds, "R34c: Lower Jeuno -> Cape Teriggan: walkable (" + desc(jeuTer) + ")");
        const auto valGus = plan(one, kValkurm, { 919.0f, -2.1f, -436.8f }, kGustav, true, true, true, world);
        check(valGus.found && valGus.dungeons == 0 && !valGus.dungeonPass, "R34c: a walk TO a dungeon (Gustav) counts none: first pass");
        const auto old = plan(one, kPortBastok, pbAt, kOldton, true, true, true, world);
        check(old.found && joined(old.tags) == "z6k0 z2yc" && old.dungeons == 0 && !old.dungeonPass, "R34c: Port Bastok -> Oldton unchanged (" + desc(old) + ")");
        const auto gusPb = plan(one, kPortBastok, pbAt, kGusgen, true, true, true, world);
        check(gusPb.found && joined(gusPb.tags) == "z6k0 z2y2 z2z6 z2y6 z306", "R34c: Port Bastok -> Gusgen (the goal is the dungeon) unchanged (" + joined(gusPb.tags) + ")");
        // The first pass wins when it fits the cap, even over a cheaper road with a dungeon: a made-up Palborough (143, a
        // dungeon) shortcut from Port Bastok to Konschtat.
        {
            auto w = world;
            w.push_back({ kPortBastok, "zfk1", 143, { 140.0f, 5.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } });
            w.push_back({ 143, "zfk2", kKonschtat, { 10.0f, 0.0f, 0.0f }, { 101.5f, -75.5f, -607.5f } });
            const auto cut  = plan(one, kPortBastok, pbAt, kKonschtat, true, true, true, w, false);
            const auto kept = plan(one, kPortBastok, pbAt, kKonschtat, true, true, true, w);
            check(joined(cut.tags) == "zfk1 zfk2" && joined(kept.tags) == "z6k0 z2y2 z2z6 z2y6" && !kept.dungeonPass,
                  "R34c: a dungeon-free road under the cap is kept over a cheaper dungeon road (" + desc(kept) + " vs " + desc(cut) + ")");
        }
        const auto selKon = plan(one, kSelbina, { 17.0f, -16.8f, 99.8f }, kKonschtat, true, true, true, world);
        check(selKon.found && !selKon.dungeonPass && selKon.tags.size() == 2 && selKon.tags[1] == "z2v0", "R34c: Selbina -> Konschtat: z2v0, first pass (" + desc(selKon) + ")");
        // z304 stays dead with the count rule.
        const auto konValPlain = plan(one, kKonschtat, { -160.0f, 64.0f, 880.0f }, kValkurm, true, true, true, world);
        check(konValPlain.found && konValPlain.tags.front() != "z304", "R34c: Konschtat by z304 -> Valkurm: z304 still dead (" + desc(konValPlain) + ")");
        // Newton behind Oldton (a made-up Oldton -> Newton line): Oldton does not count on a walk to Newton.
        const auto newton = plan(one, kPortBastok, pbAt, 12, true, true, true,
                                 [&]
                                 {
                                     auto w = world;
                                     w.push_back({ kOldton, "z0bg", 12, { -100.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } });
                                     return w;
                                 }());
        check(newton.found && joined(newton.tags) == "z6k0 z2yc z0bg" && newton.dungeons == 0, "R34c: Port Bastok -> Newton through Oldton: Oldton does not count (" + desc(newton) + ")");

        // Reach searches (reachFrom: zoneReach / partyRoutes; footReach toward a camp: camp reach, recruit bands).
        std::vector<Line> desertOnly;
        for (const auto& line : world)
        {
            if (line.tag != "z302")
            {
                desertOnly.push_back(line);
            }
        }
        check(reachCountHops(desertOnly, kPortBastok, kSelbina, false) == 10 && reachCountHops(desertOnly, kPortBastok, kSelbina, true) < 0,
              "R34c: reachFrom: with only the desert road, Port Bastok -> Selbina was 10 hops, now not reached (4 dungeons)");
        check(reachCountHops(world, kPortBastok, kSelbina, true) == 9, "R34c: reachFrom: by the Jeuno ring 9 hops (partyRoutes true; the plan is Over: the Over-pair cache)");
        check(reachCountHops(world, kPortBastok, kWestAltepa, true) == 5, "R34c: reachFrom: Port Bastok -> Western Altepa 5 hops (Zeruhn + Korroloka)");
        check(reachCountHops(world, kLowerJeuno, kRabao, true) == 10, "R34c: reachFrom: Lower Jeuno -> Rabao 10 hops (Gustav + Kuftal)");
        check(reachCountHops(world, kPortBastok, kOldton, true) == 2 && reachCountHops(world, kOldton, kPortBastok, true) == 2,
              "R34c: reachFrom: Oldton as before (in by z2yc, out to Port Bastok)");
        const float campSel = towardSeconds(world, kSelbina, kPortBastok);
        check(campSel > kCapSeconds, "R34c: a Selbina camp from Port Bastok: " + std::to_string(static_cast<int>(campSel / 60.0f)) + " min on foot, over the cap: not walkable");
        const float campAlt = towardSeconds(world, kWestAltepa, kPortBastok);
        check(campAlt > 0.0f && campAlt * 1.25f <= kCapSeconds, "R34c: a Western Altepa camp from Port Bastok: " + std::to_string(static_cast<int>(campAlt / 60.0f)) + " min, walkable");
        const float campTer = towardSeconds(world, kTeriggan, kValkurm);
        check(campTer > 0.0f && campTer * 1.25f <= kCapSeconds, "R34c: a Cape Teriggan camp from Valkurm: " + std::to_string(static_cast<int>(campTer / 60.0f)) + " min, walkable");
        check(towardSeconds(desertOnly, kSelbina, kPortBastok) < 0.0f, "R34c: a Selbina camp from Port Bastok by the desert only: no road (4 dungeons)");

        // ---- R34d ----
        // (2) The count is for party-type trips only (partyTypeTrip); a mission / hourglass / bag trip plans with dungeons
        // open. Port Bastok -> Cape Teriggan by the desert only: Zeruhn, Korroloka, Kuftal = 3 counted dungeons.
        check(partyTypeTrip("party") && partyTypeTrip("pfollow") && partyTypeTrip("follow") && partyTypeTrip("camp") && partyTypeTrip("recruit") &&
                  !partyTypeTrip("mission") && !partyTypeTrip("hourglass") && !partyTypeTrip("bag") && !partyTypeTrip("citizen") && !partyTypeTrip("starter"),
              "R34d: the dungeon count and the Over cache are for party, pfollow, follow, camp, recruit only");
        const auto tripPlan = [&](const std::string_view what, const std::uint16_t goal)
        { return plan(one, kPortBastok, pbAt, goal, true, true, true, desertOnly, partyTypeTrip(what)); };
        const auto misTer = tripPlan("mission", kTeriggan);
        check(misTer.found && joined(misTer.tags) == "z6k2 z6j0 z6i4 z4s2 z4t4 z3h8 z4u2" && misTer.seconds <= kCapSeconds,
              "R34d: a mission walk through 3 dungeons (Zeruhn, Korroloka, Kuftal) still plans (" + desc(misTer) + ")");
        check(tripPlan("hourglass", kTeriggan).found && tripPlan("bag", kTeriggan).found, "R34d: hourglass and bag trips too");
        check(!tripPlan("party", kTeriggan).found && !tripPlan("camp", kTeriggan).found && !tripPlan("pfollow", kTeriggan).found,
              "R34d: a party / camp / pfollow walk through 3 is still refused (no road: Over -> the instant move)");
        check(tripPlan("party", kWestAltepa).found && tripPlan("party", kWestAltepa).dungeons == 2, "R34d: a party walk through 2 (Western Altepa) still plans");

        // (1) The Over cache is per bot, and only from a fresh plan.
        {
            OverPairs pairs;
            constexpr std::int64_t kHold = 10 * 60 * 1000;
            check(pairs.note(1001, kPortBastok, kSelbina, "party", true, 0, kHold), "R34d: bot 1001's fresh party plan Port Bastok -> Selbina is Over: noted");
            check(pairs.held(1001, kPortBastok, kSelbina, 1000) && !pairs.held(1002, kPortBastok, kSelbina, 1000),
                  "R34d: held for bot 1001; bot 1002 on the same pair still plans its own walk");
            check(!pairs.held(1001, kPortBastok, kValkurm, 1000) && !pairs.held(1001, kSelbina, kPortBastok, 1000), "R34d: only that pair, that way");
            check(!pairs.note(1002, kPortBastok, kSelbina, "party", false, 0, kHold) && !pairs.held(1002, kPortBastok, kSelbina, 1000),
                  "R34d: a stalled replan (blocked line / missed exit or ride) is not cached");
            check(!pairs.note(1003, kPortBastok, kSelbina, "mission", true, 0, kHold) && !pairs.held(1003, kPortBastok, kSelbina, 1000),
                  "R34d: a mission plan is not cached");
            check(!pairs.note(1001, kPortBastok, kSelbina, "pfollow", true, 5000, kHold) && pairs.held(1001, kPortBastok, kSelbina, 5000 + kHold - 1) &&
                      !pairs.held(1001, kPortBastok, kSelbina, 5000 + kHold),
                  "R34d: a second Over renews the row quietly; it ends after 10 min");
            pairs.note(1004, kPortBastok, kSelbina, "camp", true, 0, kHold);
            pairs.clear(1004);
            check(!pairs.held(1004, kPortBastok, kSelbina, 1), "R34d: clear (logout) drops that bot's rows");
        }
        const float campRab = towardSeconds(world, kRabao, kLowerJeuno);
        check(campRab > 0.0f && campRab <= kCapSeconds, "R34c: a Rabao camp from Lower Jeuno: " + std::to_string(static_cast<int>(campRab / 60.0f)) +
                                                           " min, inside the cap (footReach's 1.25 slack may still leave it out)");

        // reachFrom (zoneReach / partyRoutes) and footReach toward a camp (recruitFootHops, camp reach, recruitRoadBlocked).
        check(reachHops(kPortBastok, kSelbina, false) == 4 && reachHops(kPortBastok, kSelbina, true) < 0,
              "R34: reachFrom: Port Bastok -> Selbina was 4 hops, on this graph now not reached (partyRoutes false: the instant move at once; the real graph still has the desert road)");
        check(reachHops(kSelbina, kPortBastok, true) == 4, "R34: reachFrom: Selbina -> Port Bastok still 4 hops (z2v0)");
        check(reachHops(kKonschtat, kValkurm, false) == 1 && reachHops(kKonschtat, kValkurm, true) < 0, "R34: reachFrom: Konschtat -> Valkurm 1 hop before, none now");
        check(towardHops(kSelbina, kPortBastok, false) == 4 && towardHops(kSelbina, kPortBastok, true) < 0,
              "R34: a Selbina camp from a Port Bastok leader: was 4 foot hops (searched from the camp over z2v0), now not walkable");
        check(towardHops(kValkurm, kKonschtat, true) < 0 && towardHops(kKonschtat, kValkurm, true) == 1,
              "R34: a Valkurm camp is not walkable from Konschtat; a Konschtat camp is, from Valkurm (z2v0)");
        check(towardHops(kKonschtat, kPortBastok, true) == towardHops(kKonschtat, kPortBastok, false), "R34: a Konschtat camp from Port Bastok: unchanged");

        // R31 audit nit: reachFrom / footReach did not apply oldtonThrough. With Konschtat's lines into Gusgen closed (the
        // scenario knob), Gusgen is behind Oldton only: before, 3 hops through Oldton; now not on foot. Oldton itself stays.
        check(reachHops(kPortBastok, kGusgen, false, kKonschtat) == 3 && reachHops(kPortBastok, kGusgen, true, kKonschtat) < 0,
              "R34 (R31 nit): reachFrom no longer reaches Gusgen through Oldton");
        check(reachHops(kPortBastok, kOldton, true) == 2, "R34 (R31 nit): ... Oldton itself is still reached (z2yc)");
        check(reachHops(kOldton, kPortBastok, true) == 2, "R34 (R31 nit): ... and a walk starting in Oldton still leaves");
        check(towardHops(kKonschtat, kOldton, true) == 2, "R34 (R31 nit): a Konschtat camp from a leader standing in Oldton: walks out (Gusgen)");
        check(towardHops(kSelbina, kNG, false) == 3 && towardHops(kSelbina, kNG, true) < 0, "R34: a Selbina camp from North Gustaberg: no longer walkable");
        check(oldtonSealed(kPortBastok, kOldton, kNG) && oldtonSealed(kPortBastok, kOldton, kGusgen) && !oldtonSealed(kPortBastok, kOldton, 12) &&
                  !oldtonSealed(kPortBastok, kOldton, 13) && !oldtonSealed(kOldton, kOldton, kNG) && !oldtonSealed(12, kOldton, kNG) &&
                  !oldtonSealed(13, kOldton, kNG) && !oldtonSealed(kPortBastok, kNG, kOldton),
              "R34: oldtonSealed: from Oldton only Newton / Mine Shaft, unless the search starts in Oldton / Newton / Mine Shaft");
    }
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
