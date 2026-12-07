// S415 R46: Valkurm Dunes -> Fort Ghelsba head-outs never arrived (41.5.27, evidence-valkurm-ghelsba.txt).
// 1. The planner's return-door rule (partylocal::returnDoorSkipped) on the real zone.yaml lines: a leader standing on the
//    La Theine landing in Valkurm (z2u4 lands 3.4 yalms from z2v2) planned z2v0 Konschtat -> Pashhow -> ... instead of z2v2.
// 2. The camp pick's head-out fit (campreach::fitsHeadOut + pickWithReachFallback's fit tier).
// 3. A capped walk at hops N -> -1 is not progress (campreach::progressMade), unless the road is not foot only (R46c).
//    R46b: the roadLost drop is gone.
// The search below is the planner's shape (bot_route.cpp resumeSearch: one label per zone and dungeon tier, lines priced
// by the straight walk from the node's entry to the line plus kZoneSeconds, pass 1 dungeon-free, pass 2 up to
// kMaxRoadDungeons counted dungeons, the R34 dead line, the R31 Oldton seal, the WK4 return-door rule), not the planner
// itself: no warps, rides, services or North Gustaberg split (none is on these roads). Not part of the xi_map build.
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/valkurm_ghelsba_test.cc -o /tmp/vg && /tmp/vg
// -DR46_LEGACY: the 41.5.27 rule (the landing door skipped for any start on it): the route checks go red.

#include "bot_camp_reach.h"
#include "bot_party_local.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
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

#include "tests/valkurm_ghelsba_lines.h"

auto zoneNo(const std::string& name) -> std::uint16_t
{
    for (std::size_t i = 0; i < kZoneNames.size(); ++i)
    {
        if (kZoneNames[i] == name)
        {
            return static_cast<std::uint16_t>(i);
        }
    }
    std::cout << "no zone " << name << "\n";
    return 0xFFFF;
}

// The real zone ids the partylocal tables key on (the table above numbers zones by name).
auto realId(const std::uint16_t no) -> std::uint16_t
{
    const auto& name = kZoneNames[no];
    if (name == "valkurm_dunes")
    {
        return 103;
    }
    if (name == "konschtat_highlands")
    {
        return 108;
    }
    if (name == "oldton_movalpolos")
    {
        return bots::partylocal::kOldtonMovalpolos;
    }
    if (name == "newton_movalpolos")
    {
        return bots::partylocal::kNewtonMovalpolos;
    }
    if (name == "mine_shaft_2716")
    {
        return bots::partylocal::kMineShaft2716;
    }
    return static_cast<std::uint16_t>(1000 + no); // no partylocal rule names it
}

auto flat(const P& a, const P& b) -> float
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

constexpr float kZoneSeconds   = 10.0f; // bot_route.cpp
constexpr float kLineRange     = 40.0f;
constexpr float kReturnLanding = 8.0f;
constexpr float kBotSpeed      = 5.9f; // GetSpeed 50 (R34b caveat)
constexpr float kCap           = 30.0f * 60.0f;

auto pairedDoor(const Line& arrived, const Line& out) -> bool
{
    return out.to == arrived.from && arrived.to == out.from && flat(out.origin, arrived.land) <= kLineRange && flat(out.land, arrived.origin) <= kLineRange;
}

struct Start
{
    std::uint16_t zone{};
    P             at;
    int           prevLine{ -1 };     // index into kLines of the line the bot last crossed (m_PrevZonelineID)
    bool          landingRefused{};   // R46c: partylocal::landingDoorRefused (false: known to have landed > 5 min ago)
    bool          localFirst{ true }; // PARTY_LOCAL_FIRST
};

struct Road
{
    bool                     found{};
    float                    seconds{};
    std::vector<std::string> tags;
};

