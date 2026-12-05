//
// Bot movement: player run speed, standing on the ground, and where to stand in a fight.
//

#include "bots.h"
#include "bot_ground.h"

#include "common/logging.h"
#include "common/utils.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/ai/helpers/pathfind/entity_path_owner.h"
#include "map/ai/helpers/pathfind/path_owner.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/party.h"
#include "map/ximesh/ximesh.h"
#include "map/zone.h"
#include "map/utils/zoneutils.h"

#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace bots
{

namespace
{

// The pathfinder's speed scale fits monsters; a player at the same speed value runs this much faster.
constexpr float kPlayerSpeedScale = 2.0f;

// Delegates to the normal entity owner, but reports a player's run speed.
// PATH_GUARD: within 5 yalms of a real player in a city, report walk speed (no 2x scale).
class BotPathOwner final : public pathfind::PathOwner
{
public:
    explicit BotPathOwner(CBaseEntity* entity)
    : entity_(entity)
    , inner_(entity)
    {
    }

    auto position() -> position_t& override { return inner_.position(); }
    auto position() const -> const position_t& override { return inner_.position(); }
    auto navMesh() -> NavMesh& override { return inner_.navMesh(); }
    auto markPositionDirty() -> void override { inner_.markPositionDirty(); }
    auto baseSpeed() const -> uint8 override
    {
        const auto speed = inner_.baseSpeed();
        return pathGuard() && walkNearPlayer() ? speed : scaled(speed);
    }
    auto updateSpeed(const bool run) -> uint8 override
    {
        if (pathGuard() && walkNearPlayer())
        {
            return inner_.updateSpeed(false);
        }
        return scaled(inner_.updateSpeed(run));
    }
    auto isMobEntity() const -> bool override { return false; }
    auto isRoaming() const -> bool override { return inner_.isRoaming(); }
    auto inWater() const -> bool override { return inner_.inWater(); }
    auto battleTargetPosition() const -> const position_t* override { return inner_.battleTargetPosition(); }
    auto onPathPoint() -> void override {}
    auto onPathComplete() -> void override {}
    auto name() const -> const std::string& override { return inner_.name(); }
    auto id() const -> uint32 override { return inner_.id(); }
    auto hitboxRadius() const -> float override { return inner_.hitboxRadius(); }

private:
    static auto scaled(const uint8 speed) -> uint8
    {
        return static_cast<uint8>(std::min(255.0f, speed * kPlayerSpeedScale));
    }

    // Cached for half a second so a follow tick does not scan the zone twice (baseSpeed and updateSpeed).
    auto walkNearPlayer() const -> bool
    {
        const auto now = timer::now();
        if (slowChecked_ != timer::time_point{} && now - slowChecked_ < std::chrono::milliseconds(500))
        {
            return slow_;
        }
        slowChecked_ = now;
        slow_        = false;

        auto* PChar = dynamic_cast<CCharEntity*>(entity_);
        if (PChar == nullptr || PChar->loc.zone == nullptr)
        {
            return false;
        }
        const auto type = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
        if ((type & static_cast<uint16>(xi::ZoneType::City)) == 0)
        {
            return false;
        }

        auto* PZone = zoneutils::GetZone(PChar->getZone());
        if (PZone == nullptr)
        {
            return false;
        }

        const auto& pos = PChar->loc.p;
        for (const auto id : realPlayerIds(PChar->getZone()))
        {
            const auto* POther = PZone->GetCharByID(id);
            if (POther == nullptr || POther == PChar || POther->inMogHouse())
            {
                continue;
            }
            if (distance(pos, POther->loc.p) < 5.0f)
            {
                slow_ = true;
                break;
            }
        }
        return slow_;
    }

    CBaseEntity*                   entity_;
    pathfind::EntityPathOwner      inner_;
    mutable timer::time_point      slowChecked_{};
    mutable bool                   slow_{};
};

// Height of the collision mesh's floor under pos (y grows downward), by bisecting a downward ray.
// S415 R10: bot_ground.h floorBisect runs the same bisection with the same answer, but first brackets the bot's own
// height (a path step leaves it on or next to the floor), so most probes are answered by a ray already cast.
auto groundBelow(CZone* PZone, const position_t& pos) -> float
{
    const auto* mesh = PZone->xiMesh();
    const float top  = pos.y - 1.5f;
    const float high = pos.y + 6.0f;

    if (mesh == nullptr)
    {
        return pos.y;
    }

    // Settle's floor sample is a repair: it runs when the budget is spent, and the time still counts.
    // Gating it used to record settledAt at the unsettled height and then skip this x/z forever.
    const auto blocked = [&](const float y)
    {
        pathbudget::Charge charge;
        return mesh->rayIntersect({ pos.x, top, pos.z }, { pos.x, y, pos.z });
    };
    return ground::floorBisect(top, high, pos.y, blocked, &ground::gMinute).value_or(pos.y);
}

// Floors near the path's own y. The downward ray in groundBelow can hit a lower floor when the
// bot is between decks (Jeuno, Bastok Markets). The closest floor to the path y wins, and a
// floor more than 6 yalms off is left alone so a bad probe cannot drop the bot through.
auto groundNearest(CZone* PZone, const position_t& pos) -> float
{
    const auto* mesh = PZone->xiMesh();
    if (mesh == nullptr)
    {
        return pos.y;
    }
    // Same repair as groundBelow: a deferred sample must not be stored as the settled height.
    // S415 R11: bot_ground.h nearestFloor asks the same four probes (y-8, y-4, y, y+2) with the same answer, but a
    // query already made answers the probes it covers, and a probe that cannot be closer is not made.
    const auto query = [&](const float probe) -> std::optional<float>
    {
        pathbudget::Charge charge;
        if (const auto hit = mesh->query(pos.x, probe, pos.z))
        {
            return hit->y;
        }
        return std::nullopt;
    };
    return ground::nearestFloor(pos.y, query, &ground::gMinute);
}

constexpr float kRingNear     = 1.25f; // a destination this close to an NPC is that NPC
constexpr float kRingMin      = 1.5f;
constexpr float kRingStep     = 0.5f; // 1.5, 2.0, 2.5, all inside the 3 yalm stand
constexpr float kSnapWithin   = 5.0f;
constexpr float kStuckGain    = 2.0f;
constexpr auto  kStuckWindow  = std::chrono::seconds(15);
constexpr auto  kAsideWatch   = std::chrono::seconds(3);
constexpr auto  kAsideHold    = std::chrono::seconds(3);
constexpr auto  kAsideCool    = std::chrono::seconds(8);
constexpr auto  kCensusPeriod = std::chrono::minutes(10);

struct WalkTrack
{
    position_t        requested{};
    position_t        fitted{};
    bool              has{};
    std::string       what;
    timer::time_point since{};
    timer::time_point touched{};
    float             startDist{};
    position_t        footAt{}; // where the bot was when this stuck window started
    position_t        footPrev{}; // where the window before it started, after a bend reset
    bool              footHasPrev{};
    uint8             strikes{};
    bool              blocked{};
    position_t        blockedAt{};
    bool              pending{};
    std::string       result; // last path result: path, no path, stuck, off mesh
    uint32            watchId{};
    position_t        watchAt{};
    timer::time_point watchSince{};
    bool              snapWait{}; // the ring or snap was deferred; retry it without counting a new walk
    bool              asideOn{};
    position_t        aside{};
    timer::time_point asideUntil{};
    timer::time_point asideCool{};
};

std::map<uint32, WalkTrack> gWalks;
int                         gWalksStarted{};
int                         gRepaths{};
int                         gGaveUp{};
int                         gSnapped{};

auto trackOf(const uint32 id) -> WalkTrack&
{
    return gWalks[id];
}

auto labelOf(const std::string_view what) -> std::string
{
    return what.empty() ? std::string("a spot") : std::string(what);
}

auto zoneText(CCharEntity* PChar) -> std::string
{
    if (PChar->loc.zone == nullptr)
    {
        return "somewhere";
    }
    return prettyName(PChar->loc.zone->getName());
}

auto sameFlat(const position_t& a, const position_t& b, const float within) -> bool
{
    return std::fabs(a.y - b.y) < 3.0f && distance(a, b, true) < within;
}

auto clearPath(CCharEntity* PChar) -> void
{
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

// On the mesh, or the nearest mesh point within 5 yalms and on this floor.
// later: the query waits. point empty and later false: the point should be dropped.
struct Snap
{
    bool                      later{ false };
    std::optional<position_t> point{};
};

auto snapPoint(CZone* PZone, position_t pos) -> Snap
{
    const auto snap = snapToMesh(PZone, pos, MeshSnapOpt{
        .maxFlat = kSnapWithin,
        .maxY    = 4.0f,
    });
    if (snap.take == MeshSnapTake::Later)
    {
        return { true, std::nullopt };
    }
    if (snap.take != MeshSnapTake::Point)
    {
        return {};
    }
    return { false, snap.point };
}

struct Stood
{
    position_t pos{};
    bool       player{};
};

auto crowdNear(CCharEntity* PChar, const position_t& around) -> std::vector<Stood>
{
    std::vector<Stood> stood;
    if (PChar->loc.zone == nullptr)
    {
        return stood;
    }
    PChar->loc.zone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (POther == nullptr || POther == PChar || POther->isDead() || POther->status == xi::Status::Disappear)
            {
                return;
            }
            if (!sameFlat(POther->loc.p, around, 4.5f))
            {
                return;
            }
            stood.push_back(Stood{ POther->loc.p, !isPoolChar(POther->id) && !POther->inMogHouse() });
        });
    return stood;
}

auto slotTaken(const std::vector<Stood>& stood, const position_t& spot) -> bool
{
    for (const auto& one : stood)
    {
        const float limit = one.player ? 1.0f : 1.3f;
        if (sameFlat(one.pos, spot, limit))
        {
            return true;
        }
    }
    return false;
}

} // namespace

