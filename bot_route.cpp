//
// Stage 1 of walking like a player: mission trips, and the hourglass crossing, use zone lines.
// Stage 2 (MOVE_TOUCH) registers one Home Point or Survival Guide on a hop that is already walking.
//
//   The zone graph is built the first time a plan needs a zone, from the same zone.yaml lines
//   LoadZoneLines stored. m_zoneLineList is private, so the list is not walked in place. The
//   cross itself uses the live line (GetZoneLine, nextSpawnPosition) and the fields 0x05E writes.
//   A failed walk does not call travel(). Warp, ship, and chocobo edges are not in this stage.
//   The registration is a talk packet. The stock script writes the teleport bit. This file only reads it.
//   The Home Point menu is then ended with option 0, which is not "set home point" and not a warp.
//

#include "bots.h"

#include "bot_route.h"

#include "common/logging.h"
#include "common/utils.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/data/datasets/zones/settings/dataset.h"
#include "map/data/loader.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/status_effect.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bots
{

namespace
{

// 0x05e_maprect.cpp: a player must be within 40 yalms of the line origin.
constexpr float kLineRange = 40.0f;
// Walk up to the line. The cross happens at kLineRange, so this is only the path target.
constexpr float kLineStand = 4.0f;
// MV design: a zone change counts as 10 seconds. Not measured.
constexpr float kZoneSeconds = 10.0f;
// pathfind.cpp kYalmsPerSecondPerSpeed. BotPathOwner then doubles it, except city courtesy under PATH_GUARD.
constexpr float kYalmsPerSpeed = 1.0f / 17.0f;
constexpr float kSameHop = 2.0f;
constexpr int   kFilesPerPlan = 2;
constexpr int   kExpandPerPlan = 48;
// 0x01a_action.cpp talks within 6 yalms. A real player that close is a crowd, so the detour is skipped.
constexpr float kCrowd = 6.0f;
// A menu that never opens. The same 30 seconds goTo uses for a zone change.
constexpr auto kTouchWait = std::chrono::seconds(30);

using ZoneSettingsDataset = xi::data::datasets::zones::settings::Dataset;

struct Edge
{
    uint32      lineId{};
    std::string tag;
    xi::ZoneId  from{};
    xi::ZoneId  to{};
    position_t  origin{};
    position_t  destination{};
};

struct Search
{
    uint16                 start{};
    uint16                 goal{};
    std::vector<float>     dist;
    std::vector<int32>     via;
    std::vector<uint16>    prev;
    std::vector<position_t> entry;
    std::vector<uint8>     settled;
};

enum class PlanResult : uint8
{
    Pending = 0,
    None,
    Over,
    Ready,
    Same,
};

enum class TouchPhase : uint8
{
    None = 0,
    Going,
    Waiting,
    Done,
};

// One registration for the hop in `at`. The scan runs when the phase is None, then not again until the hop changes.
struct Touch
{
    TouchPhase        phase{TouchPhase::None};
    std::size_t       at{};
    bool              guide{};
    bool              noted{};
    uint32            npcId{};
    uint16            targid{};
    uint8             index{};
    uint8             bit{};
    uint8             set{};
    bool              held{};
    bool              menu{};
    timer::time_point talked{};
    location_t        home{};
    bool              wasZoning{};
};

struct Walk
{
    bool                   used{};
    xi::ZoneId             goal{};
    std::vector<uint32>    hops;
    std::size_t            at{};
    timer::time_point      started{};
    bool                   announced{};
    bool                   replanned{};
    bool                   hadFailure{};
    position_t             failedAt{};
    uint8                  refusals{};
    bool                   backing{};
    std::unique_ptr<Search> search;
    Touch                  touch{};
};

struct ZoneHop
{
    xi::ZoneId        zone{};
    timer::time_point when{};
};

struct ZoneGuard
{
    std::vector<ZoneHop> hops;
    timer::time_point    holdUntil{};
    bool                 logged{};
};

std::vector<Edge>                 gEdges;
std::vector<std::vector<uint32>>  gExits;
std::vector<uint8>                gLoaded;
std::map<uint32, Walk>            gWalks;
std::map<uint32, ZoneGuard>       gZoneGuards;
timer::time_point                 gSlotTick{};
uint32                            gPlans{};
timer::time_point                 gPlanUntil{};

enum class Cross : uint8
{
    Went = 0,
    No,
    Held,
};

auto tagOf(const uint32 id) -> std::string
{
    std::string tag(4, '\0');
    for (int i = 0; i < 4; ++i)
    {
        tag[static_cast<std::size_t>(i)] = static_cast<char>((id >> (8 * i)) & 0xFF);
    }
    return tag;
}

// Mog-house tags enter or leave a mog house. They are not travel edges. 0x05e_maprect.cpp:165-168.
auto isMog(const std::string_view tag) -> bool
{
    return tag.size() >= 3 && (tag.substr(0, 3) == "zmr" || tag.substr(0, 3) == "zms");
}

auto zoneIndex(const xi::ZoneId zone) -> int
{
    const auto id = static_cast<uint16>(zone);
    if (id >= MAX_ZONEID)
    {
        return -1;
    }
    return static_cast<int>(id);
}

auto zoneLabel(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("zone {}", static_cast<uint16>(zone));
}

void ensureStore()
{
    if (gLoaded.size() == MAX_ZONEID)
    {
        return;
    }
    gLoaded.assign(MAX_ZONEID, 0);
    gExits.assign(MAX_ZONEID, {});
}

// One zone's outbound lines. Same-zone lines are omitted. The file is the one LoadZoneLines reads.
void loadZone(const uint16 id)
{
    ensureStore();
    if (id >= MAX_ZONEID || gLoaded[id] != 0)
    {
        return;
    }
    gLoaded[id] = 1;

    const auto zone     = static_cast<xi::ZoneId>(id);
    const auto settings = xi::data::loadZoneFile<ZoneSettingsDataset>(zone);
    if (!settings)
    {
        return;
    }
    for (const auto& line : settings->ZoneLines)
    {
        const auto tag = tagOf(line.Id);
        if (tag.size() != 4 || isMog(tag) || line.DestinationZone == zone)
        {
            continue;
        }
        if (zoneIndex(line.DestinationZone) < 0)
        {
            continue;
        }
        Edge edge;
        edge.lineId      = line.Id;
        edge.tag         = tag;
        edge.from        = zone;
        edge.to          = line.DestinationZone;
        edge.origin      = line.Origin;
        edge.destination = line.Destination;
        gExits[id].push_back(static_cast<uint32>(gEdges.size()));
        gEdges.push_back(std::move(edge));
    }
}

auto yalmsPerSecond(const CCharEntity* PChar) -> float
{
    const float raw = PChar != nullptr ? static_cast<float>(PChar->GetSpeed()) : 0.0f;
    // moveToward's owner reports twice GetSpeed. Courtesy near a player stays inside PATH_GUARD.
    const float speed = raw > 0.0f ? raw * 2.0f : 80.0f;
    return speed * kYalmsPerSpeed;
}

// Straight line, not the navmesh. The mesh query is the one guardWalk does for the hop being walked.
// A full pair matrix for every line does not fit the plan budget.
auto walkSeconds(const CCharEntity* PChar, const position_t& from, const position_t& to) -> float
{
    const float speed = yalmsPerSecond(PChar);
    if (speed <= 0.0f)
    {
        return kZoneSeconds;
    }
    return distance(from, to, true) / speed;
}

auto rentalChocobo(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->StatusEffectContainer == nullptr)
    {
        return false;
    }
    const auto* effect = PChar->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::Mounted);
    return effect != nullptr && effect->GetPower() == static_cast<uint16>(xi::Mount::Chocobo) && effect->GetSubPower() == 0;
}