auto search(const Start& s, const std::uint16_t goal, const float speed, const bool dungeonPass) -> std::pair<Road, bool>
{
    const int   tiers = dungeonPass ? bots::partylocal::kMaxRoadDungeons + 1 : 1;
    const auto  zones = kZoneNames.size();
    const auto  width = zones * static_cast<std::size_t>(tiers);
    const float inf   = std::numeric_limits<float>::infinity();
    std::vector<float> dist(width, inf);
    std::vector<int>   via(width, -1);
    std::vector<int>   prev(width, -1);
    std::vector<P>     entry(width);
    std::vector<char>  settled(width, 0);
    bool               skipped = false;
    dist[s.zone]  = 0.0f;
    entry[s.zone] = s.at;
    const auto counted = [&](const Line& l)
    { return kDungeon[l.to] && l.to != goal && !bots::partylocal::dungeonFree(realId(l.to), realId(goal)); };
    const auto exitOpen = [&](const Line& l) -> bool
    {
        if (counted(l) && !dungeonPass)
        {
            skipped = true;
            return false;
        }
        if (bots::partylocal::oldtonThrough(realId(l.to), realId(goal), realId(l.from)))
        {
            return false;
        }
        return !bots::partylocal::deadLine(realId(l.from), l.tag, 0);
    };
    int bestGoal = -1;
    while (true)
    {
        int   u    = -1;
        float best = inf;
        for (std::size_t i = 0; i < width; ++i)
        {
            if (settled[i] == 0 && dist[i] < best)
            {
                best = dist[i];
                u    = static_cast<int>(i);
            }
        }
        if (u < 0)
        {
            break;
        }
        const auto zone = static_cast<std::uint16_t>(static_cast<std::size_t>(u) % zones);
        const int  tier = static_cast<int>(static_cast<std::size_t>(u) / zones);
        settled[static_cast<std::size_t>(u)] = 1;
        if (zone == goal)
        {
            if (dist[static_cast<std::size_t>(u)] <= kCap)
            {
                bestGoal = u;
            }
            break;
        }
        int openExits = 0;
        for (const auto& l : kLines)
        {
            if (l.from == zone && exitOpen(l))
            {
                ++openExits;
            }
        }
        for (std::size_t li = 0; li < kLines.size(); ++li)
        {
            const auto& l = kLines[li];
            if (l.from != zone || !exitOpen(l))
            {
                continue;
            }
            const int nextTier = tier + (counted(l) ? 1 : 0);
            if (nextTier >= tiers)
            {
                continue;
            }
            const auto v = static_cast<std::size_t>(nextTier) * zones + l.to;
            if (settled[v] != 0)
            {
                continue;
            }
            const int  in        = via[static_cast<std::size_t>(u)];
            const bool reverse   = in >= 0 && pairedDoor(kLines[static_cast<std::size_t>(in)], l);
            const bool onLanding = flat(entry[static_cast<std::size_t>(u)], l.origin) <= kReturnLanding && s.prevLine >= 0 &&
                                   pairedDoor(kLines[static_cast<std::size_t>(s.prevLine)], l);
#ifdef R46_LEGACY
            const bool skip = (reverse || onLanding) && l.to != goal && openExits > 1;
#else
            const bool skip = bots::partylocal::returnDoorSkipped(reverse, onLanding, s.landingRefused, l.to == goal, openExits, s.localFirst);
#endif
            if (skip)
            {
                continue;
            }
            const float next = dist[static_cast<std::size_t>(u)] + flat(entry[static_cast<std::size_t>(u)], l.origin) / speed + kZoneSeconds;
            if (next < dist[v])
            {
                dist[v]  = next;
                via[v]   = static_cast<int>(li);
                prev[v]  = u;
                entry[v] = l.land;
            }
        }
    }
    Road road;
    if (bestGoal >= 0)
    {
        road.found   = true;
        road.seconds = dist[static_cast<std::size_t>(bestGoal)];
        for (int n = bestGoal; n >= 0 && via[static_cast<std::size_t>(n)] >= 0; n = prev[static_cast<std::size_t>(n)])
        {
            road.tags.insert(road.tags.begin(), kLines[static_cast<std::size_t>(via[static_cast<std::size_t>(n)])].tag);
        }
    }
    return { road, skipped };
}