auto makePathFind(CCharEntity* PChar) -> std::unique_ptr<CPathFind>
{
    return std::make_unique<CPathFind>(std::make_unique<BotPathOwner>(PChar));
}

// Puts the bot on the ground after it moves; other clients draw it at exactly the height it's given.
void settle(Bot& bot)
{
    tickprof::Span span(tickprof::Part::Settle);
    auto*          PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    // x and z can match the last settle while y is already NaN, or past the chars column. That used to skip the check.
    if (!charsPosOk(PChar->loc.p))
    {
        repairPosition(PChar, "ground");
        bot.settledAt = PChar->loc.p;
        return;
    }
    if (PChar->loc.p.x == bot.settledAt.x && PChar->loc.p.z == bot.settledAt.z)
    {
        return;
    }

    const float y = pathGuard() ? groundNearest(PChar->loc.zone, PChar->loc.p) : groundBelow(PChar->loc.zone, PChar->loc.p);
    position_t  next = PChar->loc.p;
    next.y           = y;
    if (!charsPosOk(next))
    {
        // The sampled height does not fit the column. repairPosition snaps to the navmesh, then the
        // last settled spot, and uses the home point only after those.
        PChar->loc.p.y = next.y;
        repairPosition(PChar, "ground");
    }
    else
    {
        PChar->loc.p.y = y;
    }
    bot.settledAt = PChar->loc.p;
    PChar->updatemask |= UPDATE_POS;
}

