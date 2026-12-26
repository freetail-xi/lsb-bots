// Hand-maintained party and solo camps (Job PB). tools/build_camps.py does not overwrite this file
// unless passed --write: a regen recomputes lo/hi and the target lists from mob levels.
// Targets are mob template names (spaces as '_'). Party bands are the classic ranges, Valkurm from 10.
// The three plateau rows are solo only. partyCampZone skips zones 102, 108, and 117.
// Rows tagged levelcap are the 76-99 bands, taken from this server's mob levels in era zones
// (and the ToAU zones the older rows already use). A party past 75 uses one of those.
// levelcapRow is every band that starts at 76 or higher. While LEVEL_CAP is 75 those rows
// are not visible to camp checks: a zone that only has one used to count as unlisted.
#pragma once

#include "bot_camps_list.h"
#include "common/types/position.h"

#include <cstdint>

namespace bots::camps
{

// One stand inside a kCamps row. id does not move when the list is rebuilt:
// the zone is the high 16 bits, then the kCamps index, then the spot index.
// A later override replaces the spot with the same id, or appends a new one.
struct Spot
{
    uint32_t   id{};
    uint16_t   zone{};
    uint16_t   row{}; // index into kCamps
    uint8_t    index{}; // 0-3: built spots of that row, in build order; 8-9: CAMP_ANCHORS anchor slots (bot_camp_anchor.h)
    position_t center{};
    float      radius{ 25.0f }; // yalms, clamped 25-80
    uint16_t   targets{};       // target spawns inside the radius
};

inline constexpr auto spotId(const uint16_t zone, const uint16_t row, const uint8_t index) -> uint32_t
{
    return (static_cast<uint32_t>(zone) << 16) | (static_cast<uint32_t>(row) << 4) | static_cast<uint32_t>(index);
}

} // namespace bots::camps