// Pass 1, then the dungeon pass when pass 1 left a counted dungeon out and found nothing under the cap (R34c/R34d).
auto plan(const Start& s, const std::uint16_t goal, const float speed = kBotSpeed) -> Road
{
    auto [road, skipped] = search(s, goal, speed, false);
    if (!road.found && skipped)
    {
        road = search(s, goal, speed, true).first;
    }
    return road;
}

auto lineNo(const std::string& from, const std::string& tag) -> int
{
    const auto z = zoneNo(from);
    for (std::size_t i = 0; i < kLines.size(); ++i)
    {
        if (kLines[i].from == z && kLines[i].tag == tag)
        {
            return static_cast<int>(i);
        }
    }
    std::cout << "no line " << from << " " << tag << "\n";
    return -1;
}

auto first(const Road& r) -> std::string
{
    return r.tags.empty() ? std::string("-") : r.tags.front();
}

auto show(const Road& r) -> std::string
{
    const int   tenths = static_cast<int>(r.seconds / 6.0f);
    std::string out    = r.found ? std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " min:" : std::string("none");
    for (const auto& t : r.tags)
    {
        out += " " + t;
    }
    return out;
}

// recruitFootHops' shape for a start: footReach prices at 4.7 yalms/s with the 1.25 slack inside MOVE_HOP_MINUTES (the
// real one searches from the camp outward; on these roads the same lines). -1: no foot walk inside the cap.
auto footHops(const Start& s, const std::uint16_t goal) -> int
{
    Start foot = s;
    foot.prevLine = -1; // footReach has no landing rule
    const auto r = plan(foot, goal, 4.7f);
    if (!r.found || r.seconds * 1.25f > kCap)
    {
        return -1;
    }
    return static_cast<int>(r.tags.size());
}

} // namespace