auto pathGuard() -> bool
{
    return settingOr<bool>("bots.PATH_GUARD", false);
}

auto ringAround(CCharEntity* PChar, const position_t& around) -> std::optional<position_t>
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return around;
    }

    const auto stood = crowdNear(PChar, around);
    auto*      mesh  = PChar->loc.zone->navMesh();
    const int  prefer = static_cast<int>(PChar->id % 8);
    for (int n = 0; n < 8; ++n)
    {
        const int   slot    = (prefer + n) % 8;
        const float radius  = kRingMin + static_cast<float>(slot % 3) * kRingStep;
        const float angle   = static_cast<float>(slot) * (2.0f * std::numbers::pi_v<float> / 8.0f);
        position_t  spot    = around;
        bool        snapped = false;
        spot.x += std::cos(angle) * radius;
        spot.z += std::sin(angle) * radius;

        if (mesh != nullptr && !mesh->validPosition(spot))
        {
            // spot.y is around.y: the copy only moves x and z. The input is not a chars column yet.
            const auto snap = snapToMesh(PChar->loc.zone, spot, MeshSnapOpt{
                .maxFlat     = kSnapWithin,
                .maxY        = 4.0f,
                .acceptValid = false,
                .checkIn     = false,
            });
            if (snap.take == MeshSnapTake::Later)
            {
                return std::nullopt;
            }
            if (snap.take != MeshSnapTake::Point)
            {
                continue;
            }
            spot    = snap.point;
            snapped = true;
        }
        if (slotTaken(stood, spot))
        {
            continue;
        }
        if (snapped)
        {
            ++gSnapped;
        }
        return spot;
    }
    return around;
}

