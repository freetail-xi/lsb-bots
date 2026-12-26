#pragma once

// FAR_ROAD_BRIDGES. A far plan that dies at a known break in the road walks the gap.
// No server types: tests/farbridge_test.cc compiles this header alone.
// The crossing is the collision-mesh floor along the line, sampled every 2 yalms. A row whose floor
// leaves the band, or steps more than 1.5 between samples, is refused. The walk uses those samples.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

struct RoadVec
{
    float x{};
    float y{};
    float z{};
};

// line: the zone line on the `to` side of the gap. back is null when the gap is not walked in reverse.
struct RoadBridge
{
    std::uint16_t zone{};
    const char*   zoneName{};
    const char*   line{};
    const char*   back{};
    RoadVec       from{};
    RoadVec       to{};
    float         maxStep{};
};

// Meriphataud Mountains. from is the link-2 findPath end the live partials die on (-276.9, -13.5, 171.0).
// to is the lowland end of aim -> basin. z3b0 is not a row: those partials start at the Sauromugue landing,
// and the log does not show one ending at `to`.
inline constexpr std::uint16_t kRoadBridgeMeriph = 119;
inline constexpr float         kRoadBridgeNear   = 40.0f;
inline constexpr float         kRoadBridgeAt     = 0.5f; // on the mesh vertex, not a yalm short of it
inline constexpr float         kRoadPassed       = 1.5f; // an intermediate sample this close is already behind the bot
inline constexpr float         kRoadTriggerDy    = 3.0f; // |dy| as well as the 40-yalm flat distance
inline constexpr float         kRoadSample       = 2.0f; // ground samples along the line
inline constexpr float         kRoadFloorBand    = 3.0f; // a floor counts when it sits within this of the line's y
inline constexpr float         kRoadStepDy       = 1.5f; // a bigger step between neighbouring floors is a wall or a drop
inline constexpr float         kRoadCorridor     = 6.0f; // still on the sampled line; farther is not a new straight path
inline constexpr std::int64_t  kRoadBridgeMs     = 60'000;
inline constexpr int           kRoadBridgeSteps  = 256;
inline constexpr std::int64_t  kRoadGroundHourMs = 3'600'000;

inline constexpr RoadBridge kRoadBridges[] = {
    {
        .zone     = kRoadBridgeMeriph,
        .zoneName = "Meriphataud Mountains",
        .line     = "z3b2",
        .back     = nullptr,
        .from     = { -276.9f, -13.5f, 171.0f },
        .to       = { -262.6f, -14.1f, 266.8f },
        .maxStep  = 4.0f,
    },
};

constexpr auto roadSame(const char* a, const char* b) -> bool
{
    if (a == nullptr || b == nullptr)
    {
        return a == b;
    }
    while (*a != '\0' && *a == *b)
    {
        ++a;
        ++b;
    }
    return *a == *b;
}

static_assert(sizeof(kRoadBridges) / sizeof(kRoadBridges[0]) == 1);
static_assert(kRoadBridges[0].zone == kRoadBridgeMeriph);
static_assert(roadSame(kRoadBridges[0].line, "z3b2"));
static_assert(kRoadBridges[0].back == nullptr);
static_assert(kRoadBridges[0].maxStep == 4.0f);
static_assert(kRoadBridges[0].from.x == -276.9f);
static_assert(kRoadBridges[0].from.z == 171.0f);

constexpr float kRoadBridgeDx = kRoadBridges[0].to.x - kRoadBridges[0].from.x;
constexpr float kRoadBridgeDz = kRoadBridges[0].to.z - kRoadBridges[0].from.z;
constexpr float kRoadBridgeDy = kRoadBridges[0].to.y - kRoadBridges[0].from.y;
static_assert(kRoadBridgeDx * kRoadBridgeDx + kRoadBridgeDz * kRoadBridgeDz > 80.0f * 80.0f);
static_assert(kRoadBridgeDx * kRoadBridgeDx + kRoadBridgeDz * kRoadBridgeDz < 120.0f * 120.0f);
static_assert(kRoadBridgeDy > -1.0f && kRoadBridgeDy < 1.0f);

