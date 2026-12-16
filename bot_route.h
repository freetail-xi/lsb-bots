#pragma once

#include "common/cbasetypes.h"
#include "common/timer.h"
#include "common/types/position.h"
#include "data/enums/zone.h"

#include <cstdint>
#include <optional>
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

// A zone-line landing in `to`, and how many lines that took from `from`.
// Empty when no path is within the hop cap. Cached per source zone.
struct ZoneReach
{
    int        hops{};
    position_t land{};
};

auto zoneReach(xi::ZoneId from, xi::ZoneId to) -> std::optional<ZoneReach>;
// S415 R34c/R34d: this bot's fresh party-type plan (party, pfollow, follow, camp, recruit) from `from` to `goal` came back
// over the hop cap in the last 10 min. A caller that then travel()s treats the pair as not walkable (the instant move at once).
auto partyWalkOver(uint32 charId, xi::ZoneId from, xi::ZoneId goal) -> bool;
// S415 R46b: this bot's last plan to `goal` (within 30 min) used a warp, ride or service, not only zone lines.
auto partyRouteNonFoot(uint32 charId, xi::ZoneId goal) -> bool;

// S415 R40: the inviter's line hold. lineFlat: flat distance to the current route hop's zone line in this zone
// (negative: none). sinceSnapMs: since the last stand snap to a zone line (negative: none).
struct RouteLineNear
{
    float        lineFlat{ -1.0f };
    uint32       line{};
    std::int64_t sinceSnapMs{ -1 };
    uint32       snapLine{};
};
auto routeLineNear(const CCharEntity* PChar) -> RouteLineNear;

// Nearest outbound zone line in this zone. A flee walks toward it. Empty when the zone has none.
// The position is a copy. The caller does not keep a pointer into the route graph.
auto nearestZoneLine(const CCharEntity* PChar) -> std::optional<position_t>;

// A pass, permit, or ferry fare this character does not have. Empty when the pair is the same
// continent, or they already hold the item, so a search may still use an outpost, a ferry, or a warp.
auto shipDenied(xi::ZoneId from, xi::ZoneId to, const CCharEntity* PChar) -> std::string_view;

// S415 R49 item 1: ms a camp head-out waits while the bot stands on the landing of the line it just came through and the
// planner still refuses that door (partylocal::headOutHoldMs). ms 0: head out now. R49b: doorTo, that door's destination.
struct LandingHold
{
    std::int64_t ms{};
    xi::ZoneId   doorTo{ xi::ZoneId::Unknown };
};
auto landingHold(const CCharEntity* PChar) -> LandingHold;

// A shop plan this character should not be given. Same zone is open. A missing Kazham pass,
// boarding permit, or ferry ticket is closed, and so is a pair already over the hop cap.
// Anything that is not on foot inside that cap is closed too. "ship wait" (they hold the pass)
// stays open: the route can board.
auto routeShopBlocked(xi::ZoneId from, xi::ZoneId to, const CCharEntity* PChar) -> bool;

// A Wings of the Goddess zone. The enum slug ends in "_s" (sauromugue_champaign_s). No present-day zone does.
auto pastZone(xi::ZoneId zone) -> bool;

// On-foot zone lines only, priced the way the planner prices them, inside the hop cap
// with a margin. Ships and passes are not in this answer. warmFootReach fills the citizen homes at startup.
auto onFootWithinCap(xi::ZoneId from, xi::ZoneId to) -> bool;
// S415 R51e: the same with dungeon zone lines open (a free trip such as farm plans with dungeons open, bot_route.cpp
// resume): a dungeon farm zone, or a zone reached through one, is inside the cap when the walk can make it.
auto onFootWithinCap(xi::ZoneId from, xi::ZoneId to, bool dungeons) -> bool;
// RECRUIT_NEAR: zone lines on the on-foot walk between the camp and `at`, priced as onFootWithinCap
// but with dungeons open and no landing spot needed. 0 is the camp, -1 is no walk inside
// MOVE_HOP_MINUTES. Cached per camp zone, searched from the camp (zone lines are two-way). S415 R29: atY is where in
// `at` the walker stands (North Gustaberg's lowland and terrace are separate planner nodes); without it, the nearer one.
auto recruitFootHops(xi::ZoneId camp, xi::ZoneId at, std::optional<float> atY = std::nullopt) -> int;
// S415 R15 PARTY_LOCAL_FIRST: why a far candidate cannot walk to `meet` (every line toward it is penalised). Empty when
// nothing blocks it. S415 R29: North Gustaberg is judged on the node the candidate stands on.
auto recruitRoadBlocked(const CCharEntity* PCand, xi::ZoneId meet) -> std::string_view;
void warmFootReach();
// S415 R30 (1): North Gustaberg's level is the one a bot ENTERED the zone on (its landing), not its y mid-zone (the
// lowland-plateau slope is in the terrace's y band). enterZone records every zone-in (a login records nothing).
// S415 R48: every zone-in (any cause) also stamps the bot's "entered this zone at" time for the planner's return-door rule
// (partylocal::ZoneEntryClock: the landing door is refused for 5 min after it).
void noteZoneEntry(uint32 charId, xi::ZoneId zone, const position_t& at, bool login);
// The y to judge a standing bot's North Gustaberg node by (nodeOf, recruitFootHops atY): the entry level's, or without
// one the position's (y band and the terrace's x/z envelope). Outside North Gustaberg: its own y.
auto ngStandY(const CCharEntity* PChar) -> float;
// ZONE_PRESENCE: footReach from this zone is already cached (no search on the next onFootWithinCap), and a warm of one zone.
auto footReachCached(xi::ZoneId from) -> bool;
// S415 R51e: the dungeons-open table (onFootWithinCap(from, to, true)) is cached.
auto footReachCached(xi::ZoneId from, bool dungeons) -> bool;
void warmFootReachFrom(xi::ZoneId from);

