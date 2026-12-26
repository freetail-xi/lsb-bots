//
// MEET_WALK_FIX. Two pure pieces of the party-meet walk.
// The Inner Horutoto doors are not a shortcut: the navmesh has no path between them.
// A far hop's clock scales with its length and is never under MOVE_HOP_MINUTES.
// A party-meet trip's budget is the sum of those hops. A ferry or airship adds nothing.
// tests/meetwalk_test.cc compiles this header on its own.
//

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace bots::meetwalk
{

// Inner Horutoto Ruins. The two Sarutabaruta doors are not joined (sealed magic gate).
inline constexpr std::uint16_t kInnerHorutoto = 192;

// West island of Inner Horutoto, from the mesh run in the notes. Anywhere else in the zone is the east side.
inline constexpr float kWestIslandX0 = -229.5f;
inline constexpr float kWestIslandX1 = -176.0f;
inline constexpr float kWestIslandZ0 = 10.5f;
inline constexpr float kWestIslandZ1 = 79.5f;

// A far hop's allowance is its length at walking speed, times this, and never under the floor.
inline constexpr float kHopSlack = 1.5f;

// One zone whose two sides a walker cannot cross. inA/outA are one doorway, inB/outB the other.
// in* is the line that lands on that side. out* is the line that leaves it.
struct DoorPair
{
    std::uint16_t zone{};
    const char*   inA{};
    const char*   outA{};
    const char*   inB{};
    const char*   outB{};
};

// West Sarutabaruta z37e lands beside z5ca. East Sarutabaruta z38a lands beside z5c4.
inline constexpr DoorPair kClosedPairs[] = {
    { kInnerHorutoto, "z37e", "z5ca", "z38a", "z5c4" },
};

inline auto closedPair(const std::uint16_t zone) -> const DoorPair*
{
    for (const auto& row : kClosedPairs)
    {
        if (row.zone == zone)
        {
            return &row;
        }
    }
    return nullptr;
}

// True when leaving `leaving` after entering on `entered` would cross a closed pair.
// The return door (out the way you came) is not a cross.
inline auto crossClosed(const std::uint16_t zone, const std::string_view entered, const std::string_view leaving) -> bool
{
    const auto* row = closedPair(zone);
    if (row == nullptr || entered.empty() || leaving.empty())
    {
        return false;
    }
    const bool fromA = entered == row->inA || entered == row->outA;
    const bool fromB = entered == row->inB || entered == row->outB;
    const bool toA   = leaving == row->outA || leaving == row->inA;
    const bool toB   = leaving == row->outB || leaving == row->inB;
    if (fromA && toB)
    {
        return true;
    }
    if (fromB && toA)
    {
        return true;
    }
    return false;
}

// 0: not one of this zone's closed doors. 1: side A. 2: side B.
inline auto pairSide(const std::uint16_t zone, const std::string_view tag) -> int
{
    const auto* row = closedPair(zone);
    if (row == nullptr)
    {
        return 0;
    }
    if (tag == row->outA)
    {
        return 1;
    }
    if (tag == row->outB)
    {
        return 2;
    }
    return 0;
}

// Standing in the zone with no inbound line: only the door on this side is open.
inline auto farDoorClosed(const int nearerSide, const int leavingSide) -> bool
{
    if (nearerSide == 0 || leavingSide == 0)
    {
        return false;
    }
    return nearerSide != leavingSide;
}

// 1: west island. 2: east. The box is the west component; the east door is not inside it.
inline auto islandSide(const float x, const float z) -> int
{
    if (x >= kWestIslandX0 && x <= kWestIslandX1 && z >= kWestIslandZ0 && z <= kWestIslandZ1)
    {
        return 1;
    }
    return 2;
}

// A walk that starts inside the zone keeps both doors. A walker who entered on one side cannot
// leave by the other. With no entry, the island's own door stays open.
inline auto pairDoorClosed(const bool walkStartsInside, const bool hasEntry, const bool crosses, const int side, const int leavingSide) -> bool
{
    if (walkStartsInside)
    {
        return false;
    }
    if (hasEntry)
    {
        return crosses;
    }
    return farDoorClosed(side, leavingSide);
}

// Identity of one hop. kind 0 is a zone line (line is the edge index). Any other kind is a paid hop.
struct HopMark
{
    int             kind{};
    std::uint32_t   line{};
    std::uint16_t   from{};
    std::uint16_t   to{};
};

inline auto sameHopMark(const HopMark& a, const HopMark& b) -> bool
{
    if (a.kind != b.kind)
    {
        return false;
    }
    if (a.kind == 0)
    {
        return a.line == b.line;
    }
    return a.from == b.from && a.to == b.to && a.line == b.line;
}

// The trip budget and the time already walked stay across a re-plan of the same meet.
// The hop clock stays only when that re-plan is still the same hop.
struct TripClock
{
    bool  open{};
    float budgetSec{};
    float walkedSec{};
    int   hopId{ -1 };
    float hopWalkedSec{};
    float hopBudgetSec{};
};

inline auto replanClock(TripClock clock, const bool sameMeet, const int hopId, const float budgetSec, const float hopBudgetSec) -> TripClock
{
    if (!sameMeet || !clock.open)
    {
        TripClock fresh;
        fresh.open         = true;
        fresh.budgetSec    = budgetSec;
        fresh.walkedSec    = 0.0f;
        fresh.hopId        = hopId;
        fresh.hopWalkedSec = 0.0f;
        fresh.hopBudgetSec = hopBudgetSec;
        return fresh;
    }
    if (clock.hopId != hopId)
    {
        clock.hopId        = hopId;
        clock.hopWalkedSec = 0.0f;
        clock.hopBudgetSec = hopBudgetSec;
    }
    return clock;
}

inline auto tripSumOver(const TripClock& clock) -> bool
{
    return clock.open && clock.budgetSec > 0.0f && clock.walkedSec >= clock.budgetSec;
}

inline auto hopClockOver(const TripClock& clock) -> bool
{
    return clock.open && clock.hopBudgetSec > 0.0f && clock.hopWalkedSec >= clock.hopBudgetSec;
}

// Ride and airship hops do not spend a walking budget. Otherwise the floor, or length/speed * slack.
inline auto scaledHopSeconds(const float yalms, const float yalmsPerSec, const float floorSeconds, const bool ride) -> float
{
    if (ride)
    {
        return 0.0f;
    }
    float scaled = 0.0f;
    if (yalmsPerSec > 0.0f && yalms > 0.0f)
    {
        scaled = (yalms / yalmsPerSec) * kHopSlack;
    }
    if (scaled < floorSeconds)
    {
        return floorSeconds;
    }
    return scaled;
}

struct FlatPt
{
    float x{};
    float z{};
};

inline auto flatPathYalms(const std::span<const FlatPt> points) -> float
{
    float sum = 0.0f;
    for (std::size_t i = 1; i < points.size(); ++i)
    {
        const float dx = points[i].x - points[i - 1].x;
        const float dz = points[i].z - points[i - 1].z;
        sum += std::sqrt(dx * dx + dz * dz);
    }
    return sum;
}

inline auto tripBudgetSeconds(const std::span<const float> hopSeconds) -> float
{
    float sum = 0.0f;
    for (const float hop : hopSeconds)
    {
        sum += hop;
    }
    return sum;
}

// A plan whose walking estimate is over the trip budget is not started.
inline auto tripFits(const float estimateSec, const float budgetSec) -> bool
{
    return estimateSec <= budgetSec;
}

} // namespace bots::meetwalk