auto takeStuck(const uint32 charId) -> bool
{
    auto& track = trackOf(charId);
    if (!track.pending)
    {
        return false;
    }
    track.pending = false;
    return true;
}

auto walkBlocked(const uint32 charId, const position_t& pos) -> bool
{
    const auto& track = trackOf(charId);
    return track.blocked && sameFlat(track.blockedAt, pos, 2.0f);
}

void notePathResult(const uint32 charId, const std::string_view what)
{
    auto& track = trackOf(charId);
    // A give-up already wrote the reason. A later query must not replace it while the walk stays blocked.
    if (track.blocked || track.result == what)
    {
        return;
    }
    track.result = std::string(what);
}

void clearPathResult(const uint32 charId)
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || it->second.blocked)
    {
        return;
    }
    it->second.result.clear();
}

auto pathDebug(const uint32 charId) -> std::string
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end())
    {
        return "idle";
    }
    const auto& track = it->second;
    if (track.blocked)
    {
        return fmt::format("gave up {} ({})", track.what, track.result.empty() ? std::string("stuck") : track.result);
    }
    if (!track.has)
    {
        return track.result.empty() ? std::string("idle") : track.result;
    }
    return fmt::format("to {}{}{}", track.what, track.strikes > 0 ? ", repath" : "",
                       track.result.empty() || track.result == "path" ? "" : fmt::format(", {}", track.result));
}

void clearStuck(const uint32 charId)
{
    auto& track    = trackOf(charId);
    track.blocked  = false;
    track.pending  = false;
    track.strikes  = 0;
    track.has      = false;
    track.snapWait = false;
    track.result.clear();
}

void forgetPathTrack(const uint32 charId)
{
    gWalks.erase(charId);
}

void notePathCensus(const timer::time_point tick)
{
    if (!pathGuard())
    {
        return;
    }
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + kCensusPeriod;
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + kCensusPeriod;
    ShowInfoFmt("bots: path: walks {}, repaths {}, gave up {}, snapped {}", gWalksStarted, gRepaths, gGaveUp, gSnapped);
    gWalksStarted = 0;
    gRepaths      = 0;
    gGaveUp       = 0;
    gSnapped      = 0;
}