auto takePlanSlot(const timer::time_point tick) -> bool
{
    const auto now = timer::now();
    if (gSlotTick != tick)
    {
        gSlotTick   = tick;
        gPlans      = 0;
        gPlanUntil  = now + std::chrono::milliseconds(movePlanMs());
    }
    if (gPlans >= movePlansPerTick() || now >= gPlanUntil)
    {
        return false;
    }
    ++gPlans;
    return true;
}

auto failRoute(const uint32 id, const std::string_view name, const std::string_view why) -> RouteMove
{
    ShowInfoFmt("bots: {} route failed: {}", name, why);
    gWalks.erase(id);
    return RouteMove::Failed;
}

void beginSearch(Walk& walk, CCharEntity* PChar)
{
    auto search     = std::make_unique<Search>();
    search->start   = static_cast<uint16>(PChar->getZone());
    search->goal    = static_cast<uint16>(walk.goal);
    const auto wide = static_cast<std::size_t>(MAX_ZONEID);
    search->dist.assign(wide, std::numeric_limits<float>::infinity());
    search->via.assign(wide, -1);
    search->prev.assign(wide, 0);
    search->entry.assign(wide, position_t{});
    search->settled.assign(wide, 0);
    if (search->start < MAX_ZONEID)
    {
        search->dist[search->start]  = 0.0f;
        search->entry[search->start] = PChar->loc.p;
    }
    walk.search = std::move(search);
}

void resetTouch(Walk& walk)
{
    walk.touch = Touch{};
}

auto installHops(Walk& walk, std::vector<uint32> hops, const timer::time_point tick) -> PlanResult
{
    if (walk.hadFailure && !hops.empty() && hops.front() < gEdges.size() && distance(gEdges[hops.front()].origin, walk.failedAt, true) <= kSameHop)
    {
        walk.search.reset();
        return PlanResult::Same;
    }
    walk.hadFailure = false;
    walk.hops       = std::move(hops);
    walk.at         = 0;
    walk.announced  = false;
    walk.refusals   = 0;
    walk.backing    = false;
    // A stuck replan keeps the clock. A homepoint clears it before the new search.
    if (walk.started == timer::time_point{})
    {
        walk.started = tick;
    }
    walk.search.reset();
    resetTouch(walk);
    return PlanResult::Ready;
}

