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
#include <map>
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

bool gGrants = false; // WALKS2 C: UNBLOCK_GRANTS (the planner keeps the dead line as an edge)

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
        const bool oldton = bots::partylocal::oldtonThrough(realId(l.to), realId(goal), realId(l.from));
        const bool dead   = bots::partylocal::deadLineClosed(gGrants, realId(l.from), l.tag, 0); // WALKS2 C: resumeSearch's test
        switch (bots::partylocal::roadLineReject(oldton || dead, counted(l), dungeonPass))
        {
            case bots::partylocal::RoadLine::Shared:
                return false;
            case bots::partylocal::RoadLine::Dungeon:
                skipped = true;
                return false;
            case bots::partylocal::RoadLine::Open:
                return true;
        }
        return false;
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

        // R48: one "entered this zone at" stamp per bot, taken on every zone-in (crossing, warp, home point, login,
        // split-mode arrival): the landing door is refused for 5 min after it, then it is a normal road.
        constexpr std::int64_t kMinMs = 60 * 1000;
        const auto viaClock = [&](const std::int64_t enteredMs, const std::int64_t nowMs)
        {
            partylocal::ZoneEntryClock clock;
            clock.note(7, enteredMs);
            Start at = s;
            at.landingRefused = clock.refused(7, nowMs);
            return at;
        };
        // Every cause is the same call in enterZone (a line crossing, a warp, a home point, a login, a split handoff's
        // arrival on this map process): the stamp, then 2 min and 6 min later.
        for (const char* cause : { "line crossing", "warp", "home point", "login", "split-mode arrival" })
        {
            const auto fresh = viaClock(100 * kMinMs, 102 * kMinMs);
            const auto later = viaClock(100 * kMinMs, 106 * kMinMs);
            check(fresh.landingRefused && first(plan(fresh, ghelsba)) != "z2v2" && !later.landingRefused && first(plan(later, ghelsba)) == "z2v2",
                  std::string("R48: arrived on the landing by ") + cause + ": refused 2 min in, the road 6 min in");
        }
        // WK4's bounce (Pso'Xja <-> Maw): a fresh crossing, any Walk (split handoff, eraseWalk retry, endRoute chain, goal
        // change) begun seconds after it, reads the same per-bot stamp and still refuses.
        const auto bounce = viaClock(100 * kMinMs, 100 * kMinMs + 5000);
        check(bounce.landingRefused && first(plan(bounce, ghelsba)) != "z2v2", "R48: WK4 bounce, 5 s after a crossing: the door is refused");
        check(partylocal::landingDoorRefused(true, kMinMs * 5) && !partylocal::landingDoorRefused(true, kMinMs * 5 + 1),
              "landingDoorRefused: 5 min to the ms");
        partylocal::ZoneEntryClock none;
        check(none.refused(7, 1000 * kMinMs), "R48: no stamp at all (never zoned in on this process): refused");
        partylocal::ZoneEntryClock twice;
        twice.note(7, 100 * kMinMs);
        twice.note(7, 110 * kMinMs);
        check(twice.refused(7, 112 * kMinMs) && !twice.refused(7, 116 * kMinMs), "R48: a later zone-in restarts the 5 min");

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
        check(fitsHeadOut(0) && fitsHeadOut(1) && !fitsHeadOut(2) && !fitsHeadOut(3) && !fitsHeadOut(4) && fitsHeadOut(-1),
              "R48 fitsHeadOut: 1 zone line fits 25 min at 15 min a line, 2+ do not; unknown is the reach test's");
        check(kHopWalkMs == 15LL * 60 * 1000 && walkEstimateMs(4) == 60LL * 60 * 1000 && walkEstimateMs(3) == 45LL * 60 * 1000,
              "R48 walkEstimateMs: 15 min a line (Valkurm -> Fort Ghelsba 4 lines ~60, -> Ghelsba Outpost / KRT 3 lines ~45)");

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
              "R46 pick: Fort Ghelsba (~60 min) is skipped when La Theine (~15) fits");
        FakeAvoid b;
        check(pickFrom(b, { fortGhelsba }) == std::optional<int>(1) && !b.fit && b.reach, "R46 pick: the only camp is still picked (fit off, reach on)");
        FakeAvoid c;
        check(pickFrom(c, { unreachable, fortGhelsba }) == std::optional<int>(1) && c.reach,
              "R46 pick: nothing fits -> the beyond-the-head-out camp, not one out of walking reach");
        FakeAvoid d;
        check(pickFrom(d, { unreachable }) == std::optional<int>(3) && !d.reach, "R46 pick: nothing in reach at all -> the R29 fallback as before");
    }

    // ---- R48 item 2: Ghelsba Outpost does not pass the fit cut; it is the fit-off retry's pick ----
    {
        using namespace campreach;
        const auto outpost = zoneNo("ghelsba_outpost");
        const auto krt     = zoneNo("king_ranperres_tomb");
        Start      lead{ valkurm, P{ 600.0f, -5.0f, 300.0f }, -1, false, true };
        const int  hOutpost = footHops(lead, outpost);
        const int  hKrt     = footHops(lead, krt);
        std::cout << "      foot hops from Valkurm: Ghelsba Outpost " << hOutpost << ", KRT " << hKrt << ", Fort Ghelsba " << footHops(lead, ghelsba) << "\n";
        check(hOutpost == 3 && hKrt == 3, "R48: Ghelsba Outpost and KRT are both 3 foot lines from Valkurm (the walk line's 'hops 3 -> 2')");
        check(!fitsHeadOut(hOutpost) && !fitsHeadOut(hKrt), "R48: the fit cut leaves out both (no exemption from the hop count)");
        // startHeadOut's order (avg 11 from Valkurm: no table row; pickPartyCamp's findCamps zones, all 3+ lines or out of
        // reach): pass 1 with fit cuts every zone (fitCut), the fit-off retry picks by pickPartyCamp's rule (the zone with
        // the most camp spots), and R46b erases the picked zone's skip line. The model: zone -> (hops, spots).
        struct Z
        {
            const char* name;
            int         hops;
            int         spots;
        };
        const std::vector<Z> zones = { { "Fort Ghelsba", 4, 2 }, { "KRT", 3, 2 }, { "Ghelsba Outpost", 3, 4 }, { "Qufim Island", 7, 1 }, { "Giddeus", -1, 2 } };
        std::map<std::string, std::string> unreach;
        bool                               fitCut = false;
        const auto pass = [&](const bool fit) -> std::optional<std::string>
        {
            const Z* best = nullptr;
            for (const auto& z : zones)
            {
                if (z.hops < 0)
                {
                    unreach[z.name] = "no walk inside the hop cap";
                    continue;
                }
                if (fit && !fitsHeadOut(z.hops))
                {
                    unreach[z.name] = "over the head-out";
                    fitCut          = true;
                    continue;
                }
                // R48b: pickPartyCamp's fit-off fallback ranks nearest first (spots only break ties).
                if (best == nullptr || beyondBefore(z.hops, z.spots, best->hops, best->spots))
                {
                    best = &z;
                }
            }
            return best != nullptr ? std::optional<std::string>(best->name) : std::nullopt;
        };
        auto picked = pass(true);
        check(!picked && fitCut, "R48: with the fit cut on nothing is left from Valkurm at avg 11 (every camp 3+ lines)");
        picked = pass(false);
        unreach.erase(*picked);
        check(picked == std::optional<std::string>("Ghelsba Outpost") && unreach.count("KRT") == 1 && unreach.count("Ghelsba Outpost") == 0,
              "R48: the fit-off retry picks Ghelsba Outpost; KRT's skip line stays, the picked zone's is erased (the evidence's pattern)");
    }

    // ---- R48b: the fit-off fallback ranks nearest first ----
    {
        using namespace campreach;
        const auto outpost = zoneNo("ghelsba_outpost");
        const auto qufim   = zoneNo("qufim_island");
        Start      lead{ valkurm, P{ 600.0f, -5.0f, 300.0f }, -1, false, true };
        const int  hOutpost = footHops(lead, outpost);
        const int  hFort    = footHops(lead, ghelsba);
        const int  hQufim   = footHops(lead, qufim);
        std::cout << "      R48b hops from Valkurm: Ghelsba Outpost " << hOutpost << ", Fort Ghelsba " << hFort << ", Qufim " << hQufim << "\n";
        // Valkurm, avg 11: nothing fits; Fort Ghelsba (4 lines) and Qufim (farther or no foot road) have more spots.
        struct C
        {
            const char* name;
            int         hops;
            int         spots;
        };
        const std::vector<C> beyond = { { "Qufim Island", hQufim, 9 }, { "Fort Ghelsba", hFort, 6 }, { "Ghelsba Outpost", hOutpost, 2 } };
        const C*             best   = nullptr;
        for (const auto& c : beyond)
        {
            check(!fitsHeadOut(c.hops) || c.hops < 0, std::string("R48b: ") + c.name + " does not fit the head-out from Valkurm");
            if (best == nullptr || beyondBefore(c.hops, c.spots, best->hops, best->spots))
            {
                best = &c;
            }
        }
        check(hOutpost == 3 && hFort > hOutpost && best != nullptr && std::string(best->name) == "Ghelsba Outpost",
              "R48b: from Valkurm at avg 11 the fallback picks the 3-line camp over farther ones with more spots");
        check(beyondBefore(3, 1, 3, 0) && !beyondBefore(3, 0, 3, 1), "R48b: equal hops: more spots first");
        check(beyondBefore(7, 1, -1, 50) && !beyondBefore(-1, 50, 7, 1), "R48b: no foot road (-1) ranks last");
        check(beyondBefore(3, 1, 7, 9), "R48b: 3 lines before 7 lines, whatever the spots");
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

    // ---- WALKS2 C: Konschtat -> Selbina ----
    {
        const auto selbina = zoneNo("selbina");
        const int  fromNg  = lineNo("north_gustaberg", "z2y6");
        // A Bastok-side bot just in from North Gustaberg, its landing door more than 5 min old.
        Start kon{ konschtat, fromNg >= 0 ? kLines[static_cast<std::size_t>(fromNg)].land : P{ 101.0f, -77.0f, -608.0f }, -1, false, true };
        const auto closed = plan(kon, selbina);
        std::cout << "WALKS2 C, grants off: " << show(closed) << "\n";
        check(!closed.found || first(closed) != "z304", "WALKS2 C: grants off, no plan from Konschtat to Selbina uses z304");
        check(!closed.found || closed.tags.size() >= 7, "WALKS2 C: grants off, what is left is the Jeuno ring (7+ lines), or nothing under the cap");
        check(footHops(kon, selbina) == -1, "WALKS2 C: grants off, no foot walk inside the cap (the party plan's 'over the hop cap')");
        gGrants = true;
        const auto open = plan(kon, selbina);
        std::cout << "WALKS2 C, grants on:  " << show(open) << "\n";
        check(open.found && open.tags.size() == 2 && open.tags[0] == "z304" && open.tags[1] == "z2v4" && open.seconds <= kCap,
              "WALKS2 C: grants on, Konschtat -> Selbina is z304 then z2v4, under the cap");
        const auto pashhow = plan(kon, zoneNo("pashhow_marshlands"));
        const auto jeuno   = plan(kon, zoneNo("lower_jeuno"));
        check(first(pashhow) == "z302" && first(jeuno) == "z302", "WALKS2 C: grants on, Pashhow and Lower Jeuno still leave by z302");
        gGrants = false;
        check(first(plan(kon, zoneNo("pashhow_marshlands"))) == "z302" && first(plan(kon, zoneNo("lower_jeuno"))) == "z302",
              "WALKS2 C: grants off, Pashhow and Lower Jeuno leave by z302 (item 8: correct, left alone)");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
