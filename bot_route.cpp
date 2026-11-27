//
// Stage 1 of walking like a player: mission trips, and the hourglass crossing, use zone lines.
//
//   The zone graph is built the first time a plan needs a zone, from the same zone.yaml lines
//   LoadZoneLines stored. m_zoneLineList is private, so the list is not walked in place. The
//   cross itself uses the live line (GetZoneLine, nextSpawnPosition) and the fields 0x05E writes.
//   A failed walk does not call travel(). Warp, ship, and chocobo edges are not in this stage.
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

} // namespace

void dropRoute(const uint32 charId)
{
    gWalks.erase(charId);
}

auto routeToZone(CCharEntity* PChar, const xi::ZoneId zone, const timer::time_point tick, const std::string_view what) -> RouteMove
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