// An up-front plan from `from` to `zone` was already over the hop cap. True until that window ends.
// A different start zone is not held. A wall-clock cap mid-trip does not set this.
// endRoute does not clear it. clearHopDeny does, on logout.
auto routeHopHeld(uint32 charId, xi::ZoneId from, xi::ZoneId zone, timer::time_point tick) -> bool;
// WALKS2 fix round: recruitFootHops(camp, the bot's zone), with the dead line as one hop for a bot whose walk to `camp`
// stands on that hop with UNBLOCK_GRANTS on. For a leader's own camp walk only (last leg, progress).
auto campWalkFootHops(const CCharEntity* PChar, xi::ZoneId camp) -> int;
auto routeHopUntil(uint32 charId, xi::ZoneId from, xi::ZoneId zone) -> timer::time_point;
void clearHopDeny(uint32 charId);

// Walk zone lines from the bot's zone to `zone`. The caller walks the last yards inside that zone.
// Party callers (pfollow, camp, recruit, starter, party) and free-time labels never finish the rest of the trip with travel,
// except a follow to a real player. A citizen trip is closed the same way.
// A switch that is off does not call this. Other trips can take one instant hop when MOVE_FALLBACK_SECONDS is on.
// bot and packets are set by the mission and hourglass callers so MOVE_TOUCH can talk. Null skips the detour.
auto routeToZone(CCharEntity* PChar, xi::ZoneId zone, timer::time_point tick, std::string_view what, Bot* bot = nullptr, PacketSystem* packets = nullptr, const position_t& goalAt = {}) -> RouteMove;

// Free-time zone change. MOVE_FREE is on.
// Does not call travel(), except a bot already standing in a past zone: there is no present-day line out, so that one travels.
// Holding: the plan budget is full, bazaar prices are still clearing, or the swap hold is up.
// A Dynamis interior is Failed. The caller gives that up. Arrived and Failed drop the fallback count.
// Arrived means the caller walks the last yards inside the zone.
auto routeFree(CCharEntity* PChar, xi::ZoneId zone, const position_t& pos, const char* what, timer::time_point tick, Bot* bot = nullptr, PacketSystem* packets = nullptr) -> RouteMove;

void dropRoute(uint32 charId);

// The trip is over. Drops the walk and the fallback count, which dropRoute keeps for the next zone of the same trip.
void endRoute(uint32 charId);

// Drops a free-time walk and its fallback count. A mission or citizen walk is left in place.
// An empty label matches any free-time walk. Any other label is left in place.
void endFreeRoute(uint32 charId, std::string_view what = {});

// The open event is a Home Point or Survival Guide menu from a MOVE_TOUCH talk.
// The caller ends it with option 0. That is not "set home point" and not a warp.
auto routeTouchMenu(const CCharEntity* PChar) -> bool;

// The open event is a Home Point or Survival Guide menu this walk is paying to use.
// The value is the stock option (teleport, not "set home point"). Empty means this event is not that menu.
auto routeWarpOption(const CCharEntity* PChar) -> std::optional<uint32>;

// After that option is sent. Logs the gil the script took, and a changed death homepoint.
void routeWarpNote(CCharEntity* PChar);

// The open event is a ferry ticket, a boarding cutscene, or a dungeon exit this walk is using.
// Empty means this event is not that one, or MOVE_SHIPS is off. The value is the option the script reads.
// A Selbina ticket is not answered here until routeRideHold has walked the bot across the dock line.
auto routeRideOption(CCharEntity* PChar) -> std::optional<uint32>;

// The open event is a chocobo rental, an outpost teleporter, or a supply run this walk is using.
// Empty means this event is not that one, or MOVE_SERVICES is off. The value is the option the script reads.
auto routeServiceOption(const CCharEntity* PChar) -> std::optional<uint32>;

// A route would have rented, and this bot has no licence yet. Cleared once the quest script grants it.
auto chocoboWanted(uint32 charId) -> bool;
void clearChocoboWant(uint32 charId);

// A route would have used this outpost, and the bit is not set. 0xFF means none.
auto outpostWanted(uint32 charId) -> uint8;
void clearOutpostWant(uint32 charId);

// Pick up supplies at the home guard, or hand them to the outpost overseer. The script writes the bit.
// Arrived: the bit is set. Failed: this region cannot be unlocked right now. Moving: still walking or talking.
auto routeSupply(CCharEntity* PChar, Bot* bot, PacketSystem* packets, timer::time_point tick) -> RouteMove;

// The supply run is not walking this tick. Drops an armed event option so a later menu is not answered with it.
void clearSupplyRun(uint32 charId);

// A pfollow, follow, recruit, camp, party, or starter walk is live: the bot is in a party and has not
// reached the walk's goal zone, and routeToZone drove it recently. A finished or abandoned record left in the walk table is not.
auto partyRouteOn(const CCharEntity* PChar, timer::time_point tick) -> bool;

// Selbina's ticket event stays open while the bot is still outside the dock line.
// One step toward the dock. True means the caller must not end the event yet.
auto routeRideHold(CCharEntity* PChar, timer::time_point tick) -> bool;

// FAR_PROBE. One Meriphataud mesh search a tick, after that tick's walks have asked the far slice. Off: returns at once.
void farProbeTick(timer::time_point tick);

} // namespace bots