// Stop when the walk should end: the origin, a point the mesh cannot reach, or a give-up.
// Later when the ring or snap waited. That is not a give-up: the walk stays, and point is the stand
// to keep moving toward. The query runs when the destination changes, or while a snap is still waiting.
auto guardWalk(CCharEntity* PChar, const position_t& pos, const float within, const timer::time_point tick, const std::string_view what) -> WalkPick
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return {};
    }

    auto& track = trackOf(PChar->id);
    if (track.blocked && sameFlat(track.blockedAt, pos, 2.0f))
    {
        return {};
    }
    if (track.blocked)
    {
        track.blocked  = false;
        track.strikes  = 0;
        track.has      = false;
        track.snapWait = false;
    }

    // A mob that steps, or a leader who shifts, is the same walk. A new errand is much further.
    const float shift = track.has ? distance(track.requested, pos, true) : 1.0e9f;
    const bool  fresh = !track.has || shift > 2.0f || std::fabs(track.requested.y - pos.y) > 3.0f;
    if (fresh || track.snapWait)
    {
        // A deferred snap is the same walk. Clearing has would reset strikes and count another start.
        const bool newWalk = fresh && (!track.has || shift > 8.0f);
        track.requested    = pos;
        track.what         = labelOf(what);
        track.has          = true;
        track.snapWait     = false;
        if (fresh)
        {
            track.since   = tick;
            track.touched = tick;
            track.footAt  = PChar->loc.p;
            track.footHasPrev = false;
        }
        if (newWalk)
        {
            track.strikes = 0;
            ++gWalksStarted;
        }

        if (pos.x == 0.0f && pos.z == 0.0f)
        {
            ShowInfoFmt("bots: {} drops the origin going to {} in {} at {:.1f},{:.1f},{:.1f}", PChar->getName(), track.what, zoneText(PChar), pos.x, pos.y, pos.z);
            track.blocked   = true;
            track.blockedAt = pos;
            track.pending   = true;
            track.result    = "off mesh";
            ++gGaveUp;
            clearPath(PChar);
            return {};
        }

        position_t fitted = pos;
        CNpcEntity* PNpc  = nullptr;
        float       best  = kRingNear;
        PChar->loc.zone->ForEachNpc(
            [&](CNpcEntity* POne)
            {
                if (POne == nullptr || POne->status != xi::Status::Normal || !sameFlat(POne->loc.p, pos, best))
                {
                    return;
                }
                const float flat = distance(POne->loc.p, pos, true);
                if (flat < best)
                {
                    best = flat;
                    PNpc = POne;
                }
            });
        if (PNpc != nullptr)
        {
            const auto ring = ringAround(PChar, PNpc->loc.p);
            if (!ring)
            {
                // The ring's mesh query waits. Keep the walk and try the same stand next tick.
                track.snapWait = true;
                return { WalkTake::Later, pos };
            }
            fitted = *ring;
        }

        const auto before  = fitted;
        const auto snapped = snapPoint(PChar->loc.zone, fitted);
        if (snapped.later)
        {
            track.snapWait = true;
            return { WalkTake::Later, pos };
        }
        if (snapped.point)
        {
            fitted = *snapped.point;
            if (distance(fitted, before) > 0.05f)
            {
                ++gSnapped;
            }
        }
        else
        {
            ShowInfoFmt("bots: {} drops a point off the mesh going to {} in {} at {:.1f},{:.1f},{:.1f}", PChar->getName(), track.what, zoneText(PChar), pos.x, pos.y, pos.z);
            track.blocked   = true;
            track.blockedAt = pos;
            track.pending   = true;
            track.result    = "off mesh";
            ++gGaveUp;
            clearPath(PChar);
            return {};
        }
        track.snapWait  = false;
        track.fitted    = fitted;
        track.startDist = distance(PChar->loc.p, fitted);
        track.since     = tick;
        track.footAt    = PChar->loc.p;
        track.footHasPrev = false;
    }
    else if (track.touched != timer::time_point{} && tick - track.touched > std::chrono::seconds(2))
    {
        // The walk was not asked for a moment (a talk, a cast, a step aside). That gap is not time spent stuck.
        track.since     = tick;
        track.startDist = distance(PChar->loc.p, track.fitted);
        track.footAt    = PChar->loc.p;
    }
    track.touched = tick;

    const float dist = distance(PChar->loc.p, track.fitted);
    if (dist <= within)
    {
        track.since     = tick;
        track.startDist = dist;
        track.footAt    = PChar->loc.p;
        track.footHasPrev = false;
        track.strikes   = 0;
        return { WalkTake::Goal, track.fitted };
    }

    const float gained = track.startDist - dist;
    if (gained >= kStuckGain)
    {
        track.startDist = dist;
        track.since     = tick;
        track.footAt    = PChar->loc.p;
        track.footHasPrev = false;
        track.strikes   = 0;
    }
    else if (track.since != timer::time_point{} && tick - track.since >= kStuckWindow)
    {
        // A road that bends walks away from the line for a while. Still moving on is not stuck.
        // Back toward where the last bend window started is pacing, and it does count as stuck.
        const float moved  = distance(PChar->loc.p, track.footAt, true);
        const bool  walkOn = moved >= 5.0f && (!track.footHasPrev || distance(PChar->loc.p, track.footPrev, true) > distance(track.footAt, track.footPrev, true));
        if (walkOn)
        {
            // startDist keeps the closest this walk has been, so coming back toward the line is not a new gain.
            track.startDist   = std::min(track.startDist, dist);
            track.since       = tick;
            track.footPrev    = track.footAt;
            track.footHasPrev = true;
            track.footAt      = PChar->loc.p;
            track.strikes     = 0;
        }
        else if (track.strikes == 0)
        {
            track.strikes   = 1;
            track.since     = tick;
            track.startDist = dist;
            track.footAt    = PChar->loc.p;
            ++gRepaths;
            clearPath(PChar);
        }
        else
        {
            ShowInfoFmt("bots: {} stuck going to {} in {} at {:.1f},{:.1f},{:.1f}", PChar->getName(), track.what, zoneText(PChar), track.fitted.x, track.fitted.y,
                        track.fitted.z);
            noteWalkTrouble(PChar->id, tick); // S415 R15: PARTY_LOCAL_FIRST reads it (recorded either way)
            track.blocked   = true;
            track.blockedAt = track.requested;
            track.pending   = true;
            track.strikes   = 0;
            track.result    = "stuck";
            ++gGaveUp;
            clearPath(PChar);
            return {};
        }
    }
    return { WalkTake::Goal, track.fitted };
}