int main()
{
    using namespace bots;
    const auto valkurm   = zoneNo("valkurm_dunes");
    const auto konschtat = zoneNo("konschtat_highlands");
    const auto ghelsba   = zoneNo("fort_ghelsba");
    const int  fromTheine = lineNo("la_theine_plateau", "z2u4"); // La Theine -> Valkurm: lands 3.4 yalms from z2v2
    const P    theineLanding = kLines[static_cast<std::size_t>(fromTheine)].land;

    check(flat(theineLanding, kLines[static_cast<std::size_t>(lineNo("valkurm_dunes", "z2v2"))].origin) < kReturnLanding,
          "data: Valkurm's La Theine landing is within kReturnLanding of z2v2 (its pair)");
    check(partylocal::deadLine(108, "z304", 0), "data: Konschtat z304 -> Valkurm is the R34 dead line");

    // ---- 1. the route ----
    {
        // The 41.5.27 case: the leader stands on the landing it arrived by (before this trip) and heads out to Fort Ghelsba.
        Start s{ valkurm, theineLanding, fromTheine, false, true };
        const auto road = plan(s, ghelsba);
        std::cout << "      on the La Theine landing, new trip: " << show(road) << "\n";
        check(first(road) == "z2v2", "R46: from Valkurm's La Theine landing the next hop toward Fort Ghelsba is z2v2, never z2v0");
        check(road.tags.size() == 4 && road.tags[1] == "z2u0" && road.tags[2] == "z2s8" && road.tags[3] == "z3w4",
              "R46: the road is z2v2 La Theine, z2u0 West Ronfaure, z2s8 Ghelsba Outpost, z3w4 (4 hops, as the head-out counts)");

        // Switch off: the old rule (the reproduction of the 41.5.27 walks: z2v0, then z302 Pashhow from Konschtat).
        Start off = s;
        off.localFirst = false;
        const auto old = plan(off, ghelsba);
        std::cout << "      switch off (41.5.27 rule): " << show(old) << "\n";
        check(first(old) == "z2v0" && old.tags.size() > 1 && old.tags[1] == "z302" && old.found && old.seconds <= kCap,
              "R46 repro: the old rule plans z2v0 Konschtat, z302 Pashhow (Baudry / Sevoux) and it fits the 30-min cap");

        // WK4's case kept (R46b/R46c): the bot itself landed by that line minutes ago. Any Walk (a fresh one after a split
        // handoff, an eraseWalk retry, an endRoute chain or a goal change) reads the same per-bot record, so it still refuses.
        const auto lineId = 875574000u; // the server line id m_PrevZonelineID holds (any non-zero id)
        constexpr std::int64_t kMinMs = 60 * 1000;
        Start fresh = s;
        fresh.landingRefused = partylocal::landingDoorRefused(true, lineId, 2 * kMinMs, lineId);
        check(fresh.landingRefused && first(plan(fresh, ghelsba)) != "z2v2",
              "R46c: a fresh Walk 2 min after the bot landed still does not plan back through that door (WK4 bounce)");
        Start later = s;
        later.landingRefused = partylocal::landingDoorRefused(true, lineId, 6 * kMinMs, lineId);
        check(!later.landingRefused && first(plan(later, ghelsba)) == "z2v2", "R46c: 6 min after the landing the door is the road again");
        Start unknown = s;
        unknown.landingRefused = partylocal::landingDoorRefused(false, 0, 0, lineId);
        check(unknown.landingRefused && first(plan(unknown, ghelsba)) != "z2v2",
              "R46c: no crossing record (warp / home point / travel() zone-in, login, another map process): refused, the live rule");
        check(partylocal::landingDoorRefused(true, lineId, 6 * kMinMs, lineId + 1) && partylocal::landingDoorRefused(true, 0, 6 * kMinMs, 0),
              "landingDoorRefused: a record of another line, or of no line, refuses");

        // Not on the landing: z2v2 either way (the other four leaders of the evidence).
        for (const P at : { P{ 900.0f, -4.0f, -440.0f }, P{ 600.0f, -5.0f, 300.0f }, P{ 137.0f, -7.0f, 97.0f } })
        {
            Start away{ valkurm, at, fromTheine, false, true };
            Start awayOld = away;
            awayOld.localFirst = false;
            check(first(plan(away, ghelsba)) == "z2v2" && first(plan(awayOld, ghelsba)) == "z2v2",
                  "R46: from " + std::to_string(static_cast<int>(at.x)) + "," + std::to_string(static_cast<int>(at.z)) + " in Valkurm: z2v2 (both rules)");
        }

        // The door is still the walk's when it leads to the goal (unchanged).
        check(!partylocal::returnDoorSkipped(false, true, true, true, 3, true) && !partylocal::returnDoorSkipped(true, false, false, true, 3, false),
              "returnDoorSkipped: a door into the goal is never skipped");
        check(!partylocal::returnDoorSkipped(false, true, true, false, 1, true), "returnDoorSkipped: the only open exit is never skipped");
        check(partylocal::returnDoorSkipped(true, false, false, false, 3, true), "returnDoorSkipped: the in-plan reverse door is still skipped");
        check(!partylocal::returnDoorSkipped(false, true, false, false, 3, true) && partylocal::returnDoorSkipped(false, true, false, false, 3, false),
              "returnDoorSkipped: a landing from before this walk is skipped only with the switch off");

        // The head-out's hop count: 4 from Valkurm; -1 from the Konschtat landing (no foot walk inside the cap there).
        check(footHops(s, ghelsba) == 4, "R46: recruitFootHops shape from Valkurm to Fort Ghelsba: 4");
        const int zIn = lineNo("valkurm_dunes", "z2v0");
        Start kon{ konschtat, kLines[static_cast<std::size_t>(zIn)].land, zIn, true, true };
        check(footHops(kon, ghelsba) == -1, "R46: from the Konschtat landing: -1 (the evidence's 'hops 4 -> -1')");
    }

    // ---- 2. the pick: a camp beyond the head-out is not chosen when a nearer one fits ----
    {
        using namespace campreach;
        check(fitsHeadOut(0) && fitsHeadOut(1) && fitsHeadOut(2) && !fitsHeadOut(3) && !fitsHeadOut(4) && fitsHeadOut(-1),
              "fitsHeadOut: 2 zone lines fit 25 min at 12 min a line, 3 and 4 do not; unknown is the reach test's");
        check(walkEstimateMs(4) == 48LL * 60 * 1000, "walkEstimateMs: Valkurm -> Fort Ghelsba (4 lines) ~48 min");

        struct Camp
        {
            int id;
            int hops; // recruitFootHops from the leader, -1 none
        };
        struct FakeAvoid
        {
            bool reach{ true };
            bool reachCut{};
            bool fit{ true };
            bool fitCut{};
            auto avoids(const Camp& c) -> bool // CampAvoid::avoids' order: reach, then fit
            {
                if (!reach)
                {
                    return false;
                }
                if (c.hops < 0)
                {
                    reachCut = true;
                    return true;
                }
                if (fit && !fitsHeadOut(c.hops))
                {
                    fitCut = true;
                    return true;
                }
                return false;
            }
        };
        // The picker's order is its own (level / prey fit); Fort Ghelsba (4 lines) ranks first here, La Theine (1) next.
        const auto pickFrom = [](FakeAvoid& a, const std::vector<Camp>& camps) -> std::optional<int>
        {
            return pickWithReachFallback(a, [&]() -> std::optional<int>
                                         {
                                             for (const auto& c : camps)
                                             {
                                                 if (!a.avoids(c))
                                                 {
                                                     return c.id;
                                                 }
                                             }
                                             return std::nullopt;
                                         });
        };
        const Camp fortGhelsba{ 1, 4 }, laTheine{ 2, 1 }, unreachable{ 3, -1 };
        FakeAvoid a;
        check(pickFrom(a, { fortGhelsba, laTheine }) == std::optional<int>(2) && a.fit,
              "R46 pick: Fort Ghelsba (~48 min) is skipped when La Theine (~12) fits");
        FakeAvoid b;
        check(pickFrom(b, { fortGhelsba }) == std::optional<int>(1) && !b.fit && b.reach, "R46 pick: the only camp is still picked (fit off, reach on)");
        FakeAvoid c;
        check(pickFrom(c, { unreachable, fortGhelsba }) == std::optional<int>(1) && c.reach,
              "R46 pick: nothing fits -> the beyond-the-head-out camp, not one out of walking reach");
        FakeAvoid d;
        check(pickFrom(d, { unreachable }) == std::optional<int>(3) && !d.reach, "R46 pick: nothing in reach at all -> the R29 fallback as before");
    }

    // ---- 3. hops N -> -1 is not progress ----
    {
        using namespace campreach;
        Progress p;
        progressStart(p, 149, 1, 103, 4);
        check(!progressMade(p, 149, 1, 108, -1), "R46: a capped walk at hops 4 -> -1 is not 'progress' (it was: 'ran out ... with progress')");
        Progress q;
        progressStart(q, 149, 2, 103, -1);
        check(progressMade(q, 149, 2, 108, -1), "R29 kept: unknown -> unknown in a new zone is progress");
        Progress r;
        progressStart(r, 149, 3, 103, 4);
        check(progressMade(r, 149, 3, 108, -1, true), "R46c: hops 4 -> -1 on a ferry / warp / dungeon road (nonFoot): the R29 new-zone test (progress)");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