// Meriphataud's gap has no floor. The hourly dry-run scan skips it only while FAR_VIAS is on.
// Switch off: the row is scanned, and the bridge-ground line is logged as before.
inline constexpr auto roadBridgeDryRun(const std::uint16_t zone, const bool viasOn) -> bool
{
    if (!viasOn)
    {
        return true;
    }
    return zone != kRoadBridgeMeriph;
}

inline constexpr auto roadBridgeCount() -> std::size_t
{
    return sizeof(kRoadBridges) / sizeof(kRoadBridges[0]);
}

inline auto roadBridgeAt(const int index) -> const RoadBridge*
{
    if (index < 0 || static_cast<std::size_t>(index) >= roadBridgeCount())
    {
        return nullptr;
    }
    return &kRoadBridges[static_cast<std::size_t>(index)];
}

inline auto roadBridgeFlat(const float ax, const float az, const float bx, const float bz) -> float
{
    const float dx = ax - bx;
    const float dz = az - bz;
    return std::sqrt(dx * dx + dz * dz);
}

inline auto roadBridgeSpan(const RoadVec& a, const RoadVec& b) -> float
{
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The row whose forward line is `line`.
inline auto roadBridgeFor(const std::uint16_t zone, const std::string_view line) -> const RoadBridge*
{
    for (const auto& row : kRoadBridges)
    {
        if (row.zone == zone && row.line != nullptr && line == row.line)
        {
            return &row;
        }
    }
    return nullptr;
}

inline auto roadBridgeBack(const std::uint16_t zone, const std::string_view line) -> const RoadBridge*
{
    for (const auto& row : kRoadBridges)
    {
        if (row.zone == zone && row.back != nullptr && line == row.back)
        {
            return &row;
        }
    }
    return nullptr;
}

enum class RoadBridgeWay : std::uint8_t
{
    None = 0,
    Forward,
    Reverse,
};

// Mouth: still on the mesh, walking to the edge. Crossing: the sampled line. Retreat: back along it.
enum class RoadBridgePhase : std::uint8_t
{
    Mouth = 0,
    Crossing,
    Retreat,
};

struct RoadBridgePick
{
    const RoadBridge* row{};
    RoadBridgeWay     way{ RoadBridgeWay::None };
    int               index{ -1 };
};

// Switch off: None. Forward: this line's row, the partial end within 40 yalms and 3 y of `from`.
// Reverse: this line is the row's back line, and the partial end is within 40 yalms and 3 y of `to`.
inline auto roadBridgePick(const std::uint16_t zone, const std::string_view line, const float endX, const float endY, const float endZ, const bool on) -> RoadBridgePick
{
    if (!on)
    {
        return {};
    }
    for (std::size_t i = 0; i < roadBridgeCount(); ++i)
    {
        const auto& row = kRoadBridges[i];
        if (row.zone != zone || row.line == nullptr || line != row.line)
        {
            continue;
        }
        if (roadBridgeFlat(endX, endZ, row.from.x, row.from.z) <= kRoadBridgeNear && std::fabs(endY - row.from.y) <= kRoadTriggerDy)
        {
            return RoadBridgePick{ &row, RoadBridgeWay::Forward, static_cast<int>(i) };
        }
    }
    for (std::size_t i = 0; i < roadBridgeCount(); ++i)
    {
        const auto& row = kRoadBridges[i];
        if (row.zone != zone || row.back == nullptr || line != row.back)
        {
            continue;
        }
        if (roadBridgeFlat(endX, endZ, row.to.x, row.to.z) <= kRoadBridgeNear && std::fabs(endY - row.to.y) <= kRoadTriggerDy)
        {
            return RoadBridgePick{ &row, RoadBridgeWay::Reverse, static_cast<int>(i) };
        }
    }
    return {};
}

// What planFarRoute does with a partial that picked a row. Dry: log the ground, do not walk.
enum class RoadArm : std::uint8_t
{
    No = 0,
    Walk,
    Dry,
};

inline auto roadBridgePlan(const RoadBridgePick& pick, const bool groundOk, const bool dryRun) -> RoadArm
{
    if (pick.way == RoadBridgeWay::None || pick.row == nullptr || !groundOk)
    {
        return RoadArm::No;
    }
    if (dryRun)
    {
        return RoadArm::Dry;
    }
    return RoadArm::Walk;
}

// On the mesh vertex: within 0.5 yalms flat, and not floating outside the floor band.
inline auto roadBridgeArrived(const RoadVec& at, const RoadVec& dest) -> bool
{
    return roadBridgeFlat(at.x, at.z, dest.x, dest.z) <= kRoadBridgeAt && std::fabs(at.y - dest.y) <= kRoadFloorBand;
}

inline auto roadBridgePassed(const RoadVec& at, const RoadVec& dest) -> bool
{
    return roadBridgeFlat(at.x, at.z, dest.x, dest.z) <= kRoadPassed;
}

// Points from `from` to `to`, not including `from`. The last point is `to`. Each segment is at most maxStep.
// y is a straight blend of the two ends. Empty when the span is 0, not finite, or the split would pass the cap.
inline auto roadBridgeSteps(const RoadVec& from, const RoadVec& to, const float maxStep) -> std::vector<RoadVec>
{
    std::vector<RoadVec> out;
    if (!(maxStep > 0.0f) || !std::isfinite(maxStep))
    {
        return out;
    }
    const double dx   = static_cast<double>(to.x) - static_cast<double>(from.x);
    const double dy   = static_cast<double>(to.y) - static_cast<double>(from.y);
    const double dz   = static_cast<double>(to.z) - static_cast<double>(from.z);
    const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double cap  = static_cast<double>(maxStep) * static_cast<double>(kRoadBridgeSteps);
    if (!(dist > 0.0) || !std::isfinite(dist) || dist > cap)
    {
        return out;
    }
    const auto pieces = static_cast<std::size_t>(std::ceil(dist / static_cast<double>(maxStep)));
    if (pieces == 0 || pieces > static_cast<std::size_t>(kRoadBridgeSteps))
    {
        return out;
    }
    out.reserve(pieces);
    for (std::size_t i = 1; i <= pieces; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(pieces);
        RoadVec      pt;
        pt.x = static_cast<float>(static_cast<double>(from.x) + dx * t);
        pt.y = static_cast<float>(static_cast<double>(from.y) + dy * t);
        pt.z = static_cast<float>(static_cast<double>(from.z) + dz * t);
        out.push_back(pt);
    }
    out.back() = to;
    return out;
}

// The path was cleared. next is the first of [issuedBegin, issuedEnd) the bot has not reached.
// Standing on a point moves next past it. A point the bot is already beyond is not issued again.
// next never runs past issuedEnd, and it does not jump to a point the bot has not reached.
inline auto roadBridgeNextAfterClear(const std::vector<RoadVec>& pts, const std::size_t issuedBegin, const std::size_t issuedEnd, const RoadVec& pos) -> std::size_t
{
    if (pts.empty() || issuedBegin >= pts.size())
    {
        return issuedBegin;
    }
    auto end = pts.size();
    if (issuedEnd < end)
    {
        end = issuedEnd;
    }
    if (issuedBegin >= end)
    {
        return issuedBegin;
    }
    std::size_t nearest = issuedBegin;
    auto        best    = roadBridgeFlat(pos.x, pos.z, pts[issuedBegin].x, pts[issuedBegin].z);
    for (std::size_t i = issuedBegin + 1; i < end; ++i)
    {
        const auto dist = roadBridgeFlat(pos.x, pos.z, pts[i].x, pts[i].z);
        if (dist < best)
        {
            best    = dist;
            nearest = i;
        }
    }
    if (roadBridgePassed(pos, pts[nearest]))
    {
        return nearest + 1;
    }
    if (nearest + 1 == end && nearest > issuedBegin)
    {
        const auto& prev = pts[nearest - 1];
        const auto& at   = pts[nearest];
        const double dx = static_cast<double>(at.x) - static_cast<double>(prev.x);
        const double dz = static_cast<double>(at.z) - static_cast<double>(prev.z);
        const double bx = static_cast<double>(pos.x) - static_cast<double>(at.x);
        const double bz = static_cast<double>(pos.z) - static_cast<double>(at.z);
        if (dx * bx + dz * bz > 0.0)
        {
            return end;
        }
    }
    return nearest;
}

// Samples run mouth -> land. The points walk from the nearest sample to the nearer end, along the samples.
inline auto roadBridgeRetreatPts(const std::vector<RoadVec>& samples, const RoadVec& pos) -> std::vector<RoadVec>
{
    std::vector<RoadVec> out;
    if (samples.empty())
    {
        return out;
    }
    std::size_t nearest = 0;
    auto        best    = roadBridgeFlat(pos.x, pos.z, samples[0].x, samples[0].z);
    for (std::size_t i = 1; i < samples.size(); ++i)
    {
        const auto dist = roadBridgeFlat(pos.x, pos.z, samples[i].x, samples[i].z);
        if (dist < best)
        {
            best    = dist;
            nearest = i;
        }
    }
    const auto toMouth = roadBridgeFlat(pos.x, pos.z, samples.front().x, samples.front().z);
    const auto toLand  = roadBridgeFlat(pos.x, pos.z, samples.back().x, samples.back().z);
    if (toMouth <= toLand)
    {
        for (std::size_t n = 0; n <= nearest; ++n)
        {
            out.push_back(samples[nearest - n]);
        }
        return out;
    }
    for (std::size_t i = nearest; i < samples.size(); ++i)
    {
        out.push_back(samples[i]);
    }
    return out;
}

// Flat distance from pos to the mouth-land segment. A bot past kRoadCorridor is off the sampled ground.
inline auto roadBridgeOffLine(const RoadVec& mouth, const RoadVec& land, const RoadVec& pos) -> float
{
    const double ax  = mouth.x;
    const double az  = mouth.z;
    const double bx  = land.x;
    const double bz  = land.z;
    const double px  = pos.x;
    const double pz  = pos.z;
    const double abx = bx - ax;
    const double abz = bz - az;
    const double ab2 = abx * abx + abz * abz;
    if (!(ab2 > 0.0) || !std::isfinite(ab2))
    {
        return roadBridgeFlat(pos.x, pos.z, mouth.x, mouth.z);
    }
    auto t = ((px - ax) * abx + (pz - az) * abz) / ab2;
    if (t < 0.0)
    {
        t = 0.0;
    }
    else if (t > 1.0)
    {
        t = 1.0;
    }
    const auto dx = px - (ax + abx * t);
    const auto dz = pz - (az + abz * t);
    return static_cast<float>(std::sqrt(dx * dx + dz * dz));
}

enum class RoadGroundWhy : std::uint8_t
{
    Ok = 0,
    NoFloor,
    Step,
    BadSpan,
};

// floors: the collision floor at each sample, mouth to land. Empty unless the whole line passed.
struct RoadGroundVerdict
{
    bool                 ok{ false };
    RoadGroundWhy        why{ RoadGroundWhy::BadSpan };
    bool                 haveFloor{ false };
    float                minFloor{ 0.0f };
    float                maxFloor{ 0.0f };
    float                worstStep{ 0.0f };
    float                failX{ 0.0f };
    float                failZ{ 0.0f };
    float                failDy{ 0.0f };
    std::vector<RoadVec> floors{};
};

// query(x, probeY, z) is XiMesh::query: the first floor at or below probeY (Y is negative-up), or none.
// The probe sits kRoadFloorBand above the line. A hit outside that band is no floor. Neighbours may not step by more than 1.5.
template <class Query>
auto roadGroundCheck(const RoadVec& from, const RoadVec& to, Query&& query) -> RoadGroundVerdict
{
    RoadGroundVerdict out;
    const double      dx   = static_cast<double>(to.x) - static_cast<double>(from.x);
    const double      dz   = static_cast<double>(to.z) - static_cast<double>(from.z);
    const double      flat = std::sqrt(dx * dx + dz * dz);
    if (!(flat > 0.0) || !std::isfinite(flat) || !std::isfinite(from.y) || !std::isfinite(to.y))
    {
        out.why = RoadGroundWhy::BadSpan;
        return out;
    }
    const auto spaces = static_cast<std::size_t>(std::ceil(flat / static_cast<double>(kRoadSample)));
    if (spaces == 0 || spaces > static_cast<std::size_t>(kRoadBridgeSteps))
    {
        out.why = RoadGroundWhy::BadSpan;
        return out;
    }
    const double dy    = static_cast<double>(to.y) - static_cast<double>(from.y);
    bool         have  = false;
    float        prev  = 0.0f;
    out.floors.reserve(spaces + 1);
    for (std::size_t i = 0; i <= spaces; ++i)
    {
        const double t      = static_cast<double>(i) / static_cast<double>(spaces);
        const auto   x      = static_cast<float>(static_cast<double>(from.x) + dx * t);
        const auto   z      = static_cast<float>(static_cast<double>(from.z) + dz * t);
        const auto   lineY  = static_cast<float>(static_cast<double>(from.y) + dy * t);
        const auto   probeY = lineY - kRoadFloorBand;
        const std::optional<float> floor = query(x, probeY, z);
        if (!floor || !std::isfinite(*floor) || std::fabs(*floor - lineY) > kRoadFloorBand)
        {
            out.ok        = false;
            out.why       = RoadGroundWhy::NoFloor;
            out.failX     = x;
            out.failZ     = z;
            out.haveFloor = have;
            out.floors.clear();
            return out;
        }
        if (have)
        {
            const auto step = std::fabs(*floor - prev);
            if (step > out.worstStep)
            {
                out.worstStep = step;
            }
            if (step > kRoadStepDy)
            {
                out.ok        = false;
                out.why       = RoadGroundWhy::Step;
                out.failX     = x;
                out.failZ     = z;
                out.failDy    = step;
                out.haveFloor = true;
                out.floors.clear();
                return out;
            }
        }
        if (!have || *floor < out.minFloor)
        {
            out.minFloor = *floor;
        }
        if (!have || *floor > out.maxFloor)
        {
            out.maxFloor = *floor;
        }
        have = true;
        prev = *floor;
        out.floors.push_back(RoadVec{ x, *floor, z });
    }
    out.haveFloor = have;
    out.ok        = have;
    if (have)
    {
        out.why = RoadGroundWhy::Ok;
    }
    else
    {
        out.why = RoadGroundWhy::NoFloor;
    }
    return out;
}

inline constexpr auto roadGroundHour(const std::int64_t nowMs) -> std::int64_t
{
    if (nowMs <= 0)
    {
        return 0;
    }
    return nowMs / kRoadGroundHourMs;
}

inline constexpr auto roadGroundHourDue(const std::int64_t lastHour, const bool haveLogged, const std::int64_t nowMs) -> bool
{
    if (!haveLogged)
    {
        return true;
    }
    return roadGroundHour(nowMs) != lastHour;
}

enum class RoadBridgeClock : std::uint8_t
{
    Walk = 0,
    Crossed,
    Failed,
};

// Not started: still walking. Arrived inside the 60 s: crossed. The 60 s with no arrival: failed.
inline constexpr auto roadBridgeClock(const bool started, const std::int64_t elapsedMs, const bool arrived) -> RoadBridgeClock
{
    if (!started)
    {
        return RoadBridgeClock::Walk;
    }
    if (arrived && elapsedMs <= kRoadBridgeMs)
    {
        return RoadBridgeClock::Crossed;
    }
    if (elapsedMs >= kRoadBridgeMs)
    {
        return RoadBridgeClock::Failed;
    }
    return RoadBridgeClock::Walk;
}

// startedMs 0: the crossing clock is not running. pause folds the gap since accountedMs into pausedMs, so a fight
// does not spend the 60 s. A gap that is not paused still counts.
struct RoadClock
{
    std::int64_t startedMs{};
    std::int64_t accountedMs{};
    std::int64_t pausedMs{};
};

inline auto roadBridgeFoldClock(RoadClock& clock, const std::int64_t nowMs, const bool pause) -> std::int64_t
{
    if (clock.startedMs <= 0)
    {
        return 0;
    }
    if (clock.accountedMs < clock.startedMs)
    {
        clock.accountedMs = clock.startedMs;
    }
    if (nowMs > clock.accountedMs && pause)
    {
        clock.pausedMs += nowMs - clock.accountedMs;
    }
    if (nowMs > clock.accountedMs)
    {
        clock.accountedMs = nowMs;
    }
    const auto spent = nowMs - clock.startedMs - clock.pausedMs;
    if (spent <= 0)
    {
        return 0;
    }
    return spent;
}

inline auto roadBridgeInGap(const RoadBridgePhase phase) -> bool
{
    return phase == RoadBridgePhase::Crossing || phase == RoadBridgePhase::Retreat;
}

// The stall clock is the walk up to the mouth. The gap has its own 60 s, and a fight pauses that.
inline constexpr auto roadBridgeSkipsStall(const bool on, const RoadBridgePhase phase) -> bool
{
    return on && (phase == RoadBridgePhase::Crossing || phase == RoadBridgePhase::Retreat);
}

// Off the mesh on the samples: no WarpTo, no navClosest, no StepTo through the terrain.
inline constexpr auto roadBridgeHoldsSnaps(const bool on, const RoadBridgePhase phase) -> bool
{
    return on && (phase == RoadBridgePhase::Crossing || phase == RoadBridgePhase::Retreat);
}

enum class RoadBridgeAct : std::uint8_t
{
    Drop = 0,    // forget the bridge; the old walk (only from the mesh, or the wrong zone)
    FollowRoute, // the partial navmesh route, toward the mouth
    PathMouth,   // a navmesh path to the mouth, not a straight line
    Cross,       // follow the sampled floors
    WalkBack,    // the same samples, to the nearer end
    Fight,       // engaged: the clock is paused, the bridge does not step
    Hold,        // off the sampled line: do not cut a new straight path, and do not snap
    Crossed,     // on the far vertex; clear the chain and replan this tick
    BackOnMesh,  // the retreat reached a mesh end; the old walk may run
};

struct RoadBridgeView
{
    RoadBridgePhase phase{ RoadBridgePhase::Mouth };
    bool            engaged{ false };
    bool            bridgesOn{ false };
    bool            dryRun{ false };
    bool            zoneOk{ false };
    bool            hopOk{ false };
    bool            lineOk{ false };
    bool            routeLeft{ false };
    float           offLine{ 0.0f };
    std::int64_t    elapsedMs{ 0 };
    bool            atMouth{ false };
    bool            atLand{ false };
    bool            atRetreatEnd{ false };
};

struct RoadBridgeDecision
{
    RoadBridgeAct   act{ RoadBridgeAct::Drop };
    RoadBridgePhase phase{ RoadBridgePhase::Mouth };
};

// stepRoadBridge's decision. Dry-run and a switch that is off do not start a crossing.
// A crossing that stops walks back along the samples. Combat pauses. The wrong zone does not walk these coordinates.
inline auto roadBridgeTick(const RoadBridgeView& v) -> RoadBridgeDecision
{
    if (!v.zoneOk)
    {
        return { RoadBridgeAct::Drop, v.phase };
    }
    if (!v.hopOk || !v.lineOk)
    {
        if (roadBridgeInGap(v.phase))
        {
            return { RoadBridgeAct::WalkBack, RoadBridgePhase::Retreat };
        }
        return { RoadBridgeAct::Drop, v.phase };
    }
    const bool stop = !v.bridgesOn || v.dryRun;
    if (v.phase == RoadBridgePhase::Retreat)
    {
        if (v.engaged)
        {
            return { RoadBridgeAct::Fight, RoadBridgePhase::Retreat };
        }
        if (v.atRetreatEnd)
        {
            return { RoadBridgeAct::BackOnMesh, RoadBridgePhase::Retreat };
        }
        if (v.offLine > kRoadCorridor)
        {
            return { RoadBridgeAct::Hold, RoadBridgePhase::Retreat };
        }
        return { RoadBridgeAct::WalkBack, RoadBridgePhase::Retreat };
    }
    if (v.phase == RoadBridgePhase::Crossing)
    {
        if (v.engaged)
        {
            return { RoadBridgeAct::Fight, RoadBridgePhase::Crossing };
        }
        if (v.atLand && v.elapsedMs <= kRoadBridgeMs)
        {
            return { RoadBridgeAct::Crossed, RoadBridgePhase::Crossing };
        }
        const bool failed = v.elapsedMs >= kRoadBridgeMs || stop || v.offLine > kRoadCorridor;
        if (failed && v.offLine > kRoadCorridor)
        {
            return { RoadBridgeAct::Hold, RoadBridgePhase::Retreat };
        }
        if (failed)
        {
            return { RoadBridgeAct::WalkBack, RoadBridgePhase::Retreat };
        }
        return { RoadBridgeAct::Cross, RoadBridgePhase::Crossing };
    }
    if (stop)
    {
        return { RoadBridgeAct::Drop, RoadBridgePhase::Mouth };
    }
    if (v.atMouth)
    {
        return { RoadBridgeAct::Cross, RoadBridgePhase::Crossing };
    }
    if (v.routeLeft)
    {
        return { RoadBridgeAct::FollowRoute, RoadBridgePhase::Mouth };
    }
    return { RoadBridgeAct::PathMouth, RoadBridgePhase::Mouth };
}

// Cleared when the crossing reaches the far vertex, before the same tick plans again.
struct RoadAfterCross
{
    bool clearFarChain{ false };
    bool clearFarChainBar{ false };
    bool clearFarChainEnd{ false };
    bool clearFarHop{ false };
    bool clearFarPlan{ false };
    bool resetProgress{ false };
    bool replanSameTick{ false };
};

inline constexpr auto roadBridgeAfterCross() -> RoadAfterCross
{
    return { true, true, true, true, true, true, true };
}

inline auto roadNum(const float v) -> std::string
{
    char buf[32] = {};
    std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(v));
    return std::string(buf);
}