auto asideStep(CCharEntity* PChar, const timer::time_point tick) -> std::optional<position_t>
{
    if (!pathGuard() || PChar == nullptr || PChar->loc.zone == nullptr || PChar->isDead())
    {
        return std::nullopt;
    }
    const auto type = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
    if ((type & static_cast<uint16>(xi::ZoneType::City)) == 0)
    {
        return std::nullopt;
    }

    auto& track = trackOf(PChar->id);
    if (track.asideOn)
    {
        if (tick >= track.asideUntil || distance(PChar->loc.p, track.aside) < 0.8f)
        {
            track.asideOn   = false;
            track.asideCool = tick + kAsideCool;
            return std::nullopt;
        }
        return track.aside;
    }
    if (tick < track.asideCool)
    {
        return std::nullopt;
    }

    CCharEntity* PPlayer = nullptr;
    float        best    = 2.0f;
    PChar->loc.zone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (POther == nullptr || POther == PChar || isPoolChar(POther->id) || POther->inMogHouse() || POther->isDead())
            {
                return;
            }
            if (!sameFlat(POther->loc.p, PChar->loc.p, best) || !facing(POther->loc.p, PChar->loc.p, 64))
            {
                return;
            }
            const float flat = distance(POther->loc.p, PChar->loc.p, true);
            if (flat < best)
            {
                best    = flat;
                PPlayer = POther;
            }
        });

    if (PPlayer == nullptr)
    {
        track.watchId = 0;
        return std::nullopt;
    }
    if (track.watchId != PPlayer->id || distance(PPlayer->loc.p, track.watchAt, true) > 0.4f)
    {
        track.watchId    = PPlayer->id;
        track.watchAt    = PPlayer->loc.p;
        track.watchSince = tick;
        return std::nullopt;
    }
    if (tick - track.watchSince < kAsideWatch)
    {
        return std::nullopt;
    }

    const auto stood = crowdNear(PChar, PChar->loc.p);
    for (const float offset : { 2.0f, -2.0f })
    {
        auto step = sidestepPosition(PChar->loc.p, PPlayer->loc.p, offset);
        step.y    = PChar->loc.p.y;
        const auto snapped = snapPoint(PChar->loc.zone, step);
        if (snapped.later)
        {
            return std::nullopt;
        }
        if (!snapped.point)
        {
            continue;
        }
        step = *snapped.point;
        if (slotTaken(stood, step) || distance(step, PPlayer->loc.p) < 1.0f)
        {
            continue;
        }
        track.aside      = step;
        track.asideOn    = true;
        track.asideUntil = tick + kAsideHold;
        track.watchId    = 0;
        return track.aside;
    }
    track.asideCool = tick + kAsideCool;
    track.watchId   = 0;
    return std::nullopt;
}

