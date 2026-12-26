//
// NPC_REACH_FIX. Where a walk to an NPC may stop, and the fixed places that are not on ground a bot can walk to.
//
// guardWalk swaps an NPC for a ring slot 1.5 to 2.5 yalms from it, so bots do not stand on one point. The walk used to end
// `within` yalms from the SLOT while its caller waits to be `within` yalms from the NPC: a bot coming from the slot's side
// stopped up to 2.5 yalms too far out, and stood there with no stuck line (Clarion Star, 6.5 yalms, trade reach 6.0).
// No server types: tests/npcreach_test.cc builds with -I. only.
//

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace bots::npcreach
{

inline constexpr float kRingMin  = 1.5f;
inline constexpr float kRingStep = 0.5f; // 1.5, 2.0, 2.5
inline constexpr float kMargin   = 0.2f; // the walk ends this much inside what the caller asked for
// The shortest stop asked of moveToward. The path itself ends at 0.75 x stop + 0.2 (pathfind.cpp), which is not past the stop
// from 0.8 up. Shorter, the path would end outside the stop and be asked again every tick.
inline constexpr float kLeastStop = 0.8f;

// How far out this slot is. reach 0: the ring as it always was. Else the slot is close enough that standing kLeastStop from
// it is still inside the reach.
inline constexpr auto slotRadius(const int slot, const float reach) -> float
{
    const float radius = kRingMin + static_cast<float>(slot % 3) * kRingStep;
    return reach > 0.0f ? std::min(radius, reach - kMargin - kLeastStop) : radius;
}

// A reach under 2.5 leaves no room for a ring (a trap handle, 0.8): the walk aims at the point itself.
inline constexpr auto ringFits(const float reach) -> bool
{
    return reach - kMargin - kLeastStop >= kRingMin;
}

// A slot moved onto the mesh may have ended up too far out. slack: the height between an NPC and its floor.
inline constexpr auto slotServes(const float slotToNpc, const float reach) -> bool
{
    constexpr float slack = 0.3f;
    return slotToNpc <= reach - kMargin - kLeastStop + slack;
}

// How close to the slot the walk has to get so that the bot is inside `reach` of the NPC from any side.
inline constexpr auto stopAt(const float reach, const float slotToNpc) -> float
{
    return std::min(reach, std::max(kLeastStop, reach - kMargin - slotToNpc));
}

// onCipherTrade's last walk. The trade is sent from 5.5, the server takes it out to 6.0.
inline constexpr float kCipherWalk = 3.0f;

// ---- places

struct Spot
{
    std::uint16_t zone{};
    float         x{};
    float         y{};
    float         z{};
    std::uint8_t  rot{};
};

// The bazaar rows on real ground, facing the way people walk by. Checked on the public meshes: 8 yalms or more from any NPC,
// 12 from a zone line, 3 apart, 4 from the usual walks, flat, and reached from every landing point tried.
inline constexpr std::array<Spot, 6> kPortRow{ {
    { 246, -66.0f, 8.0f, -28.0f, 85 },
    { 246, -63.0f, 8.0f, -28.0f, 85 },
    { 246, -60.0f, 8.0f, -28.0f, 85 },
    { 246, -57.0f, 8.0f, -28.0f, 85 },
    { 246, -61.0f, 4.0f, -23.0f, 160 },
    { 246, -58.0f, 4.0f, -23.0f, 160 },
} };

inline constexpr std::array<Spot, 6> kUpperRow{ {
    { 244, 13.0f, -1.0f, -36.0f, 9 },
    { 244, 16.0f, -1.0f, -34.0f, 9 },
    { 244, 10.0f, -1.0f, -35.0f, 9 },
    { 244, 13.0f, -1.0f, -33.0f, 9 },
    { 244, 10.0f, 0.0f, -30.0f, 9 },
    { 244, 7.0f, 0.0f, -30.0f, 9 },
} };

// The terrace west of the auction house. Beside the counters every flat point is under 8 yalms from an NPC.
inline constexpr std::array<Spot, 6> kLowerRow{ {
    { 245, -41.0f, 6.0f, -36.0f, 22 },
    { 245, -44.0f, 6.0f, -37.0f, 22 },
    { 245, -41.0f, 6.0f, -33.0f, 22 },
    { 245, -44.0f, 6.0f, -34.0f, 22 },
    { 245, -47.0f, 6.0f, -39.0f, 22 },
    { 245, -47.0f, 6.0f, -42.0f, 22 },
} };

inline constexpr auto bazaarRow(const std::uint16_t zone) -> const std::array<Spot, 6>&
{
    return zone == 246 ? kPortRow : zone == 245 ? kLowerRow : kUpperRow;
}

// A bazaar spot keeps its place only with mesh this close under it.
inline constexpr float kGroundFlat = 1.0f;
inline constexpr float kGroundDrop = 1.0f;

// Jeuno crafter places 3, 6 and 7 are inside the auction building. The other five stay (nullopt).
inline constexpr auto crafterSpot(const std::uint8_t craft) -> std::optional<Spot>
{
    switch (craft)
    {
        case 3:
            return Spot{ 245, -21.0f, -0.1f, -20.0f, 60 };
        case 6:
            return Spot{ 245, -28.0f, -0.1f, -32.0f, 249 };
        case 7:
            return Spot{ 245, -27.0f, -0.1f, -26.0f, 16 };
        default:
            return std::nullopt;
    }
}

struct Stand
{
    std::uint32_t npc{};
    float         x{};
    float         y{};
    float         z{};
    float         within{};
};

// Arnau (San d'Oria 1-3) is on a platform the mesh does not join to the floor. The stand is 2.6 yalms from him, on the floor.
inline constexpr Stand kStands[] = {
    { 17723406u, 149.0f, -0.2f, 139.5f, 2.0f },
};

inline constexpr auto standFor(const std::uint32_t npc) -> const Stand*
{
    for (const auto& row : kStands)
    {
        if (row.npc == npc)
        {
            return &row;
        }
    }
    return nullptr;
}

// Both Jeuno stables are rooms behind a door ("Chocobo Stables") that the mesh does not lead through.
inline constexpr auto vendorCutOff(const std::uint16_t zone, const std::string_view name) -> bool
{
    return zone == 245 && name == "Rhimonne";
}

inline constexpr auto stableCutOff(const std::uint16_t zone) -> bool
{
    return zone == 245 || zone == 246; // Audee, Caffie
}

} // namespace bots::npcreach