auto resume(Walk& walk, CCharEntity* PChar, const timer::time_point tick) -> PlanResult
{
    if (!walk.search)
    {
        return PlanResult::None;
    }
    if (!takePlanSlot(tick))
    {
        return PlanResult::Pending;
    }

    const bool rental = rentalChocobo(PChar);
    const auto cap    = static_cast<float>(moveHopMinutes()) * 60.0f;
    int        loads  = 0;
    int        steps  = 0;
    // Copied out before installHops drops the search.
    std::vector<uint32> rev;
    bool                found = false;
    bool                over  = false;
    bool                none  = false;

    while (steps < kExpandPerPlan && walk.search)
    {
        if (timer::now() >= gPlanUntil)
        {
            return PlanResult::Pending;
        }
        auto& search = *walk.search;
        int   best     = -1;
        float bestCost = std::numeric_limits<float>::infinity();
        for (uint16 i = 0; i < MAX_ZONEID; ++i)
        {
            if (search.settled[i] != 0 || !(search.dist[i] < bestCost))
            {
                continue;
            }
            best     = static_cast<int>(i);
            bestCost = search.dist[i];
        }
        if (best < 0)
        {
            none = true;
            break;
        }
        const auto u = static_cast<uint16>(best);
        if (u == search.goal)
        {
            if (search.dist[u] > cap)
            {
                over = true;
                break;
            }
            uint16 at = u;
            for (int n = 0; n < 64 && at != search.start; ++n)
            {
                const auto edge = search.via[at];
                if (edge < 0 || static_cast<std::size_t>(edge) >= gEdges.size())
                {
                    none = true;
                    break;
                }
                rev.push_back(static_cast<uint32>(edge));
                at = search.prev[at];
            }
            if (none || at != search.start || rev.empty())
            {
                none = true;
            }
            else
            {
                found = true;
            }
            break;
        }

        if (gLoaded.size() != MAX_ZONEID || gLoaded[u] == 0)
        {
            if (loads >= kFilesPerPlan || timer::now() >= gPlanUntil)
            {
                return PlanResult::Pending;
            }
            loadZone(u);
            ++loads;
        }
        search.settled[u] = 1;
        std::vector<uint32> exits;
        if (u < gExits.size())
        {
            exits = gExits[u];
        }
        for (const auto ei : exits)
        {
            if (ei >= gEdges.size())
            {
                continue;
            }
            const auto& edge = gEdges[ei];
            const auto  v    = zoneIndex(edge.to);
            if (v < 0 || search.settled[static_cast<std::size_t>(v)] != 0)
            {
                continue;
            }
            if (rental && !zoneutils::CanZoneUseMisc(edge.to, xi::ZoneMisc::Mount))
            {
                continue;
            }
            const float next = search.dist[u] + walkSeconds(PChar, search.entry[u], edge.origin) + kZoneSeconds;
            if (next < search.dist[static_cast<std::size_t>(v)])
            {
                search.dist[static_cast<std::size_t>(v)]  = next;
                search.via[static_cast<std::size_t>(v)]   = static_cast<int32>(ei);
                search.prev[static_cast<std::size_t>(v)]  = u;
                search.entry[static_cast<std::size_t>(v)] = edge.destination;
            }
        }
        ++steps;
    }
    if (none)
    {
        walk.search.reset();
        return PlanResult::None;
    }
    if (over)
    {
        walk.search.reset();
        return PlanResult::Over;
    }
    if (found)
    {
        std::reverse(rev.begin(), rev.end());
        return installHops(walk, std::move(rev), tick);
    }
    return PlanResult::Pending;
}

auto replan(const uint32 id, const std::string_view name, const position_t& at) -> RouteMove
{
    const auto it = gWalks.find(id);
    if (it == gWalks.end())
    {
        return RouteMove::Failed;
    }
    auto& walk = it->second;
    if (walk.replanned)
    {
        return failRoute(id, name, "same hop");
    }
    walk.replanned  = true;
    walk.hadFailure = true;
    walk.failedAt   = at;
    walk.hops.clear();
    walk.at        = 0;
    walk.announced = false;
    walk.refusals  = 0;
    walk.backing   = false;
    walk.search.reset();
    resetTouch(walk);
    ShowInfoFmt("bots: {} route replanned", name);
    return RouteMove::Moving;
}

void stand(CCharEntity* PChar)
{
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

void stepBack(CCharEntity* PChar, const position_t& origin, const timer::time_point tick, const std::string_view what)
{
    float dx  = PChar->loc.p.x - origin.x;
    float dz  = PChar->loc.p.z - origin.z;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len < 0.5f)
    {
        dx = 1.0f;
        dz = 0.0f;
    }
    else
    {
        dx /= len;
        dz /= len;
    }
    position_t back = PChar->loc.p;
    back.x += dx * 8.0f;
    back.z += dz * 8.0f;
    const auto label = what.empty() ? std::string_view("a zone line") : what;
    const auto goal  = guardWalk(PChar, back, kLineStand, tick, label);
    if (goal)
    {
        moveToward(PChar, *goal, kLineStand, tick);
    }
}

// Fifth different destination in 30 seconds holds the bot for 60. The line matches the travel guard.
auto zoneLoopBlocked(CCharEntity* PChar, const xi::ZoneId dest) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->getZone() == dest)
    {
        return false;
    }
    const auto now   = timer::now();
    auto&      guard = gZoneGuards[PChar->id];
    if (guard.holdUntil != timer::time_point{})
    {
        if (now < guard.holdUntil)
        {
            return true;
        }
        guard.hops.clear();
        guard.holdUntil = {};
        guard.logged    = false;
    }
    const auto window = std::chrono::seconds(30);
    std::erase_if(guard.hops, [&](const ZoneHop& hop) { return now - hop.when > window; });
    guard.hops.push_back(ZoneHop{ dest, now });
    if (guard.hops.size() <= 4)
    {
        return false;
    }
    if (!guard.logged)
    {
        std::string zones;
        for (const auto& hop : guard.hops)
        {
            const auto name = zoneLabel(hop.zone);
            if (zones == name || zones.ends_with(", " + name) || zones.find(", " + name + ",") != std::string::npos)
            {
                continue;
            }
            if (!zones.empty())
            {
                zones += ", ";
            }
            zones += name;
        }
        ShowInfoFmt("bots: {} zone loop ({})", PChar->getName(), zones);
        guard.logged = true;
    }
    guard.holdUntil = now + std::chrono::seconds(60);
    return true;
}