// Straight step used when a path query was deferred. Close, and the collision ray is clear.
constexpr float kStraightYalms = 12.0f;
constexpr float kLosHeight     = 2.0f;

auto navClosest(NavMesh* mesh, const position_t& pos, const bool required) -> NavClosest
{
    if (mesh == nullptr)
    {
        return {};
    }
    if (!required && !pathbudget::allow())
    {
        return { true, std::nullopt };
    }
    pathbudget::Charge charge;
    return { false, mesh->findClosestValidPoint(pos) };
}

auto snapToMesh(CZone* zone, const position_t& pos, const MeshSnapOpt& opt) -> MeshSnap
{
    if (opt.checkIn && !charsPosOk(pos))
    {
        return {};
    }
    auto* mesh = zone != nullptr ? zone->navMesh() : nullptr;
    // No mesh is the caller's point. A valid point is too, unless this caller always queries (town).
    if (mesh == nullptr || (opt.acceptValid && mesh->validPosition(pos)))
    {
        return { MeshSnapTake::Point, pos };
    }
    const auto near = navClosest(mesh, pos);
    if (near.later)
    {
        return { MeshSnapTake::Later, {} };
    }
    if (!near.point)
    {
        return {};
    }
    if (opt.checkOut && !charsPosOk(*near.point))
    {
        return {};
    }
    const float away = opt.flat ? distance(*near.point, pos, true) : distance(*near.point, pos);
    if (away > opt.maxFlat)
    {
        return {};
    }
    if (opt.limitY && std::fabs(near.point->y - pos.y) > opt.maxY)
    {
        return {};
    }
    auto snapped = *near.point;
    if (opt.keepRotation)
    {
        snapped.rotation = pos.rotation;
    }
    return { MeshSnapTake::Point, snapped };
}

auto navRay(const XiMesh* mesh, const Vector3& from, const Vector3& to, const bool required) -> NavRay
{
    if (mesh == nullptr)
    {
        return NavRay::Clear;
    }
    if (!required && !pathbudget::allow())
    {
        return NavRay::Later;
    }
    pathbudget::Charge charge;
    return mesh->rayIntersect(from, to) ? NavRay::Blocked : NavRay::Clear;
}

