#pragma once

#include "common/cbasetypes.h"
#include "common/timer.h"
#include "data/enums/zone.h"

#include <string_view>

class CCharEntity;

namespace bots
{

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
auto routeToZone(CCharEntity* PChar, xi::ZoneId zone, timer::time_point tick, std::string_view what) -> RouteMove;

void dropRoute(uint32 charId);

} // namespace bots