auto tryCross(CCharEntity* PChar, const Edge& hop) -> Cross
{
    if (PChar->loc.zone == nullptr)
    {
        return Cross::No;
    }
    if (PChar->m_PMonstrosity != nullptr)
    {
        ShowInfoFmt("bots: {} zone line {} refused (monstrosity)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    auto* line = PChar->loc.zone->GetZoneLine(hop.lineId);
    if (line == nullptr || line->destinationZoneId != hop.to)
    {
        ShowInfoFmt("bots: {} zone line {} refused (missing)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (zoneutils::GetZoneIPP(hop.to) == 0)
    {
        ShowInfoFmt("bots: {} zone line {} refused (closed)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (zoneutils::IsZoneAtPlayerCap(hop.to, PChar->m_GMlevel > 0))
    {
        ShowInfoFmt("bots: {} zone line {} refused (full)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (rentalChocobo(PChar) && !zoneutils::CanZoneUseMisc(hop.to, xi::ZoneMisc::Mount))
    {
        ShowInfoFmt("bots: {} zone line {} refused (mounted)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (zoneLoopBlocked(PChar, hop.to))
    {
        return Cross::Held;
    }

    // The same fields GP_CLI_COMMAND_MAPRECT writes on a normal line. A bot has no client to send that packet.
    stand(PChar);
    PChar->ClearTrusts();
    PChar->status              = xi::Status::Disappear;
    PChar->loc.boundary        = 0;
    PChar->loc.destination     = line->destinationZoneId;
    PChar->loc.p               = line->nextSpawnPosition();
    PChar->requestedZoneChange = true;
    charutils::SavePrevZoneLineID(PChar, line->zoneLineId);
    if (PChar->shouldPetPersistThroughZoning())
    {
        PChar->setPetZoningInfo();
    }
    return Cross::Went;
}

auto paused(const CCharEntity* PChar) -> bool
{
    if (PChar->isDead())
    {
        return true;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return true;
    }
    return PChar->GetBattleTarget() != nullptr;
}

struct CrystalRow
{
    uint16 zone;
    uint8  local;
    uint8  index;
};

struct GuideRow
{
    uint16 zone;
    uint8  bit;
    uint8  set;
};

// zone, HomePoint#N, hpIndex. Built from the zone scripts' hpIndex. 67 is omitted.
constexpr CrystalRow kCrystals[] = {
    { 5, 1, 76 },
    { 5, 2, 77 },
    { 5, 3, 78 },
    { 5, 4, 79 },
    { 5, 5, 80 },
    { 7, 1, 81 },
    { 10, 1, 82 },
    { 12, 1, 83 },
    { 25, 1, 117 },
    { 26, 1, 64 },
    { 26, 2, 120 },
    { 26, 3, 121 },
    { 29, 1, 73 },
    { 30, 1, 84 },
    { 33, 1, 85 },
    { 33, 2, 86 },
    { 33, 3, 87 },
    { 34, 1, 88 },
    { 35, 1, 89 },
    { 50, 1, 65 },
    { 50, 2, 106 },
    { 50, 3, 107 },
    { 50, 4, 108 },
    { 52, 1, 74 },
    { 53, 1, 66 },
    { 61, 1, 90 },
    { 79, 1, 75 },
    { 80, 1, 68 },
    { 87, 1, 69 },
    { 94, 1, 70 },
    { 113, 1, 91 },
    { 126, 1, 114 },
    { 130, 1, 59 },
    { 130, 2, 60 },
    { 130, 3, 61 },
    { 130, 4, 62 },
    { 130, 5, 63 },
    { 137, 1, 111 },
    { 142, 1, 52 },
    { 143, 1, 53 },
    { 145, 1, 54 },
    { 153, 1, 92 },
    { 155, 1, 113 },
    { 158, 1, 71 },
    { 160, 1, 57 },
    { 160, 2, 93 },
    { 162, 1, 58 },
    { 169, 1, 115 },
    { 178, 1, 72 },
    { 204, 1, 55 },
    { 204, 2, 94 },
    { 205, 1, 95 },
    { 208, 1, 56 },
    { 208, 2, 96 },
    { 230, 1, 0 },
    { 230, 2, 1 },
    { 230, 3, 2 },
    { 230, 4, 97 },
    { 231, 1, 3 },
    { 231, 2, 4 },
    { 231, 3, 5 },
    { 231, 4, 98 },
    { 232, 1, 6 },
    { 232, 2, 7 },
    { 232, 3, 8 },
    { 234, 1, 9 },
    { 234, 2, 10 },
    { 234, 3, 99 },
    { 235, 1, 11 },
    { 235, 2, 12 },
    { 235, 3, 13 },
    { 235, 4, 100 },
    { 236, 1, 14 },
    { 236, 2, 15 },
    { 236, 3, 101 },
    { 237, 1, 16 },
    { 237, 2, 102 },
    { 238, 1, 17 },
    { 238, 2, 18 },
    { 238, 3, 103 },
    { 238, 4, 118 },
    { 239, 1, 19 },
    { 239, 2, 20 },
    { 239, 3, 21 },
    { 240, 1, 22 },
    { 240, 2, 23 },
    { 240, 3, 24 },
    { 241, 1, 25 },
    { 241, 2, 26 },
    { 241, 3, 27 },
    { 241, 4, 28 },
    { 241, 5, 119 },
    { 243, 1, 29 },
    { 243, 2, 30 },
    { 243, 3, 31 },
    { 244, 1, 32 },
    { 244, 2, 33 },
    { 244, 3, 34 },
    { 245, 1, 35 },
    { 245, 2, 36 },
    { 246, 1, 37 },
    { 246, 2, 38 },
    { 247, 1, 42 },
    { 247, 2, 105 },
    { 248, 1, 43 },
    { 249, 1, 40 },
    { 250, 1, 39 },
    { 252, 1, 41 },
    { 252, 2, 104 },
    { 256, 1, 44 },
    { 256, 2, 109 },
    { 257, 1, 45 },
    { 257, 2, 110 },
    { 261, 1, 46 },
    { 262, 1, 47 },
    { 263, 1, 49 },
    { 265, 1, 48 },
    { 266, 1, 50 },
    { 267, 1, 51 },
    { 276, 1, 116 },
    { 281, 1, 112 },
};

// zone, bit (groupIndex - 1), set (group - 1). survival_guide_map.lua.
constexpr GuideRow kGuides[] = {
    { 2, 23, 1 },
    { 4, 24, 1 },
    { 11, 18, 0 },
    { 24, 16, 0 },
    { 25, 25, 1 },
    { 26, 19, 2 },
    { 27, 26, 1 },
    { 28, 27, 1 },
    { 50, 20, 2 },
    { 51, 28, 1 },
    { 53, 21, 2 },
    { 54, 26, 2 },
    { 62, 27, 2 },
    { 65, 29, 1 },
    { 68, 30, 1 },
    { 79, 25, 2 },
    { 80, 22, 2 },
    { 81, 31, 1 },
    { 82, 0, 2 },
    { 83, 1, 2 },
    { 84, 2, 2 },
    { 87, 23, 2 },
    { 88, 3, 2 },
    { 89, 4, 2 },
    { 90, 5, 2 },
    { 91, 6, 2 },
    { 94, 24, 2 },
    { 95, 7, 2 },
    { 96, 8, 2 },
    { 97, 9, 2 },
    { 98, 10, 2 },
    { 100, 0, 0 },
    { 102, 28, 0 },
    { 103, 1, 0 },
    { 104, 2, 0 },
    { 105, 29, 0 },
    { 106, 3, 0 },
    { 108, 30, 0 },
    { 109, 4, 0 },
    { 110, 31, 0 },
    { 111, 7, 0 },
    { 112, 8, 0 },
    { 113, 13, 0 },
    { 114, 12, 0 },
    { 115, 5, 0 },
    { 117, 0, 1 },
    { 118, 6, 0 },
    { 119, 10, 0 },
    { 120, 1, 1 },
    { 121, 11, 0 },
    { 122, 15, 1 },
    { 123, 14, 0 },
    { 124, 15, 0 },
    { 125, 16, 1 },
    { 126, 9, 0 },
    { 127, 28, 2 },
    { 128, 30, 2 },
    { 130, 17, 0 },
    { 136, 11, 2 },
    { 138, 12, 2 },
    { 141, 2, 1 },
    { 147, 3, 1 },
    { 149, 4, 1 },
    { 151, 5, 1 },
    { 154, 29, 2 },
    { 159, 17, 1 },
    { 161, 6, 1 },
    { 164, 13, 2 },
    { 166, 7, 1 },
    { 167, 19, 0 },
    { 169, 20, 0 },
    { 171, 14, 2 },
    { 172, 0, 3 },
    { 173, 18, 1 },
    { 174, 19, 1 },
    { 175, 15, 2 },
    { 176, 20, 1 },
    { 184, 8, 1 },
    { 190, 9, 1 },
    { 191, 10, 1 },
    { 192, 11, 1 },
    { 193, 12, 1 },
    { 195, 21, 0 },
    { 196, 13, 1 },
    { 197, 22, 0 },
    { 198, 14, 1 },
    { 200, 23, 0 },
    { 205, 31, 2 },
    { 212, 21, 1 },
    { 213, 22, 1 },
    { 231, 24, 0 },
    { 234, 25, 0 },
    { 240, 26, 0 },
    { 243, 27, 0 },
    { 247, 18, 2 },
    { 250, 16, 2 },
    { 252, 17, 2 },
    { 257, 1, 3 },
};


auto crystalIndex(const uint16 zone, const int local) -> int
{
    if (local <= 0 || local > 255)
    {
        return -1;
    }
    const auto number = static_cast<uint8>(local);
    for (const auto& row : kCrystals)
    {
        if (row.zone == zone && row.local == number)
        {
            return row.index;
        }
    }
    return -1;
}

auto guideRow(const uint16 zone) -> const GuideRow*
{
    for (const auto& row : kGuides)
    {
        if (row.zone == zone)
        {
            return &row;
        }
    }
    return nullptr;
}

// "HomePoint#3" -> 3. Anything else is not a crystal. The script name is the NPC's internal name.
auto homeNumber(const std::string& name) -> int
{
    if (name.compare(0, 10, "HomePoint#") != 0)
    {
        return -1;
    }
    int number = 0;
    for (std::size_t i = 10; i < name.size(); ++i)
    {
        const auto c = static_cast<unsigned char>(name[i]);
        if (c < '0' || c > '9')
        {
            return -1;
        }
        number = number * 10 + static_cast<int>(c - '0');
    }
    return number > 0 ? number : -1;
}

auto holdsBit(const uint32 access[4], const uint8 bit, const uint8 set) -> bool
{
    if (set > 3 || bit > 31)
    {
        return true;
    }
    return (access[set] & (1u << bit)) != 0;
}

auto sameHome(const location_t& saved, const location_t& now) -> bool
{
    return saved.destination == now.destination && saved.p.x == now.p.x && saved.p.y == now.p.y && saved.p.z == now.p.z &&
           saved.p.rotation == now.p.rotation;
}

// A real player, not another bot. Dead and vanished characters are not standing on the crystal.
auto crowded(CCharEntity* PChar, const position_t& at) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return true;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (near || other == nullptr || other == PChar || isPoolChar(other->id) || other->isDead() || other->status != xi::Status::Normal)
        {
            return;
        }
        if (distance(other->loc.p, at) <= kCrowd)
        {
            near = true;
        }
    });
    return near;
}

void sendTouchTalk(Bot& bot, PacketSystem& packets, const CBaseEntity* PNpc)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = PNpc->id;
    action->ActIndex = PNpc->targid;
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Talk;
    send(bot, packets, *packet);
}

// Option 0. scripts/globals/homepoint.lua selection.SET_HOMEPOINT is 1 and TELEPORT is 2.
// onEventFinish ignores every other choice, so the death homepoint is left alone and goToHP does not run.
void declineTouchMenu(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar->currentEvent == nullptr || !PChar->isInEvent())
    {
        return;
    }
    const auto* target = PChar->currentEvent->targetEntity;
    auto        packet = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto*       end    = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo      = target != nullptr ? target->id : PChar->id;
    end->ActIndex      = target != nullptr ? target->targid : PChar->targid;
    end->EndPara       = 0;
    end->Mode          = static_cast<uint16_t>(GP_CLI_COMMAND_EVENTEND_MODE::End);
    end->EventNum      = static_cast<uint16_t>(PChar->getZone());
    end->EventPara     = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

void noteTouch(CCharEntity* PChar, Touch& touch, const bool registered)
{
    if (touch.noted)
    {
        return;
    }
    touch.noted = true;
    if (registered)
    {
        if (touch.guide)
        {
            ShowInfoFmt("bots: {} registers survival guide in {}", PChar->getName(), zoneLabel(PChar->getZone()));
        }
        else
        {
            ShowInfoFmt("bots: {} registers home point {} in {}", PChar->getName(), touch.index, zoneLabel(PChar->getZone()));
        }
    }
    if (!sameHome(touch.home, PChar->profile.home_point))
    {
        ShowInfoFmt("bots: {} home point changed", PChar->getName());
    }
    if (!touch.wasZoning && PChar->requestedZoneChange)
    {
        ShowInfoFmt("bots: {} warped from the home point", PChar->getName());
    }
}

auto touchBits(const CCharEntity* PChar, const Touch& touch) -> const uint32*
{
    return touch.guide ? PChar->teleport.survival.access : PChar->teleport.homepoint.access;
}

// Once per hop. A Home Point inside the cap wins over a guide, so a city walk spends its one detour on the crystal.
// The guide is chosen when no unregistered crystal fits. The extra time is a straight line, same as the hop estimate.
void chooseTouch(Walk& walk, CCharEntity* PChar, const Edge& hop)
{
    walk.touch.phase = TouchPhase::Done;
    if (PChar->loc.zone == nullptr)
    {
        return;
    }
    const auto  zone = static_cast<uint16>(PChar->getZone());
    const float cap  = static_cast<float>(moveDetourMinutes()) * 60.0f;
    const auto* PGuide = guideRow(zone);

    struct Best
    {
        bool   ok{};
        float  extra{};
        uint32 id{};
        uint16 targid{};
        uint8  index{};
        uint8  bit{};
        uint8  set{};
    };
    Best crystal;
    Best guide;

    PChar->loc.zone->ForEachNpc([&](CNpcEntity* PNpc) {
        if (PNpc == nullptr || PNpc->status != xi::Status::Normal || PNpc->contentDisabled() || PNpc->PAI == nullptr || !PNpc->PAI->IsSpawned())
        {
            return;
        }
        const auto& name = PNpc->getName();
        const auto  local = homeNumber(name);
        const bool  isGuide = name == "Survival_Guide";
        if (local < 0 && !isGuide)
        {
            return;
        }
        uint8 index = 0;
        uint8 bit   = 0;
        uint8 set   = 0;
        if (local >= 0)
        {
            const auto found = crystalIndex(zone, local);
            if (found < 0)
            {
                return;
            }
            index = static_cast<uint8>(found);
            bit   = static_cast<uint8>(index % 32);
            set   = static_cast<uint8>(index / 32);
            if (holdsBit(PChar->teleport.homepoint.access, bit, set))
            {
                return;
            }
        }
        else
        {
            if (PGuide == nullptr || holdsBit(PChar->teleport.survival.access, PGuide->bit, PGuide->set))
            {
                return;
            }
            bit = PGuide->bit;
            set = PGuide->set;
        }
        if (crowded(PChar, PNpc->loc.p))
        {
            return;
        }
        const float extra = walkSeconds(PChar, PChar->loc.p, PNpc->loc.p) + walkSeconds(PChar, PNpc->loc.p, hop.origin) -
                            walkSeconds(PChar, PChar->loc.p, hop.origin);
        if (extra > cap)
        {
            return;
        }
        auto& best = local >= 0 ? crystal : guide;
        if (best.ok && extra >= best.extra)
        {
            return;
        }
        best.ok      = true;
        best.extra   = extra;
        best.id      = PNpc->id;
        best.targid  = PNpc->targid;
        best.index   = index;
        best.bit     = bit;
        best.set     = set;
    });

    const Best* picked = crystal.ok ? &crystal : (guide.ok ? &guide : nullptr);
    if (picked == nullptr)
    {
        return;
    }
    walk.touch.phase  = TouchPhase::Going;
    walk.touch.guide  = !crystal.ok;
    walk.touch.npcId  = picked->id;
    walk.touch.targid = picked->targid;
    walk.touch.index  = picked->index;
    walk.touch.bit    = picked->bit;
    walk.touch.set    = picked->set;
}

// True while this tick belongs to the detour. A give-up or a missed menu returns false and the hop continues.
auto detour(Walk& walk, CCharEntity* PChar, Bot* bot, PacketSystem* packets, const Edge& hop, const timer::time_point tick) -> bool
{
    if (walk.touch.at != walk.at)
    {
        const auto hopAt = walk.at;
        walk.touch       = Touch{};
        walk.touch.at    = hopAt;
    }
    if (walk.touch.phase == TouchPhase::None)
    {
        if (!moveTouchOn() || bot == nullptr || packets == nullptr)
        {
            walk.touch.phase = TouchPhase::Done;
        }
        else
        {
            chooseTouch(walk, PChar, hop);
        }
    }
    if (walk.touch.phase == TouchPhase::Done || bot == nullptr || packets == nullptr)
    {
        return false;
    }

    auto* PNpc = dynamic_cast<CNpcEntity*>(PChar->GetEntity(walk.touch.targid, TYPE_NPC));
    if (PNpc == nullptr || PNpc->id != walk.touch.npcId)
    {
        walk.touch.phase = TouchPhase::Done;
        return false;
    }

    const auto* access = touchBits(PChar, walk.touch);
    if (walk.touch.phase == TouchPhase::Waiting)
    {
        // The menu has to be closed before the home-point check. Option 0 is what closes it.
        if (PChar->isInEvent())
        {
            declineTouchMenu(*bot, *packets, PChar);
            if (PChar->isInEvent())
            {
                if (walk.touch.talked != timer::time_point{} && tick - walk.touch.talked >= kTouchWait)
                {
                    walk.touch.phase = TouchPhase::Done;
                    return false;
                }
                stand(PChar);
                return true;
            }
        }
        // The menu is closed. Log a registration only when this talk set the bit.
        const bool registered = !walk.touch.held && holdsBit(access, walk.touch.bit, walk.touch.set);
        if (registered || walk.touch.menu)
        {
            noteTouch(PChar, walk.touch, registered);
            walk.touch.phase = TouchPhase::Done;
            return false;
        }
        if (walk.touch.talked != timer::time_point{} && tick - walk.touch.talked >= kTouchWait)
        {
            walk.touch.phase = TouchPhase::Done;
            return false;
        }
        stand(PChar);
        return true;
    }

    if (crowded(PChar, PNpc->loc.p))
    {
        walk.touch.phase = TouchPhase::Done;
        return false;
    }
    if (distance(PChar->loc.p, PNpc->loc.p) > kCrowd)
    {
        const auto label = walk.touch.guide ? std::string_view("a survival guide") : std::string_view("a crystal");
        const auto goal  = guardWalk(PChar, PNpc->loc.p, kLineStand, tick, label);
        if (!goal)
        {
            walk.touch.phase = TouchPhase::Done;
            return false;
        }
        moveToward(PChar, *goal, kLineStand, tick);
        return true;
    }

    const bool had = holdsBit(access, walk.touch.bit, walk.touch.set);
    walk.touch.held      = had;
    walk.touch.home      = PChar->profile.home_point;
    walk.touch.wasZoning = PChar->requestedZoneChange;
    walk.touch.talked    = tick;
    sendTouchTalk(*bot, *packets, PNpc);
    const bool opened = PChar->isInEvent();
    walk.touch.menu   = opened;
    if (opened)
    {
        declineTouchMenu(*bot, *packets, PChar);
    }
    // Still inside the menu: stand. The next think's event hook answers option 0, then this hop notices the bit.
    if (PChar->isInEvent())
    {
        walk.touch.phase = TouchPhase::Waiting;
        stand(PChar);
        return true;
    }
    const bool registered = !had && holdsBit(touchBits(PChar, walk.touch), walk.touch.bit, walk.touch.set);
    if (registered || opened)
    {
        noteTouch(PChar, walk.touch, registered);
        walk.touch.phase = TouchPhase::Done;
        return false;
    }
    walk.touch.phase = TouchPhase::Waiting;
    stand(PChar);
    return true;
}

} // namespace

void dropRoute(const uint32 charId)
{
    gWalks.erase(charId);
}

auto routeTouchMenu(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->currentEvent == nullptr || PChar->currentEvent->targetEntity == nullptr)
    {
        return false;
    }
    const auto& name = PChar->currentEvent->targetEntity->getName();
    return name == "Survival_Guide" || name.compare(0, 10, "HomePoint#") == 0;
}

auto routeToZone(CCharEntity* PChar, const xi::ZoneId zone, const timer::time_point tick, const std::string_view what, Bot* bot, PacketSystem* packets) -> RouteMove
{
    if (PChar == nullptr)
    {
        return RouteMove::Failed;
    }
    if (PChar->loc.zone == nullptr)
    {
        return RouteMove::Moving;
    }
    if (PChar->getZone() == zone)
    {
        dropRoute(PChar->id);
        return RouteMove::Arrived;
    }
    if (paused(PChar))
    {
        return RouteMove::Moving;
    }

    auto& walk = gWalks[PChar->id];
    if (!walk.used || walk.goal != zone)
    {
        walk       = Walk{};
        walk.used  = true;
        walk.goal  = zone;
    }

    const auto cap = std::chrono::minutes(static_cast<std::chrono::minutes::rep>(moveHopMinutes()));
    if (walk.started != timer::time_point{} && tick - walk.started >= cap)
    {
        return failRoute(PChar->id, PChar->getName(), "over the hop cap");
    }

    if (!walk.search && walk.hops.empty())
    {
        beginSearch(walk, PChar);
    }
    if (walk.search)
    {
        const auto result = resume(walk, PChar, tick);
        if (result == PlanResult::Pending)
        {
            return RouteMove::Moving;
        }
        if (result == PlanResult::Over)
        {
            return failRoute(PChar->id, PChar->getName(), "over the hop cap");
        }
        if (result == PlanResult::Same)
        {
            return failRoute(PChar->id, PChar->getName(), "same hop");
        }
        if (result == PlanResult::None)
        {
            return failRoute(PChar->id, PChar->getName(), "no zone line");
        }
    }

    if (walk.hops.empty())
    {
        return failRoute(PChar->id, PChar->getName(), "no zone line");
    }

    while (walk.at < walk.hops.size())
    {
        if (walk.hops[walk.at] >= gEdges.size())
        {
            return failRoute(PChar->id, PChar->getName(), "no zone line");
        }
        const Edge hop = gEdges[walk.hops[walk.at]];
        if (PChar->getZone() == hop.to)
        {
            ++walk.at;
            walk.announced = false;
            walk.refusals  = 0;
            walk.backing   = false;
            continue;
        }
        if (PChar->getZone() != hop.from)
        {
            // Homepoint, or a zone this plan did not enter. A new plan from here, not the stuck replan.
            walk.hops.clear();
            walk.at         = 0;
            walk.announced  = false;
            walk.refusals   = 0;
            walk.backing    = false;
            walk.started    = {};
            walk.replanned  = false;
            walk.hadFailure = false;
            walk.search.reset();
            resetTouch(walk);
            return RouteMove::Moving;
        }

        if (!walk.announced)
        {
            ShowInfoFmt("bots: {} walks to zone line {} toward {}", PChar->getName(), hop.tag, zoneLabel(hop.to));
            walk.announced = true;
            if (walk.started == timer::time_point{})
            {
                walk.started = tick;
            }
        }
        if (detour(walk, PChar, bot, packets, hop, tick))
        {
            return RouteMove::Moving;
        }
        if (walk.backing)
        {
            walk.backing = false;
        }

        if (distance(PChar->loc.p, hop.origin, true) <= kLineRange)
        {
            const auto cross = tryCross(PChar, hop);
            if (cross == Cross::Held)
            {
                stand(PChar);
                return RouteMove::Holding;
            }
            if (cross == Cross::No)
            {
                ++walk.refusals;
                if (walk.refusals >= 2)
                {
                    return replan(PChar->id, PChar->getName(), hop.origin);
                }
                walk.backing = true;
                stepBack(PChar, hop.origin, tick, what);
                return RouteMove::Moving;
            }
            // This process is about to lose the bot. The next map plans again from the arrival.
            if (splitMode() && !zoneLocal(hop.to))
            {
                gWalks.erase(PChar->id);
            }
            return RouteMove::Zoning;
        }

        const auto label = what.empty() ? std::string_view("a zone line") : what;
        const auto goal  = guardWalk(PChar, hop.origin, kLineStand, tick, label);
        if (!goal)
        {
            return replan(PChar->id, PChar->getName(), hop.origin);
        }
        moveToward(PChar, *goal, kLineStand, tick);
        return RouteMove::Moving;
    }

    return failRoute(PChar->id, PChar->getName(), "no zone line");
}

} // namespace bots