void stepStraightIfClose(CCharEntity* PChar, const position_t& pos)
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return;
    }
    if (distance(PChar->loc.p, pos) > kStraightYalms || !charsPosOk(pos))
    {
        return;
    }
    if (PChar->loc.zone != nullptr && PChar->loc.zone->xiMesh() != nullptr)
    {
        const auto src = Vector3{ PChar->loc.p.x, PChar->loc.p.y - kLosHeight, PChar->loc.p.z };
        const auto dst = Vector3{ pos.x, pos.y - kLosHeight, pos.z };
        // A few of these may run after the budget is spent. The rest wait, instead of one ray per deferred bot.
        if (!pathbudget::allowStraight() || navRay(PChar->loc.zone->xiMesh(), src, dst, true) != NavRay::Clear)
        {
            return;
        }
    }
    PChar->PAI->PathFind->StepTo(pos, true);
    repairPosition(PChar, "navmesh");
}

// Where to stand against PTarget. Whoever it's attacking tanks it from the front (no spot);
// everyone else spreads over its sides and back, melee at reach and casters at range.
// While the path budget is on, the spot is kept until the target moves more than 2 yalms, turns,
// or this bot's place among the flankers changes. Working the spot out is not a navmesh query.
constexpr float kCombatSpotMove = 2.0f;

auto combatSpot(CCharEntity* PChar, CBattleEntity* PTarget, const float range) -> std::optional<position_t>
{
    struct SpotCache
    {
        uint32            id{};
        position_t        at{};
        float             range{};
        bool              tanking{};
        uint8             rotation{};
        float             index{};
        float             count{};
        bool              has{};
        position_t        spot{};
        bool              filled{};
    };
    static std::map<uint32, SpotCache> spots;

    const bool tanking = PTarget->GetBattleTarget() == PChar;
    float      index   = 0.0f;
    float      count   = 0.0f;
    if (!tanking)
    {
        std::vector<const CBattleEntity*> flankers;
        if (PChar->PParty != nullptr)
        {
            for (const auto* PMember : PChar->PParty->members)
            {
                if (PMember->GetBattleTarget() == PTarget || PMember == PChar)
                {
                    if (PTarget->GetBattleTarget() != PMember)
                    {
                        flankers.push_back(PMember);
                    }
                }
            }
        }
        if (flankers.empty())
        {
            flankers.push_back(PChar);
        }
        index = static_cast<float>(std::ranges::find(flankers, PChar) - flankers.begin());
        count = static_cast<float>(flankers.size());
    }

    SpotCache* cache = nullptr;
    if (pathbudget::on)
    {
        cache = &spots[PChar->id];
        if (cache->filled && cache->id == PTarget->id && cache->tanking == tanking && std::fabs(cache->range - range) <= 0.5f &&
            distance(cache->at, PTarget->loc.p, true) <= kCombatSpotMove && cache->rotation == PTarget->loc.p.rotation && cache->index == index &&
            cache->count == count)
        {
            return cache->has ? std::optional<position_t>{ cache->spot } : std::nullopt;
        }
    }

    const auto remember = [&](const std::optional<position_t>& spot)
    {
        if (cache != nullptr)
        {
            cache->filled   = true;
            cache->id       = PTarget->id;
            cache->tanking  = tanking;
            cache->range    = range;
            cache->at       = PTarget->loc.p;
            cache->rotation = PTarget->loc.p.rotation;
            cache->index    = index;
            cache->count    = count;
            cache->has      = spot.has_value();
            if (spot)
            {
                cache->spot = *spot;
            }
        }
        return spot;
    };

    if (tanking)
    {
        return remember(std::nullopt);
    }

    // Centred behind, about 2 yalms apart along the arc, never past the sides.
    constexpr float pi      = std::numbers::pi_v<float>;
    float           spacing = std::max(2.0f / std::max(range, 1.0f), 0.5f);
    if (count > 1.0f && spacing * (count - 1.0f) > pi)
    {
        spacing = pi / (count - 1.0f);
    }
    const float angle = pi + (index - (count - 1.0f) / 2.0f) * spacing;

    return remember(nearPosition(PTarget->loc.p, range, angle));
}

} // namespace bots
