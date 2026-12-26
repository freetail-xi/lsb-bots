//
// Bot movement: player run speed, standing on the ground, and where to stand in a fight.
//

#include "bots.h"
#include "bot_ground.h"
#include "bot_move_rules.h"
#include "bot_npc_reach.h"
#include "bot_stall.h"

#include "common/logging.h"
#include "common/utils.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/ai/helpers/pathfind/entity_path_owner.h"
#include "map/ai/helpers/pathfind/path_owner.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/navmesh/navmesh.h"
#include "map/alliance.h"
#include "map/party.h"
#include "map/ximesh/ximesh.h"
#include "map/zone.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <unordered_set>
#include <vector>

namespace bots
{

namespace
{

// The pathfinder's speed scale fits monsters; a player at the same speed value runs this much faster.
constexpr float kPlayerSpeedScale = 2.0f;

// FAST_WALK census: bots that ran fast this hour and the seconds they spent fast. Counters only.
constexpr auto               kFastCensusPeriod = std::chrono::hours(1);
constexpr auto               kFastStepCap      = std::chrono::seconds(2); // a gap longer than this is not counted as fast
std::unordered_set<uint32>   gFastBots;
double                       gFastSeconds{};

// FAST_WALK: a real player (not a pool character) in this bot's party or any party of its alliance.
// partyHoldsPlayer checks the party only; its other callers keep that.
auto realAllied(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto realIn = [](const CParty* PParty)
    {
        if (PParty == nullptr)
        {
            return false;
        }
        return std::ranges::any_of(PParty->members, [](const CBattleEntity* PMember)
                                   { return PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id); });
    };
    if (realIn(PChar->PParty))
    {
        return true;
    }
    if (const auto* PAlliance = PChar->PParty->m_PAlliance)
    {
        return std::ranges::any_of(PAlliance->partyList, realIn);
    }
    return false;
}

// Delegates to the normal entity owner, but reports a player's run speed.
// Within 5 yalms of a real player in a city, report walk speed (no 2x scale).
// FAST_WALK: on a route walk in a zone with no real player, a further 2x (bot_move_rules.h).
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
        return walkNearPlayer() ? speed : moverules::withFactor(scaled(speed), fastFactor());
    }
    auto updateSpeed(const bool run) -> uint8 override
    {
        if (walkNearPlayer())
        {
            return inner_.updateSpeed(false);
        }
        return moverules::withFactor(scaled(inner_.updateSpeed(run)), fastFactor());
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

    // FAST_WALK factor, cached for half a second like walkNearPlayer so baseSpeed and updateSpeed share one check.
    // Switch off: 1.0 without a lookup, and withFactor returns the old speed unchanged.
    auto fastFactor() const -> float
    {
        if (!fastWalkOn())
        {
            fast_ = false;
            fastChecked_ = timer::time_point{};
            return 1.0f;
        }
        const auto now   = timer::now();
        auto*      PChar = dynamic_cast<CCharEntity*>(entity_);
        // The cache holds only in the zone it was taken in: a bot that just zoned is checked at once, so it never
        // carries 2x into a zone where a real player stands by the line.
        const uint16 zone = PChar != nullptr && PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->getZone()) : 0;
        if (fastChecked_ != timer::time_point{} && zone == fastZone_ && now - fastChecked_ < std::chrono::milliseconds(500))
        {
            return fast_ ? moverules::kFastWalkScale : 1.0f;
        }
        // Census: the time since the last check counts as fast when the last check was fast.
        if (fast_ && PChar != nullptr && fastChecked_ != timer::time_point{})
        {
            gFastSeconds += std::chrono::duration<double>(std::min<timer::duration>(now - fastChecked_, kFastStepCap)).count();
        }
        fastChecked_ = now;
        fastZone_    = zone;
        fast_        = false;
        if (PChar == nullptr || PChar->loc.zone == nullptr)
        {
            return 1.0f;
        }
        // A route walk of the bot's own: no real player in its party or alliance (that is following a player), not a
        // deck wait.
        const bool routeWalk = routeWalking(PChar->id) && !routeDeckWait(PChar->id) && !realAllied(PChar);
        // Any non-pool character in the zone counts, GMs and Mog Houses included (realPlayerIds, built once a tick).
        const bool realInZone = !realPlayerIds(PChar->getZone()).empty();
        const bool mounted    = PChar->isMounted();
        const bool fighting   = PChar->GetBattleTarget() != nullptr || (PChar->PAI != nullptr && PChar->PAI->IsEngaged());
        fast_ = moverules::fastWalkFactor(true, routeWalk, realInZone, mounted, fighting) != 1.0f;
        if (fast_)
        {
            gFastBots.insert(PChar->id);
        }
        return fast_ ? moverules::kFastWalkScale : 1.0f;
    }

    CBaseEntity*                   entity_;
    pathfind::EntityPathOwner      inner_;
    mutable timer::time_point      slowChecked_{};
    mutable bool                   slow_{};
    mutable timer::time_point      fastChecked_{};
    mutable uint16                 fastZone_{};
    mutable bool                   fast_{};
};

