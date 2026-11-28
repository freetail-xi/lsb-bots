//
// Bot movement: player run speed, standing on the ground, and where to stand in a fight.
//

#include "bots.h"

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

        const auto& pos = PChar->loc.p;
        PChar->loc.zone->ForEachChar(
            [&](CCharEntity* POther)
            {
                if (slow_ || POther == nullptr || POther == PChar || isPoolChar(POther->id) || POther->inMogHouse())
                {
                    return;
                }
                if (distance(pos, POther->loc.p) < 5.0f)
                {
                    slow_ = true;
                }
            });
        return slow_;
    }

    CBaseEntity*                   entity_;
    pathfind::EntityPathOwner      inner_;
    mutable timer::time_point      slowChecked_{};
    mutable bool                   slow_{};
};

// Height of the collision mesh's floor under pos (y grows downward), by bisecting a downward ray.
auto groundBelow(CZone* PZone, const position_t& pos) -> float
{
    const auto* mesh = PZone->xiMesh();
    const float top  = pos.y - 1.5f;
    float       low  = top;
    float       high = pos.y + 6.0f;

    if (mesh == nullptr || !mesh->rayIntersect({ pos.x, top, pos.z }, { pos.x, high, pos.z }))
    {
        return pos.y;
    }

    for (int step = 0; step < 12; ++step)
    {
        const float mid = (low + high) / 2.0f;
        if (mesh->rayIntersect({ pos.x, top, pos.z }, { pos.x, mid, pos.z }))
        {
            high = mid;
        }
        else
        {
            low = mid;
        }
    }
    return high;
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

    float best    = pos.y;
    float bestGap = 6.0f;
    for (const float probe : { pos.y - 8.0f, pos.y - 4.0f, pos.y, pos.y + 2.0f })
    {
        if (const auto hit = mesh->query(pos.x, probe, pos.z))
        {
            const float gap = std::fabs(hit->y - pos.y);
            if (gap < bestGap)
            {
                bestGap = gap;
                best    = hit->y;
            }
        }
    }
    return best;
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
    uint8             strikes{};
    bool              blocked{};
    position_t        blockedAt{};
    bool              pending{};
    uint32            watchId{};
    position_t        watchAt{};
    timer::time_point watchSince{};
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

// On the mesh, or the nearest mesh point within 5 yalms and on this floor. Empty when it should be dropped.
auto snapPoint(CZone* PZone, position_t pos) -> std::optional<position_t>
{
    if (!charsPosOk(pos))
    {
        return std::nullopt;
    }
    auto* mesh = PZone != nullptr ? PZone->navMesh() : nullptr;
    if (mesh == nullptr || mesh->validPosition(pos))
    {
        return pos;
    }
    const auto near = mesh->findClosestValidPoint(pos);
    if (!near || !charsPosOk(*near) || distance(*near, pos) > kSnapWithin || std::fabs(near->y - pos.y) > 4.0f)
    {
        return std::nullopt;
    }
    auto snapped    = *near;
    snapped.rotation = pos.rotation;
    return snapped;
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
    auto* PChar = bot.entity();
    if (PChar->loc.zone == nullptr || (PChar->loc.p.x == bot.settledAt.x && PChar->loc.p.z == bot.settledAt.z))
    {
        return;
    }

    const float y = pathGuard() ? groundNearest(PChar->loc.zone, PChar->loc.p) : groundBelow(PChar->loc.zone, PChar->loc.p);
    position_t  next = PChar->loc.p;
    next.y           = y;
    if (!charsPosOk(next))
    {
        noteSavePosition(PChar->getName(), PChar->id, next, static_cast<uint16>(PChar->getZone()), "ground");
        const auto legalY = [](const float value) { return std::isfinite(value) && std::fabs(value) <= 9999.999f; };
        // A mesh point in this zone, then the wander anchor from zone entry. The profile home point
        // is another zone's height unless that point is in the zone the bot is standing in.
        std::optional<float> grounded;
        if (const auto* mesh = PChar->loc.zone->navMesh(); mesh != nullptr)
        {
            position_t query = PChar->loc.p;
            if (!legalY(query.y))
            {
                query.y = 0.0f;
            }
            if (const auto near = mesh->findClosestValidPoint(query); near && legalY(near->y))
            {
                grounded = near->y;
            }
        }
        if (!grounded && legalY(bot.home.y))
        {
            grounded = bot.home.y;
        }
        if (!grounded && PChar->profile.home_point.destination == PChar->getZone() && legalY(PChar->profile.home_point.p.y))
        {
            grounded = PChar->profile.home_point.p.y;
        }
        PChar->loc.p.y = grounded ? *grounded : 0.0f;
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

auto ringAround(CCharEntity* PChar, const position_t& around) -> position_t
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
            const auto near = mesh->findClosestValidPoint(spot);
            if (!near || !charsPosOk(*near) || distance(*near, spot) > kSnapWithin || std::fabs(near->y - around.y) > 4.0f)
            {
                continue;
            }
            spot          = *near;
            spot.rotation = around.rotation;
            snapped       = true;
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

void clearStuck(const uint32 charId)
{
    auto& track    = trackOf(charId);
    track.blocked  = false;
    track.pending  = false;
    track.strikes  = 0;
    track.has      = false;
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

// Empty when the walk should stop: the origin, a point the mesh cannot reach, or a give-up.
// The navmesh query and the NPC scan run when the destination changes, not on every tick.
auto guardWalk(CCharEntity* PChar, const position_t& pos, const float within, const timer::time_point tick, const std::string_view what) -> std::optional<position_t>
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return std::nullopt;
    }

    auto& track = trackOf(PChar->id);
    if (track.blocked && sameFlat(track.blockedAt, pos, 2.0f))
    {
        return std::nullopt;
    }
    if (track.blocked)
    {
        track.blocked = false;
        track.strikes = 0;
        track.has     = false;
    }

    // A mob that steps, or a leader who shifts, is the same walk. A new errand is much further.
    const float shift = track.has ? distance(track.requested, pos, true) : 1.0e9f;
    const bool  fresh = !track.has || shift > 2.0f || std::fabs(track.requested.y - pos.y) > 3.0f;
    if (fresh)
    {
        const bool newWalk = !track.has || shift > 8.0f;
        track.requested    = pos;
        track.what         = labelOf(what);
        track.has          = true;
        track.since        = tick;
        track.touched      = tick;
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
            ++gGaveUp;
            clearPath(PChar);
            return std::nullopt;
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
            fitted = ringAround(PChar, PNpc->loc.p);
        }

        const auto before = fitted;
        if (const auto snapped = snapPoint(PChar->loc.zone, fitted))
        {
            fitted = *snapped;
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
            ++gGaveUp;
            clearPath(PChar);
            return std::nullopt;
        }
        track.fitted    = fitted;
        track.startDist = distance(PChar->loc.p, fitted);
        track.since     = tick;
    }
    else if (track.touched != timer::time_point{} && tick - track.touched > std::chrono::seconds(2))
    {
        // The walk was not asked for a moment (a talk, a cast, a step aside). That gap is not time spent stuck.
        track.since     = tick;
        track.startDist = distance(PChar->loc.p, track.fitted);
    }
    track.touched = tick;

    const float dist = distance(PChar->loc.p, track.fitted);
    if (dist <= within)
    {
        track.since     = tick;
        track.startDist = dist;
        track.strikes   = 0;
        return track.fitted;
    }

    const float gained = track.startDist - dist;
    if (gained >= kStuckGain)
    {
        track.startDist = dist;
        track.since     = tick;
        track.strikes   = 0;
    }
    else if (track.since != timer::time_point{} && tick - track.since >= kStuckWindow)
    {
        if (track.strikes == 0)
        {
            track.strikes   = 1;
            track.since     = tick;
            track.startDist = dist;
            ++gRepaths;
            clearPath(PChar);
        }
        else
        {
            ShowInfoFmt("bots: {} stuck going to {} in {} at {:.1f},{:.1f},{:.1f}", PChar->getName(), track.what, zoneText(PChar), track.fitted.x, track.fitted.y,
                        track.fitted.z);
            track.blocked   = true;
            track.blockedAt = track.requested;
            track.pending   = true;
            track.strikes   = 0;
            ++gGaveUp;
            clearPath(PChar);
            return std::nullopt;
        }
    }
    return track.fitted;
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
        if (const auto snapped = snapPoint(PChar->loc.zone, step))
        {
            step = *snapped;
        }
        else
        {
            continue;
        }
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

// Where to stand against PTarget. Whoever it's attacking tanks it from the front (no spot);
// everyone else spreads over its sides and back, melee at reach and casters at range.
auto combatSpot(CCharEntity* PChar, CBattleEntity* PTarget, const float range) -> std::optional<position_t>
{
    if (PTarget->GetBattleTarget() == PChar)
    {
        return std::nullopt;
    }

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

    const auto index = static_cast<float>(std::ranges::find(flankers, PChar) - flankers.begin());
    const auto count = static_cast<float>(flankers.size());

    // Centred behind, about 2 yalms apart along the arc, never past the sides.
    constexpr float pi      = std::numbers::pi_v<float>;
    float           spacing = std::max(2.0f / std::max(range, 1.0f), 0.5f);
    if (count > 1.0f && spacing * (count - 1.0f) > pi)
    {
        spacing = pi / (count - 1.0f);
    }
    const float angle = pi + (index - (count - 1.0f) / 2.0f) * spacing;

    return nearPosition(PTarget->loc.p, range, angle);
}

} // namespace bots
