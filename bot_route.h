#pragma once

#include "common/cbasetypes.h"
#include "common/timer.h"
#include "data/enums/zone.h"

#include <string_view>

class CCharEntity;
class PacketSystem;

namespace bots
{

struct Bot;

// What a line-only walk is doing this tick. Failed is the errand's "no path".
enum class RouteMove : uint8
{
    Moving = 0,
    Zoning,
    Arrived,
    Failed,
    Holding,
};

// Walk zone lines from the bot's zone to `zone`. The caller walks the last yards inside that zone.
// A switch that is off does not call this. There is no instant move on failure.
// bot and packets are set by the mission and hourglass callers so MOVE_TOUCH can talk. Null skips the detour.
auto routeToZone(CCharEntity* PChar, xi::ZoneId zone, timer::time_point tick, std::string_view what, Bot* bot = nullptr, PacketSystem* packets = nullptr) -> RouteMove;

void dropRoute(uint32 charId);

// The open event is a Home Point or Survival Guide menu from a MOVE_TOUCH talk.
// The caller ends it with option 0. That is not "set home point" and not a warp.
auto routeTouchMenu(const CCharEntity* PChar) -> bool;

} // namespace bots