// Floors near the path's own y. A downward ray can hit a lower floor when the
// bot is between decks (Jeuno, Bastok Markets). The closest floor to the path y wins, and a
// floor more than 6 yalms off is left alone so a bad probe cannot drop the bot through.
auto groundNearest(CZone* PZone, const position_t& pos) -> float
{
    const auto* mesh = PZone->xiMesh();
    if (mesh == nullptr)
    {
        return pos.y;
    }
    // A deferred sample must not be stored as the settled height.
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
    position_t        startAt{}; // where this walk began. FAR_PROBE's stuckat line only
    uint8             strikes{};
    bool              blocked{};
    position_t        blockedAt{};
    bool              pending{};
    std::string       result; // last path result: path, no path, stuck, off mesh
    uint32            watchId{};
    position_t        watchAt{};
    timer::time_point watchSince{};
    bool              npcGoal{}; // NPC_REACH_FIX: fitted is a stand beside an NPC, and arrival is measured from the goal itself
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

// acceptValid false: always the mesh's own point, height included, never the caller's.
auto snapPoint(CZone* PZone, position_t pos, const bool acceptValid = true) -> Snap
{
    const auto snap = snapToMesh(PZone, pos, MeshSnapOpt{
        .maxFlat     = kSnapWithin,
        .maxY        = 4.0f,
        .acceptValid = acceptValid,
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

    const float y = groundNearest(PChar->loc.zone, PChar->loc.p);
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

auto ringAround(CCharEntity* PChar, const position_t& around, const float reach) -> std::optional<position_t>
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return around;
    }

    const auto stood = crowdNear(PChar, around);
    auto*      mesh  = PChar->loc.zone->navMesh();
    const int  prefer = static_cast<int>(PChar->id % 8);
    std::optional<position_t> spare; // reach > 0: a free slot the mesh moved too far out, used when no other one serves
    for (int n = 0; n < 8; ++n)
    {
        const int   slot    = (prefer + n) % 8;
        const float radius  = npcreach::slotRadius(slot, reach);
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
        if (reach > 0.0f && !npcreach::slotServes(distance(spot, around), reach))
        {
            if (!spare)
            {
                spare = spot;
            }
            continue;
        }
        if (snapped)
        {
            ++gSnapped;
        }
        return spot;
    }
    return spare.value_or(around);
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

auto walkGaveUpOffMesh(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    return it != gWalks.end() && it->second.blocked && it->second.result == "off mesh";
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

namespace
{

// One FAST_WALK line an hour while the switch is on. Rides the 10-minute path census clock.
void noteFastCensus(const timer::time_point tick)
{
    static timer::time_point next{};
    if (!fastWalkOn())
    {
        next = timer::time_point{};
        gFastBots.clear();
        gFastSeconds = 0.0;
        return;
    }
    if (next == timer::time_point{})
    {
        next = tick + kFastCensusPeriod;
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + kFastCensusPeriod;
    ShowInfoFmt("bots: fastwalk hour: {} bots, {} bot-seconds fast", gFastBots.size(), static_cast<long long>(gFastSeconds));
    gFastBots.clear();
    gFastSeconds = 0.0;
}

} // namespace

void notePathCensus(const timer::time_point tick)
{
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
    noteFastCensus(tick);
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
            track.startAt = PChar->loc.p;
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

        track.npcGoal     = false;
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
            // Round the goal itself with the fix: that is what the caller measures from, and it can be 1.25 beside the NPC.
            const bool fix  = npcReachFixOn();
            const auto ring = fix && !npcreach::ringFits(within) ? std::optional<position_t>{ pos } : ringAround(PChar, fix ? pos : PNpc->loc.p, fix ? within : 0.0f);
            if (!ring)
            {
                // The ring's mesh query waits. Keep the walk and try the same stand next tick.
                track.snapWait = true;
                return { WalkTake::Later, pos, within };
            }
            fitted        = *ring;
            track.npcGoal = fix;
        }

        const auto before  = fitted;
        // A stand beside an NPC is stopped at from as near as 0.8. Its height has to be the mesh's: a path ends on the mesh, and
        // an end outside the stop is asked again every tick (moveToward). An NPC can stand 1.4 above or below it.
        const auto snapped = snapPoint(PChar->loc.zone, fitted, !track.npcGoal);
        if (snapped.later)
        {
            track.snapWait = true;
            return { WalkTake::Later, pos, within };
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
    // NPC_REACH_FIX: the caller waits to be `within` of the goal, not of the stand beside it. At the stand and still too far
    // out is not an arrival: the clock below runs and gives the walk up.
    const float stop    = track.npcGoal ? npcreach::stopAt(within, distance(track.fitted, pos)) : within;
    const bool  arrived = track.npcGoal ? distance(PChar->loc.p, pos) <= within : dist <= within;
    if (arrived)
    {
        track.since     = tick;
        track.startDist = dist;
        track.footAt    = PChar->loc.p;
        track.footHasPrev = false;
        track.strikes   = 0;
        return { WalkTake::Goal, track.fitted, stop };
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
            if (farProbeRuns(farProbeOn()))
            {
                // LINESTAND: the line above is the target. Before clearPath and before the result becomes "stuck".
                const auto at = [](const position_t& p) -> FarProbePoint
                {
                    return { "", p.x, p.y, p.z, false };
                };
                const auto* ai = PChar->PAI.get();
                // HOMEPOINT: does the mesh lead from here to the target, and does the path end at the bot's own feet?
                // Two searches per give-up. The raw search, not the walk's: the builder hides a gap at the end.
                const auto search = [&](const position_t& from, const position_t& to) -> StuckPath
                {
                    auto* mesh = PChar->loc.zone->navMesh();
                    if (mesh == nullptr)
                    {
                        return {};
                    }
                    pathbudget::Charge charge;
                    const auto         path = mesh->findPath(from, to, PChar->modelHitboxSize * 0.5f, AvoidLinks::No);
                    if (!path || path->points.empty())
                    {
                        return {};
                    }
                    return { true, path->isPartial, at(path->points.back().position) };
                };
                ShowInfoFmt("{}", stuckAtLine(PChar->getName(), track.what, zoneText(PChar),
                                              StuckAt{
                                                  .bot       = at(PChar->loc.p),
                                                  .target    = at(track.fitted),
                                                  .start     = at(track.startAt),
                                                  .path      = track.result,
                                                  .following = ai != nullptr && ai->PathFind != nullptr && ai->PathFind->IsFollowingPath(),
                                                  .engaged   = ai != nullptr && ai->IsEngaged(),
                                                  .probe     = {
                                                          .ran       = true,
                                                          .stop      = stop * 0.75f, // moveToward's own
                                                          .window    = distance(PChar->loc.p, track.footAt, true),
                                                          .speed     = static_cast<int>(PChar->GetSpeed()),
                                                          .animation = static_cast<int>(PChar->animation),
                                                          .event     = PChar->isInEvent(),
                                                          .ahead     = search(PChar->loc.p, track.fitted),
                                                          .back      = search(track.fitted, PChar->loc.p),
                                                  },
                                              }));
            }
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
    return { WalkTake::Goal, track.fitted, stop };
}

auto asideStep(CCharEntity* PChar, const timer::time_point tick) -> std::optional<position_t>
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->isDead())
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
