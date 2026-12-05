// S415 R29: North Gustaberg as two planner nodes (bot_party_local.h NgNodes / lineTarget), on a tiny synthetic zone graph
// built from the zone.yaml lines (server-ref data/zones: north_gustaberg, south_gustaberg, port_bastok, konschtat_highlands,
// dangruf_wadi, bastok_markets). The search below is the planner's shape (one label per node, lines priced by the
// straight walk from the node's entry to the line plus a zone change), not the planner itself.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/ng_split_test.cc -o /tmp/ng_split_test && /tmp/ng_split_test

#include "bot_party_local.h"
#include "bot_recruit.h"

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

struct Result
{
    std::vector<std::string> tags;
    bool                     found{};
    float                    seconds{};
};

// One label per node; a node's lines are those lineTarget lets out of it; a landing picks the node by its y.
// oldtonRule: S415 R31's oldtonThrough (the planner's exitOpen / relax skip); false is the R30 planner.
auto plan(const NgNodes& nodes, const std::uint16_t startZone, const P& at, const std::uint16_t goal, const bool split = true, const bool oldtonRule = true) -> Result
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
            r.found   = true;
            r.seconds = dist[u];
            for (int n = u; n != start; n = prev[n])
            {
                r.tags.insert(r.tags.begin(), kLines[static_cast<std::size_t>(via[n])].tag);
            }
            return r;
        }
        for (std::size_t li = 0; li < kLines.size(); ++li)
        {
            const auto& line = kLines[li];
            if (line.from != nodes.zone(u))
            {
                continue;
            }
            if (oldtonRule && oldtonThrough(line.to, goal))
            {
                continue;
            }
            std::uint16_t v = line.to;
            if (split)
            {
                const auto target = nodes.lineTarget(u, line.tag, line.to, line.land.y);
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

auto joined(const std::vector<std::string>& tags) -> std::string
{
    std::string out;
    for (const auto& t : tags)
    {
        out += (out.empty() ? "" : " ") + t;
    }
    return out;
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
        const auto oldSel = plan(one, kPortBastok, pbAt, kSelbina, true, false);
        check(oldSel.found && oldSel.tags.size() > 1 && oldSel.tags[1] == "z2yc",
              "R31 (the bug): R30's planner sends Port Bastok -> Selbina through Oldton (" + joined(oldSel.tags) + ")");
        const auto sel = plan(one, kPortBastok, pbAt, kSelbina);
        check(sel.found && joined(sel.tags) == "z6k0 z2y2 z2z6 z2y6 z304 z2v4", "R31: Port Bastok -> Selbina: lowland, SG, z2z6, terrace, Konschtat, Valkurm (" + joined(sel.tags) + ")");
        const auto val = plan(one, kPortBastok, pbAt, kValkurm);
        check(val.found && joined(val.tags) == "z6k0 z2y2 z2z6 z2y6 z304", "R31: Port Bastok -> Valkurm by SG's west line (" + joined(val.tags) + ")");
        const auto kon = plan(one, kPortBastok, pbAt, kKonschtat);
        check(kon.found && joined(kon.tags) == "z6k0 z2y2 z2z6 z2y6", "R31: Port Bastok -> Konschtat unchanged (" + joined(kon.tags) + ")");
        const auto konOld = plan(one, kPortBastok, pbAt, kKonschtat, true, false);
        check(konOld.found && joined(konOld.tags) == "z6k0 z2yc z0b4 z5g0", "R31 (the bug): R30's Port Bastok -> Konschtat crossed Oldton too (" + joined(konOld.tags) + ")");
        const auto ngSel = plan(one, kNG, { 457.0f, ngStandY(kNG, std::optional<bool>(false), 457.0f, -22.3f, 734.5f), 734.5f }, kSelbina);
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
        const auto selOld = plan(one, kSelbina, { 17.0f, -16.8f, 99.8f }, kPortBastok, true, false);
        check(selOld.found && joined(selOld.tags) == "z6w0 z2v0 z306 z5g2 z0b2 z2y0", "R31 (the bug): R30's Selbina -> Port Bastok crossed Oldton (" + joined(selOld.tags) + ")");
        const auto gusOld = plan(one, kGusgen, { 46.0f, -69.7f, -340.0f }, kPortBastok);
        check(gusOld.found && gusOld.tags.front() == "z5g0", "R31: Gusgen Mines -> Port Bastok goes up to Konschtat, not through Oldton (" + joined(gusOld.tags) + ")");
        check(oldtonThrough(kOldton, kSelbina) && oldtonThrough(kOldton, kKonschtat) && !oldtonThrough(kOldton, kOldton) && !oldtonThrough(kSG, kSelbina) &&
                  !oldtonThrough(kGusgen, kSelbina) && !oldtonThrough(kOldton, 12) && !oldtonThrough(kOldton, 13) &&
                  !oldtonThrough(kOldton, kSelbina, 12) && !oldtonThrough(kOldton, kSelbina, 13),
              "R31: a road only to Oldton itself and what lies behind it (Newton Movalpolos, Mine Shaft #2716)");
    }
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