inline auto roadBridgeTakesLine(const std::string_view name, const std::string_view zone, const std::string_view line) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" takes the bridge ");
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    return out;
}

inline auto roadBridgeCrossedLine(const std::string_view name, const std::string_view zone, const std::string_view line, const std::int64_t seconds) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" crossed the bridge ");
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(" (");
    out.append(std::to_string(seconds));
    out.append("s)");
    return out;
}

inline auto roadBridgeFailedLine(const std::string_view name, const std::string_view zone, const std::string_view line) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" bridge failed ");
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    return out;
}

inline auto roadBridgeRefusedFloorLine(const std::string_view zone, const std::string_view line, const float x, const float z) -> std::string
{
    std::string out = "bots: bridge refused ";
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(": no floor at ");
    out.append(roadNum(x));
    out.push_back(',');
    out.append(roadNum(z));
    return out;
}

inline auto roadBridgeRefusedStepLine(const std::string_view zone, const std::string_view line, const float dy) -> std::string
{
    std::string out = "bots: bridge refused ";
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(": step dy=");
    out.append(roadNum(dy));
    return out;
}

inline auto roadBridgeDryLine(const std::string_view zone, const std::string_view line, const bool haveFloor, const float minY, const float maxY, const float worstStep, const bool ok) -> std::string
{
    std::string out = "bots: bridge ground ";
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(": floor y ");
    if (!haveFloor)
    {
        out.append("none");
    }
    else
    {
        out.append(roadNum(minY));
        out.append("..");
        out.append(roadNum(maxY));
    }
    out.append(" step ");
    out.append(roadNum(worstStep));
    out.append(" verdict ");
    if (ok)
    {
        out.append("walk");
    }
    else
    {
        out.append("refused");
    }
    return out;
}

} // namespace bots
