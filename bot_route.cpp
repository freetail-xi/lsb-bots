//
// Stage 1 of walking like a player: mission trips, and the hourglass crossing, use zone lines.
// Stage 2 (MOVE_TOUCH) registers one Home Point or Survival Guide on a hop that is already walking.
// Stage 3 (MOVE_WARPS) may replace a long line route with one Home Point, Survival Guide, or Warp.
//
//   The zone graph is built the first time a plan needs a zone, from the same zone.yaml lines
//   LoadZoneLines stored. m_zoneLineList is private, so the list is not walked in place. The
//   cross itself uses the live line (GetZoneLine, nextSpawnPosition) and the fields 0x05E writes.
//   A failed walk does not call travel(), except a starter or solo walk that sticks
//   twice in a row in the same city: that one uses the starter yank's travel().
//   MOVE_SHIPS adds ferry, airship, and dungeon-exit edges. The edges are a static table.
//   MOVE_SERVICES adds chocobo rental and outpost teleporter edges. The licence is the quest, not a grant.
//   A ship wait compares the transport clock. It does not search again.
//   The registration is a talk packet. The stock script writes the teleport bit. This file only reads it.
//   The Home Point menu is then ended with option 0, which is not "set home point" and not a warp.
//   A paid warp sends the stock teleport option. The script deletes the gil and setPos.
//   MOVE_FALLBACK_SECONDS warps or takes one instant hop when a walk stops gaining ground.
//   A MOVE_FREE errand (prey, roam, fish, craft, shop, bazaar, auction, dynamis) does not take that hop.
//   A past zone is not a free-time destination. That errand fails instead of warping in.
//   MOVE_PARTY walks follow, recruit, camp, the starter yank, and party gathering. Those trips do not take the instant hop.
//   A past zone, Sky, Sea, Dynamis, or a pair with no zone line is not that walk. The caller travels.
//   A party gather is one of them only while MOVE_PARTY is on. MOVE_MISSIONS alone still falls back to travel().
//   Each member plans its own route. A new pfollow or camp search waits until the goal zone changes,
//   and at least 10 seconds since that member last searched. The plan budget caps the rest of the tick.
//

#include "bots.h"
#include "bot_kazham_ride.h"
#include "bot_trust_walk.h"

#include "bot_lvl18.h"
#include "bot_farm_loop.h"
#include "bot_farm_walk.h"
#include "bot_meet_keep.h"
#include "bot_meet_walk.h"
#include "bot_npc_reach.h"
#include "bot_route.h"
#include "bot_path_share.h"
#include "bot_quest_group.h"
#include "bot_stall.h"
#include "bot_road_bridges.h"
#include "bot_road_pen.h"
#include "bot_far_deep.h"
#include "bot_far_vias.h"
#include "bot_spell_fund.h"
#include "bot_travel_plan.h"

#include "common/earth_time.h"
#include "common/logging.h"
#include "common/utils.h"
#include "common/vana_time.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/data/datasets/zones/settings/dataset.h"
#include "map/data/loader.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "data/enums/key_item.h"

#include "map/item_container.h"
#include "map/items/item.h"
#include "map/items/transactions/item_claim.h"
#include "map/navmesh/navmesh.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/c2s/0x0e8_camp.h"
#include "map/spell.h"
#include "map/status_effect.h"
#include "map/status_effect_container.h"
#include "map/conquest_system.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/ximesh/ximesh.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bots
{

// A zone-in off a voyage. Defined with the ride ledger: a boarded trip lands, unless this arrival is a death.
void noteRideAshore(uint32 charId, uint16 zone, bool dead);

// MEET_KEEPS_TRIP. Set from failRoute of a party walk, so the meet hold can let errands resume.
void noteMeetWalkFailed(uint32 charId);
void clearMeetWalkFailed(uint32 charId);
auto meetWalkFailed(uint32 charId) -> bool;

// Wings of the Goddess zones use an `_s` slug (beadeaux_s). No present-day zone ends that way.
auto pastZone(const xi::ZoneId zone) -> bool
{
    const auto name = xi::data::EnumTraits<xi::ZoneId>::toName(zone);
    return name.size() >= 2 && name.ends_with("_s");
}

// S415 R30 (1): the North Gustaberg level each bot entered the zone on (its landing). Only North Gustaberg zone-ins
// are kept; any other zone-in or a login drops the row.
auto ngEntries() -> std::unordered_map<uint32, bool>&
{
    static std::unordered_map<uint32, bool> rows;
    return rows;
}

// S415 R48: each bot's last zone-in (any cause: crossing, warp, home point, travel(), login, split-mode arrival). The
// planner's return-door rule refuses a landing's paired line only within partylocal::kReturnDoorMs of it.
auto zoneEntries() -> partylocal::ZoneEntryClock&
{
    static partylocal::ZoneEntryClock clock;
    return clock;
}

auto steadyMs(const timer::time_point at) -> std::int64_t
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count();
}

void noteZoneEntry(const uint32 charId, const xi::ZoneId zone, const position_t& at, const bool login)
{
    zoneEntries().note(charId, steadyMs(timer::now())); // R48: every zone-in alike
    // A ferry or airship unloading is this zone-in. A login is not a landing. isDead reads PAI.
    if (!login)
    {
        const auto* PChar = zoneutils::GetChar(charId);
        const bool  dead  = PChar != nullptr && PChar->PAI != nullptr && PChar->isDead();
        noteRideAshore(charId, static_cast<uint16>(zone), dead);
    }
    if (const auto level = partylocal::ngEntryTerraceAt(static_cast<uint16>(zone), at.x, at.y, at.z, login))
    {
        ngEntries()[charId] = *level;
        return;
    }
    ngEntries().erase(charId);
}

auto ngStandY(const CCharEntity* PChar) -> float
{
    if (PChar == nullptr)
    {
        return 0.0f;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    if (zone != partylocal::kNorthGustaberg)
    {
        return PChar->loc.p.y;
    }
    std::optional<bool> entered;
    if (const auto it = ngEntries().find(PChar->id); it != ngEntries().end())
    {
        entered = it->second;
    }
    return partylocal::ngStandY(zone, entered, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z);
}

namespace
{

// 0x05e_maprect.cpp: a player must be within 40 yalms of the line origin.
constexpr float kLineRange = 40.0f;
// Walk up to the line. The cross happens at kLineRange, so this is only the path target.
constexpr float kLineStand = 4.0f;
// S415 R1: a stand snapped from farther than this (flat, from the line origin) is judged again once the bot is
// within kMeshResnapNear. One re-snap per line hop.
constexpr float kMeshResnapFar  = 80.0f;
constexpr float kMeshResnapNear = 60.0f;
// A zone-in lands a few yalms off the return origin. The 40-yalm cross matches almost every door.
constexpr float kReturnLanding = 8.0f;
// MV design: a zone change counts as 10 seconds. Not measured.
constexpr float kZoneSeconds = 10.0f;
// pathfind.cpp kYalmsPerSecondPerSpeed. BotPathOwner then doubles it, except city courtesy near a player.
constexpr float kYalmsPerSpeed = 1.0f / 17.0f;
constexpr float kSameHop = 2.0f;
constexpr int   kFilesPerPlan = 2;
constexpr int   kExpandPerPlan = 48;
// 0x01a_action.cpp talks within 6 yalms. A real player that close is a crowd, so the detour is skipped.
constexpr float kCrowd = 6.0f;
// A menu that never opens. The same 30 seconds goTo uses for a zone change.
constexpr auto kTouchWait = std::chrono::seconds(30);
// A ticket talk, an exit talk, or a porter stand that never starts. Then that hop is dropped.
constexpr uint8 kServiceTries = 2;
// Lucia.lua: event 221 starts at z >= -28.75 and grants the ticket only once the finish is inside it.
constexpr float kSelbinaLine = -28.75f;
// enhancing_teleport.lua: Warp and Warp II apply TELEPORT for 3 seconds, then player:warp().
constexpr float kWarpEffect = 3.0f;
// homepoint.lua selection.TELEPORT. The destination index is the high 16 bits (onEventFinish).
constexpr uint32 kHomeTeleport = 2;
// survival_guide.lua optionMap.TELEPORT. The menu id is the high 16 bits. Bits 8 and 9 stay 0 (gil, not valor).
constexpr uint32 kGuideTeleport = 1;

using ZoneSettingsDataset = xi::data::datasets::zones::settings::Dataset;

struct Edge
{
    uint32      lineId{};
    std::string tag;
    xi::ZoneId  from{};
    xi::ZoneId  to{};
    position_t  origin{};
    position_t  destination{};
    float       scaleX{}; // trigger box half-sizes from zone.yaml (scale). Logged on a stall; the bot cross uses kLineRange
    float       scaleZ{};
    bool        cutOff{}; // LINE_CROSS_FIX: its landing is cut off (partylocal::kIslandLandings). Always false with the switch off
};

// One paid shortcut. A route holds at most one: layer 0 walks lines, a warp lands on layer 1.
enum class HopKind : uint8
{
    Line = 0,
    Home,
    Guide,
    Spell,
    Ride,
    Exit,
    Chocobo,
    Outpost,
};

struct WarpLink
{
    HopKind    kind{HopKind::Home};
    uint8      index{};
    uint8      local{};
    uint8      menu{};
    uint16     spell{};
    uint16     waitSec{};
    uint32     gil{};
    uint32     option{};
    xi::ZoneId from{};
    xi::ZoneId to{};
    position_t stand{};
    position_t land{};
};

struct Planned
{
    HopKind  kind{HopKind::Line};
    uint32   line{};
    WarpLink warp{};
};

struct Search
{
    uint16                  start{};
    uint16                  goal{};
    uint16                  width{MAX_ZONEID};
    bool                    warps{};
    // S415 R34c: the second pass (the no-dungeon road was not under the cap): up to kMaxRoadDungeons counted dungeons,
    // one node tier per dungeon used (nodes.tiers).
    bool                    dungeonPass{};
    // S415 R34d (a): the first pass left out at least one counted dungeon line. Without one, a second pass is the same.
    bool                    skippedDungeon{};
    // R34d audit: whether this search counts dungeons, fixed when it begins (routeToZone may relabel walk.tripWhat
    // mid-search, e.g. a mission walk and a pfollow to the same goal; the search must not flip between rules).
    bool                    countDungeons{};
    // S415 R46c/R48: the landing door is refused (partylocal::ZoneEntryClock: within 5 min of the last zone-in), fixed when
    // the search begins; the dungeon pass keeps the first pass's decision.
    bool                    landingRefused{ true };
    // Seconds since zone-in at beginSearch. -1: no stamp. The detour line prints this, not the clock at the hop.
    // The dungeon pass keeps the first pass's value, with landingRefused.
    int32                   landingAgoSec{ -1 };
    // Zone the start node's landing door enters, when this search skipped that door. 0: it did not. Recorded at the
    // skip; installHops copies it onto the walk only when the first hop is the Valkurm <-> Konschtat pair.
    uint16                  refusedDoorTo{};
    // Log only. This search started in Konschtat and deadLine dropped z304 -> Valkurm before the door check.
    bool                    valkurmLineDead{};
    // S415 R29: the node layout (zones on layer 0 and, with warps, layer 1, then North Gustaberg's terrace nodes).
    partylocal::NgNodes     nodes{ MAX_ZONEID, false };
    std::vector<float>      dist;
    std::vector<uint32>     gil;
    std::vector<int32>      via;
    std::vector<uint16>     prev;
    std::vector<position_t> entry;
    std::vector<uint8>      settled;
    std::vector<WarpLink>   links;
    int                     bestGoal{-1};
    float                   bestGoalTime{std::numeric_limits<float>::infinity()};
    uint32                  bestGoalGil{};
    bool                    serviceOver{}; // the over-cap chain used a ship or a dungeon exit
    uint16                  overAt{};
    bool                    rideToGoal{}; // a ferry or airship whose destination is the goal
    uint16                  rideNode{};
    int32                   rideVia{-1};
    float                   rideReal{std::numeric_limits<float>::infinity()};
    std::vector<uint8>      mounted;    // best path into this node is on a rental chocobo
    std::vector<float>      mountEpoch; // dist when that rental started
    std::vector<float>      mountCap;   // seconds of ride from that epoch
    uint8                   level{};
    bool                    chocoboNoted{};
    bool                    outpostNoted{};
    int32                   notes{}; // allied notes, read once at beginSearch while MOVE_SERVICES is on
    uint8                   offered{}; // log only: edge kinds this search priced (travelplan::edgeBit), for the hourly edge line
    // SPELL_FUND_KEEP and HOP_PURSE_CAP (bot_spell_fund.h). Off: fund.on is false and nothing here is read.
    struct Fund
    {
        bool              on{};
        spellfund::Limits limits;
        spellfund::Why    why{ spellfund::Why::Saves };
        std::string_view  goal;      // the spell it saves for. Empty: none
        uint32            reserve{}; // this trip buys that spell: no hop may touch its price
        bool              clocked{}; // the bot is in a party: the free road has to fit leftMs
        int64             leftMs{};
        std::string_view  trip;      // the trip in the log lines
    } fund;
    bool                    second{};   // looks for a road without the refused hops, up to limitSec
    float                   limitSec{}; // real time (spellfund::realSeconds), and so is this search's dist
    std::unique_ptr<Search> paid;       // second: the first search, whose plan stands when this one finds nothing
    std::vector<Planned>    paidHops;   // ...and that plan, on the first search
};

enum class PlanResult : uint8
{
    Pending = 0,
    None,
    Over,
    Ready,
    Same,
};

enum class TouchPhase : uint8
{
    None = 0,
    Going,
    Waiting,
    Done,
};

// One registration for the hop in `at`. The scan runs when the phase is None, then not again until the hop changes.
struct Touch
{
    TouchPhase        phase{TouchPhase::None};
    std::size_t       at{};
    bool              guide{};
    bool              noted{};
    uint32            npcId{};
    uint16            targid{};
    uint8             index{};
    uint8             bit{};
    uint8             set{};
    bool              held{};
    bool              menu{};
    timer::time_point talked{};
    location_t        home{};
    bool              wasZoning{};
    bool              aimed{}; // the guide walk target is the mesh point, worked out once
    position_t        aim{};
};

enum class WarpPhase : uint8
{
    Idle = 0,
    Going,
    Menu,
    Casting,
};

enum class RidePhase : uint8
{
    Idle = 0,
    ToTicket,
    ToDock,
    Waiting,
    Aboard,
};

// The ship or exit hop in `at`. Waiting is a clock compare. The transport event is the server's.
struct RideRun
{
    RidePhase         phase{RidePhase::Idle};
    std::size_t       at{static_cast<std::size_t>(-1)};
    bool              noted{};
    bool              boarded{};
    timer::time_point talked{};
    uint8             tries{}; // ticket and exit talks. kServiceTries drops the hop
    uint32            missCycle{static_cast<uint32>(-1)}; // vanadiel cycle already logged as a miss
    uint32            waitCycle{static_cast<uint32>(-1)}; // cycle whose hold the bot has reached
    bool              waitedBefore{}; // at the hold before departAt in waitCycle
    bool              wasInBerth{};   // stood inside the cuboid before the ship left
    bool              fareNoted{};    // log only: the ticket bought here is in the hourly gil line
};

// The paid hop in `at`. Menu is waiting on the event hook to send the teleport option.
struct WarpRun
{
    WarpPhase         phase{WarpPhase::Idle};
    std::size_t       at{static_cast<std::size_t>(-1)};
    bool              noted{};
    bool              counted{};
    uint32            gilBefore{};
    location_t        home{};
    bool              wasZoning{};
    timer::time_point sent{};
    bool              aimed{};
    position_t        aim{};
};

struct Walk
{
    uint32                  id{};   // S415 R6: the bot (set when the walk is taken), so a far reset can leave the far slice
    bool                    used{};
    xi::ZoneId              goal{};
    std::optional<position_t> resnapOld; // S415 R1: the stand a re-snap replaces, kept until the re-snap answers
    std::vector<Planned>    hops;
    std::size_t             at{};
    timer::time_point       started{};
    timer::time_point       dockApproach{}; // clock for the walk toward a ride that is still ahead
    // MEET_WALK_FIX. The current hop's walking allowance, and when that hop's clock started.
    float                   hopBudgetSec{};
    std::size_t             hopBudgetHop{ static_cast<std::size_t>(-1) };
    timer::time_point       hopClock{};
    timer::time_point       hopFarAt{}; // farPlanAt already folded into hopBudgetSec
    timer::time_point       hopPauseAt{}; // ride wait or a hold; folded into hopClock when walking resumes
    uint16                  hopPauseZone{}; // zone the farm pause started in; a fight or rest that changes zone does not resume
    farmloop::PauseKind     hopPauseKind{ farmloop::PauseKind::None }; // fight and rest drop hops on a zone change; a crossing does not
    bool                    farmDropHops{}; // a fight or rest ended in another zone; drop the hop list after this clock check
    bool                    hopMarkOn{};
    uint8                   hopMarkKind{};
    uint32                  hopMarkLine{};
    uint16                  hopMarkFrom{};
    uint16                  hopMarkTo{};
    timer::time_point       meetTripAt{}; // first install of this meet; a re-plan does not clear it
    float                   meetPausedSec{}; // ride wait, an exit hop, a fight, a rest
    timer::time_point       meetPauseAt{};
    bool                    meetPlanRefuse{};
    float                   meetBudgetSec{};
    uint16                  meetHopCount{};
    bool                    freeRoad{};  // this walk takes a free road instead of a refused hop (bot_spell_fund.h)
    bool                    plannedAlone{}; // the last search began outside a party
    bool                    partyTrip{}; // for the hourly gil line: planned in a party, or toward one
    bool                    keptNoted{}; // ...and its gil is in the hourly line
    bool                    rideKept{}; // RIDE_KEEP: a goal change kept this walk's ride; the landing plans again
    bool                    announced{};
    // First hop of this plan is a landing-door detour (partylocal::landingDetour). 0: it is not. Cleared with the plan.
    uint16                  detourDoor{};
    // landingAgoSec from the search that set detourDoor. -1: no stamp. Cleared with the plan.
    int32                   detourAgoSec{ -1 };
    // Log only. The search that built this plan dropped Konschtat z304. Cleared with the plan.
    bool                    valkurmLineDead{};
    bool                    replanned{};
    bool                    hadFailure{};
    HopKind                 failedKind{HopKind::Line};
    position_t              failedAt{};
    uint8                   refusals{};
    bool                    backing{};
    std::unique_ptr<Search> search;
    bool                    serviceOver{}; // resume copied this before resetting an over-cap search
    float                   overSec{};     // S415 R52: the goal's price when the search went over the cap
    Touch                   touch{};
    WarpRun                 warp{};
    RideRun                 ride{};
    std::vector<uint16>     exitMiss; // dungeon exits that could not be walked this trip
    std::vector<uint16>     rideMiss; // ferries and airships that could not be walked this trip
    std::vector<uint32>     blocked; // line indexes that could not be walked or crossed
    bool                    escaped{}; // already walked out of a zone that cannot reach the goal
    bool                    shipHold{}; // search found no hop, and a pass is missing; stand instead of escaping
    bool                    meshSet{};
    bool                    meshOk{};
    uint32                  meshLine{};
    uint32                  doorLine{}; // previous zone line; a paired return is not crossed until the bot has walked clear of it
    bool                    clearedDoor{};
    position_t              meshAt{};
    position_t              goalAt{};
    std::string             tripWhat{"mission"};
    arbiter::Owner          owner{}; // PLAN_ARBITER_A. Nothing reads this while that switch is off.
    Bot*                    routeBot{};
    PacketSystem*           routePackets{};
    timer::time_point       routeTick{};
    timer::time_point       progressAt{};
    timer::time_point       progressCheck{};
    timer::time_point       stallNotedAt{}; // progressAt of the stand that already logged "stalled at"
    timer::time_point       lineStallAt{};  // S415 R12: progressAt of the stall already counted toward the line's penalty
    bool                    stepOn{};       // a party walk is stepping on from the snapped stand toward the line
    uint32                  stepOnLine{};   // ...for this line index
    std::size_t             stepOnHop{static_cast<std::size_t>(-1)}; // ...and this hop
    bool                    meshFar{};      // the stand was snapped from farther than kMeshResnap: judge it again once near
    bool                    stallRetried{}; // a party walk already took another line after a stall on this trip
    // S415 R2: the far no-stand walk's own route (bot_stall.h FarRoute), for farLine on hop farHop.
    std::vector<position_t> farRoute;
    FarRoute                farKind{ FarRoute::None };
    uint32                  farLine{};
    std::size_t             farHop{ static_cast<std::size_t>(-1) };
    std::size_t             farNext{};   // the route index the current leg starts at
    position_t              farLeg{};    // the last point of the leg handed to PathThrough
    bool                    farLegOn{};
    timer::time_point       farPlanAt{}; // zero: not planned (or the plan waited on the path budget)
    bool                    farStarted{}; // S415 R3: a leg of this route was handed to PathThrough (else a fresh plan: index 0)
    uint8                   farPlans{};   // S415 R3: finished far plans on farLine / farHop (capped, None final; Partial final unless a chain link)
    timer::time_point       farRetryAt{}; // S415 R3: a plan that waited on the path budget goes on no sooner than this
    // S415 R4: chained partials (bot_stall.h farChainLink). farChainOn: the current Partial plan is a link and walked.
    bool                    farChainOn{};
    uint8                   farChain{};      // links taken on farLine / farHop
    float                   farChainEnd{};   // the current link's end, flat to the aim
    float                   farChainBarAt{}; // the bar the current link beat
    // S415 R5: the plain walk to the line (no far route) keeps following the path its last query gave, instead of
    // asking the far search again every second while it still has a path in hand.
    bool                    farPlainOn{};
    int                     farPlainVia{ -1 }; // via this plain path was queried for; -1 is the zone line
    position_t              farPlainDest{};
    // S415 R3: a far plan whose next search waited on the path budget. The searches already paid for are kept
    // and the plan goes on from the next one, so a waiting plan never pays twice for the same search.
    struct FarPending
    {
        bool                    on{};
        uint32                  line{};
        std::size_t             hop{};
        timer::time_point       since{};
        position_t              aim{};
        position_t              from{};
        std::vector<position_t> fwd;
        std::vector<position_t> rev;
        bool                    fwdDone{};
        bool                    fwdOk{};
        bool                    fwdPartial{};
        bool                    revDone{};
        bool                    revOk{};
        bool                    revPartial{};
        bool                    cached{}; // S415 R10: built from gFarCache (not stored again)
        // S415 R11: the plan's start, before the snaps and any wait on them. The searched Full route is stored under
        // the bot's own (raw) cell at this point, the cell the next walker from here looks up. The cache outcome
        // (hit, miss, refused) is counted once per plan, not on every retry after a wait.
        bool                    begun{};
        bool                    firstPlan{};
        std::uint64_t           rawKey{};
        bool                    rawLooked{};  // the raw cell's entry was looked up and missed or refused
        bool                    snapLooked{}; // the snapped start's cell too
        bool                    refusedOne{}; // an entry was found but its start was not reachable
        bool                    via{};        // this plan aims at a via, not the zone line (do not cache it as the line)
        int                     viaIndex{ -1 };
        bool                    viaSteer{};   // a via row is in use: the road bridge stays out
    } farPend;
    // FAR_VIAS. Latched cursor for this hop. aim -1: the committed plan is not a via.
    FarViaRun   vias{};
    int         viasLogged{ -1 };
    uint32      viasLine{};
    std::size_t viasHop{ static_cast<std::size_t>(-1) };
    // FAR_ROAD_BRIDGES. A partial final that dies on a known gap is walked across, then planned again.
    struct RoadCross
    {
        bool                    on{};
        bool                    rev{};
        bool                    failed{}; // this hop already failed the crossing; the old walk runs
        bool                    done{};   // crossed once on this hop; do not cross it again
        bool                    noted{};
        bool                    approach{};
        RoadBridgePhase         phase{ RoadBridgePhase::Mouth };
        int                     index{ -1 };
        uint16                  zone{};
        std::size_t             hop{ static_cast<std::size_t>(-1) };
        uint32                  line{};
        timer::time_point       at{};
        position_t              mouth{};
        position_t              land{};
        std::vector<position_t> pts;
        std::size_t             next{};
        position_t              leg{};
        bool                    legOn{};
        std::int64_t            startedMs{}; // crossing clock; 0 until the samples are walked
        std::int64_t            accountedMs{};
        std::int64_t            pausedMs{}; // fights and other gaps that did not drive the walk
        bool                    retreatLogged{};
    } bridge;
    bool                    standPutOff{}; // FAR_DEEP_SEARCH: a known stand waits for the far plan
    bool                    standBack{};   // ...and that plan failed: this hop takes the stand
    bool                    rejudging{}; // a far None is being judged again near the line (logged when it answers)
    float                   progressDist{};
    position_t              progressPos{}; // where the stall clock last saw the bot moving
    position_t              progressPrev{}; // where the window before this one started
    bool                    progressHasPrev{};
    bool                    progressOn{};
    std::size_t             progressHop{static_cast<std::size_t>(-1)};
    uint32                  progressPlan{}; // stallLeg when progressAt was started
    uint32                  stallLeg{};     // bumps on a new hop, a new plan, and a fallback
    bool                    fallbackWarp{}; // this hop is the fallback warp; landing starts a fresh search
    bool                    pastOut{};      // already asked to leave a [S] zone on this walk
    timer::time_point       holdFallback{};
    xi::ZoneId              holdZone{};
    float                   hopFromFlat{ -1.0f }; // WALKS2 fix: flat distance to this hop's line when the hop was announced
    std::int64_t            deadRefusedMs{};      // WALKS2 fix: the dead line's crossing was first refused then (0: not waiting)
    uint16                  deckZone{}; // voyage zone this walk is waiting out; 0 when not aboard without a ride hop
    timer::time_point       deckSince{}; // when deckZone was first set
    bool                    deckGaveUp{}; // the voyage cap elapsed; the old fallback may run
    bool                    meetServed{}; // this party search has had a plan slot; read by the "meet waiting:" line only
    // S415 R7: the planner's FIFO (bot_path_share.h planFirstOrder). planSince: when this walk's search first asked
    // for a plan slot (zero: no search waiting or in progress); kept until the search finishes, so a plan in progress
    // keeps its place. planSlices: slices this search has had (0: not started; > 0: continuing, bot_path_share.h
    // PlanWindow::room).
    timer::time_point       planSince{};
    uint16                  planSlices{};
    // S415 R8: planAsk: the last tick this walk asked the planner (a slice ask in resume, or a memberPlan gate refusal).
    // A waiter is live only while it keeps asking (bot_path_share.h planWaiterLive); routeTick is not used, since a
    // fight pause and every early return of routeToZone refresh it. planGate: refused at the memberPlan gate, no
    // search yet.
    timer::time_point       planAsk{};
    bool                    planGate{};
    std::size_t             dismountHop{static_cast<std::size_t>(-1)};
    timer::time_point       dismountAt{};
};

// Counted per trip. dropRoute keeps it so the next zone of the same trip still counts.
struct Fallback
{
    uint8 count{};
    bool  rest{};
    bool  restLogged{};
};

std::vector<Edge>                 gEdges;
std::vector<std::vector<uint32>>  gExits;
std::vector<uint8>                gLoaded;
// lineId -> index of the first gEdges entry with that id, so edgeByLine does not scan gEdges.
// gEdges only grows (loadZone push_backs, nothing erases), and loadZone inserts here in the
// same step, so the index never goes stale. try_emplace keeps the first match, as the old scan did.
std::unordered_map<uint32, uint32> gLineIndex;
std::map<uint32, Walk>            gWalks;
// S415 R40: each bot's last stand snap to a zone line (line index, when), for the inviter's line hold (routeLineNear).
// One row per bot that ever walked a line; overwritten, never needs a sweep.
std::unordered_map<uint32, std::pair<uint32, timer::time_point>> gLineSnaps;
std::map<uint32, Fallback>        gFallback;
std::set<uint16>                  gGuideMiss; // a survival guide in this zone could not be walked to (GUIDE_MISS_SHARED off)
// GUIDE_MISS_SHARED on: per zone and bot, 3 bots inside 10 minutes close it, and the closing expires.
travelplan::GuideMisses           gGuideMisses;
std::set<uint16>                  gCrystalMiss; // a home point index the mesh walk could not reach
// Per bot, until about 10 minutes pass, they change zones, or they register that crystal.
struct CrystalSkip
{
    timer::time_point at{};
    uint16            zone{};
};
constexpr auto kCrystalSkipFor = std::chrono::minutes(10);
std::map<uint16, std::map<uint32, CrystalSkip>> gCrystalMissBy;
std::map<uint32, uint16>                        gCrystalZone; // last zone, so a zone change drops that bot's skips
struct CityStuck
{
    uint16            zone{};
    uint8             count{}; // stuck failures of a starter or solo walk in this city, in a row
    timer::time_point at{};    // the last one; an old stuck does not count toward the pair
};
std::map<uint32, CityStuck>       gCityStuck;
// S415 R5: the planner's own per-tick search time (bot_path_share.h PlanWindow), not a wall-clock window.
pathshare::PlanWindow             gPlanWindow;
timer::time_point                 gPlanOpen{}; // start of the resume() slice running now; zero when none
// S415 R5: the far zone-line plans' own slice (bot_path_share.h FarSlice). S415 R10: adaptive (kFarCapsR10).
// S415 R11: the head-wait bound (kFarCapsR11) is off for now: its audit found a held head freezes the window and
// continuing asks reset its clock. headWaitMs = 0 is the R10 rule.
pathshare::FarSlice               gFarSlice{ pathshare::FarCaps{ .perTick = 1, .perSecond = 15, .maxTick = 6, .window = 12, .headWaitMs = 0 } };
// S415 R10: successful (Full) far routes per zone line and start cell (bot_path_share.h FarRouteCache).
struct FarCached
{
    position_t              from{};
    position_t              aim{};
    std::vector<position_t> fwd;
};
pathshare::FarRouteCache<FarCached> gFarCache;

// S415 R12: the learned per-line stall penalty (bot_stall.h LineStall), by gEdges index. This process only.
std::unordered_map<uint32, LineStall> gLineStalls;

// The line's learned seconds now. 0 for a line that never stalled. S415 R13: never part of the search's costs; it only
// orders candidate lines (nearestExit). A row that decayed away is dropped here.
auto linePenalty(const uint32 index, const int64 nowMs) -> float
{
    if (gLineStalls.empty())
    {
        return 0.0f;
    }
    const auto it = gLineStalls.find(index);
    if (it == gLineStalls.end())
    {
        return 0.0f;
    }
    if (lineStallForgotten(it->second, nowMs))
    {
        gLineStalls.erase(it);
        return 0.0f;
    }
    return lineStallPenaltyAt(it->second, nowMs);
}

// PARTY_CAMP_ROAD_FIX (bot_road_pen.h): the same score fed only by party-type walks' stalls, read by the camp pick's road
// test. Empty while the switch is off.
std::unordered_map<uint32, LineStall> gPartyLineStalls;

auto partyLinePenalty(const uint32 index, const int64 nowMs) -> float
{
    if (gPartyLineStalls.empty())
    {
        return 0.0f;
    }
    const auto it = gPartyLineStalls.find(index);
    if (it == gPartyLineStalls.end())
    {
        return 0.0f;
    }
    if (lineStallForgotten(it->second, nowMs))
    {
        gPartyLineStalls.erase(it);
        return 0.0f;
    }
    return lineStallPenaltyAt(it->second, nowMs);
}
struct FarCacheMinute
{
    int64 hits{};     // plans built from a cached route (no far search)
    int64 misses{};   // first plans on a hop with no live entry for the line and cell
    int64 refused{};  // an entry the bot could not reach in a straight walk along the mesh (moveAlongSurface)
                      // S415 R11: hits, misses and refusals are counted once per plan (not per retry after a wait)
    int64 stores{};   // Full routes stored
} gFarCacheMinute;
// S415 R5: route searches refused a plan slot, one per bot per tick ("planner waited" on the minute line).
uint64                            gWaitedTick{};
std::set<uint32>                  gWaitedBots;
int64                             gMinuteWaited{};
// S415 R7: plans started (first slice), finished (any end but Pending) and slices run this minute.
int64                             gMinuteStarted{};
int64                             gMinuteFinished{};
int64                             gMinuteSlices{};
// S415 R8: searches dropped unfinished, slices from the reserved share, and slice cost this minute.
int64                             gMinuteAbandoned{};
int64                             gMinuteReserved{};
pathshare::SliceStats             gSliceStats;
// S415 R9: values that cannot change inside one planner slice, read once when resumeSearch opens it. Outside a slice
// (open false) the helpers below read the settings / char var as before.
struct SliceMemo
{
    bool   open{};
    bool   services{};  // moveServicesOn()
    bool   ships{};     // moveShipsOn() (resumeSearch reads it from here)
    uint32 racedChar{}; // pickStable's "[ChocoGame]NextEntryTime" for this char, read once per slice
    int8   raced{ -1 };
};
SliceMemo gSliceMemo;

auto planServicesOn() -> bool
{
    return gSliceMemo.open ? gSliceMemo.services : moveServicesOn();
}
// Inside resume(): a search reset there is its own end (installHops, Over), not an abandoned one.
int                               gResumeDepth{};

auto tickKey(const timer::time_point tick) -> uint64
{
    return static_cast<uint64>(tick.time_since_epoch().count());
}

auto tickMs(const timer::time_point tick) -> int64
{
    return static_cast<int64>(std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count());
}

// This bot does not use the zone's Survival Guide (as a warp origin or to register it).
// GUIDE_MISS_SHARED off: the old set, one miss for every bot until restart. On: bot_travel_plan.h GuideMisses.
auto guideMissed(const uint16 zone, const uint32 charId) -> bool
{
    if (!guideMissSharedOn())
    {
        return gGuideMiss.contains(zone);
    }
    return gGuideMisses.skips(zone, charId, tickMs(timer::now()));
}

// Log only (bot_travel_plan.h RideLedger). Defined with the ride table.
void noteRideWalkGone(uint32 id, const Walk& walk);

// S415 R6: the bot no longer waits on a far search (walk erased, far state reset, pending plan dropped).
void leaveFarSlice(const uint32 id)
{
    if (id != 0)
    {
        gFarSlice.leave(id, tickMs(timer::now()));
    }
}

// Every erase of a walk goes through here, so a walk that ends never keeps the head of the far queue.
void eraseWalk(const uint32 id)
{
    leaveFarSlice(id);
    if (const auto it = gWalks.find(id); it != gWalks.end())
    {
        if (it->second.search != nullptr && gResumeDepth == 0)
        {
            ++gMinuteAbandoned; // S415 R8
        }
        noteRideWalkGone(id, it->second);
    }
    gWalks.erase(id);
}

// How often a bot away from players thinks: AWAY_THINK_EVERY logic ticks of 400 ms.
auto thinkCadenceMs() -> int64
{
    return static_cast<int64>(awayThinkEvery()) * 400;
}

// S415 R7: a walk waits for the planner (or holds an unfinished plan) and is still driven: it asked within
// max(10 s, three think intervals). A walk nobody drives any more is not a waiter.
// S415 R8: "driven" is the planner ask (planAsk), not routeTick, and only a pending search or the memberPlan gate
// counts as waiting (an empty hop list does not). bot_path_share.h planWaiterLive.
auto planLiveMs() -> int64
{
    return std::max<int64>(10000, thinkCadenceMs() * 3);
}

auto planAskFresh(const Walk& walk, const timer::time_point now) -> bool
{
    return walk.planAsk != timer::time_point{} && now - walk.planAsk <= std::chrono::milliseconds(planLiveMs());
}

auto planLive(const Walk& walk, const timer::time_point now) -> bool
{
    if (!walk.used || walk.planAsk == timer::time_point{})
    {
        return false;
    }
    const auto sinceAsk = static_cast<int64>(std::chrono::duration_cast<std::chrono::milliseconds>(now - walk.planAsk).count());
    return pathshare::planWaiterLive(walk.planSince != timer::time_point{}, walk.search != nullptr, walk.planGate, sinceAsk, planLiveMs());
}

// S415 R8: every drop of a search outside resume() goes through here. A search that was not finished counts as
// abandoned, and the walk leaves the planner's FIFO (planSince, planGate): before R8 the voyage deck dropped the search
// and kept planSince, and the empty hop list then counted as a waiter for as long as the bot stood on the deck.
void dropSearch(Walk& walk)
{
    if (walk.search != nullptr && gResumeDepth == 0)
    {
        ++gMinuteAbandoned;
    }
    walk.search.reset();
    walk.planSince  = {};
    walk.planSlices = 0;
    walk.planGate   = false;
}

auto planLimitNs() -> int64
{
    return static_cast<int64>(movePlanMs()) * 1000000;
}

auto planOpenNs() -> int64
{
    if (gPlanOpen == timer::time_point{})
    {
        return 0;
    }
    return static_cast<int64>(std::chrono::duration_cast<std::chrono::nanoseconds>(timer::now() - gPlanOpen).count());
}

// The planner's MOVE_PLAN_MS for this tick is used up, counting the slice in progress.
auto planOver() -> bool
{
    return gPlanWindow.over(planOpenNs(), planLimitNs());
}

void notePlannerWait(const uint32 id, const timer::time_point tick)
{
    if (gWaitedTick != tickKey(tick))
    {
        gWaitedTick = tickKey(tick);
        gWaitedBots.clear();
    }
    if (gWaitedBots.insert(id).second)
    {
        ++gMinuteWaited;
    }
}

enum class Cross : uint8
{
    Went = 0,
    No,
    Held,
};

auto tagOf(const uint32 id) -> std::string
{
    std::string tag(4, '\0');
    for (int i = 0; i < 4; ++i)
    {
        tag[static_cast<std::size_t>(i)] = static_cast<char>((id >> (8 * i)) & 0xFF);
    }
    return tag;
}

// Mog-house tags enter or leave a mog house. They are not travel edges. 0x05e_maprect.cpp:165-168.
auto isMog(const std::string_view tag) -> bool
{
    return tag.size() >= 3 && (tag.substr(0, 3) == "zmr" || tag.substr(0, 3) == "zms");
}

auto zoneIndex(const xi::ZoneId zone) -> int
{
    const auto id = static_cast<uint16>(zone);
    if (id >= MAX_ZONEID)
    {
        return -1;
    }
    return static_cast<int>(id);
}

auto zoneLabel(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("zone {}", static_cast<uint16>(zone));
}

// LVL18_FIX. A party-meet search does not enter a zone of this bot's road-hunt deaths.
// Unpartied level 18 only. One lookup for this bot. The first skipped edge into a zone logs.
auto skipRoadDeathZone(const CCharEntity* PChar, const uint16 zone, const uint16 goal, const std::string_view what) -> bool
{
    if (PChar == nullptr || what != "party" || !lvl18FixOn())
    {
        return false;
    }
    const bool inParty = PChar->PParty != nullptr;
    const int  level   = static_cast<int>(PChar->GetMLevel());
    if (inParty || level != kLvl18Level)
    {
        return false;
    }
    const auto nowSec  = std::chrono::duration_cast<std::chrono::seconds>(timer::now().time_since_epoch()).count();
    const bool blocked = lvl18DeathBook().blocks(PChar->id, zone, goal, nowSec);
    if (!lvl18SkipRoad(true, inParty, level, true, blocked))
    {
        return false;
    }
    if (lvl18DeathBook().takeTell(PChar->id, zone))
    {
        ShowInfoFmt("bots: {} takes another road: {} cooling", PChar->getName(), zoneLabel(static_cast<xi::ZoneId>(zone)));
    }
    return true;
}

// A past landing is not a step on the way somewhere else. A free-time errand never enters the past.
// A mission whose goal is in the past still may.
auto blocksPast(const xi::ZoneId to, const xi::ZoneId goal, const std::string_view what) -> bool
{
    if (!pastZone(to))
    {
        return false;
    }
    if (moveFreeLabel(what))
    {
        return true;
    }
    return !pastZone(goal);
}

void ensureStore()
{
    if (gLoaded.size() == MAX_ZONEID)
    {
        return;
    }
    gLoaded.assign(MAX_ZONEID, 0);
    gExits.assign(MAX_ZONEID, {});
}

void rememberZoneType(uint16 id, xi::ZoneType type);
void rememberZoneMisc(uint16 id, bool found, xi::ZoneMisc misc);

// One zone's outbound lines. Same-zone lines are omitted. The file is the one LoadZoneLines reads.
void loadZone(const uint16 id, const bool quiet = false)
{
    ensureStore();
    if (id >= MAX_ZONEID || gLoaded[id] != 0)
    {
        return;
    }
    gLoaded[id] = 1;

    const auto zone     = static_cast<xi::ZoneId>(id);
    const auto settings = xi::data::loadZoneFile<ZoneSettingsDataset>(zone);
    if (!settings)
    {
        rememberZoneType(id, xi::ZoneType::Unknown);
        rememberZoneMisc(id, false, xi::ZoneMisc{});
        return;
    }
    rememberZoneType(id, settings->Type);
    rememberZoneMisc(id, true, settings->Misc);
    for (const auto& line : settings->ZoneLines)
    {
        const auto tag = tagOf(line.Id);
        if (tag.size() != 4 || isMog(tag) || line.DestinationZone == zone)
        {
            continue;
        }
        if (zoneIndex(line.DestinationZone) < 0)
        {
            continue;
        }
        Edge edge;
        edge.lineId      = line.Id;
        edge.tag         = tag;
        edge.from        = zone;
        edge.to          = line.DestinationZone;
        edge.origin      = line.Origin;
        edge.destination = line.Destination;
        edge.scaleX      = line.ScaleX;
        edge.scaleZ      = line.ScaleZ;
        // LINE_CROSS_FIX: lineBlocked closes this line to every walk that is not behind a real player.
        edge.cutOff = partylocal::islandLanding(lineCrossFixOn(), id, static_cast<uint16>(edge.to), edge.lineId);
        if (edge.cutOff)
        {
            ShowInfoFmt("bots: zone line {} {} {}->{} closed to walks (its landing is cut off; a walk behind a real player keeps it)", edge.tag, edge.lineId, id,
                        static_cast<uint16>(edge.to));
        }
        gExits[id].push_back(static_cast<uint32>(gEdges.size()));
        gLineIndex.try_emplace(edge.lineId, static_cast<uint32>(gEdges.size()));
        gEdges.push_back(std::move(edge));
    }
    // Same files LoadZoneLines reads (data/zones/<zone>/zone.yaml). Mog and same-zone lines are not edges.
    if (!quiet && gExits[id].empty())
    {
        ShowInfoFmt("bots: {} has no zone lines", zoneLabel(zone));
    }
}

// Lower Jeuno, Upper Jeuno, Port Jeuno, and Ru'Lude Gardens are one city. A citizen
// home is Lower Jeuno. Leaving it walks across at least one of the other three.
auto jeunoHome(const xi::ZoneId zone) -> bool
{
    switch (zone)
    {
        case xi::ZoneId::LowerJeuno:
        case xi::ZoneId::UpperJeuno:
        case xi::ZoneId::PortJeuno:
        case xi::ZoneId::RuludeGardens:
            return true;
        default:
            return false;
    }
}

// While a plan is running this points at its file counter. A null pointer is an unlimited read
// (startup footReach). A plan that is out of files gets nullopt and resumes next slice.
int* gFileLoads = nullptr;

auto zoneTypeSeen() -> std::vector<uint8>&
{
    static std::vector<uint8> seen;
    return seen;
}

auto zoneTypeMasks() -> std::vector<xi::ZoneType>&
{
    static std::vector<xi::ZoneType> masks;
    return masks;
}

void rememberZoneType(const uint16 id, const xi::ZoneType type)
{
    if (id >= MAX_ZONEID)
    {
        return;
    }
    auto& seen  = zoneTypeSeen();
    auto& masks = zoneTypeMasks();
    if (seen.size() != MAX_ZONEID)
    {
        seen.assign(MAX_ZONEID, 0);
        masks.assign(MAX_ZONEID, xi::ZoneType::Unknown);
    }
    masks[id] = type;
    seen[id]  = 1;
}

// S415 R9: zoneutils::CanZoneUseMisc is not a table read. It calls xi::data::loadZoneFile, which opens
// ./modules/init.txt, stats every module's data path, stats and reads data/zones/<zone>/zone.yaml and decodes it,
// on every call (server src/map/data/loader.h; before the YAML move it was a DB query). relaxLine asked it for every
// zone line it priced, so each settled zone node paid several file reads and YAML decodes: the ~470 us per node
// seen live. The answer only depends on the zone file, so the mask is read once per zone per process. The result
// is the same as CanZoneUseMisc: no file is false for every flag.
enum class MiscSeen : uint8
{
    Unread = 0,
    Read,
    NoFile,
};

auto zoneMiscSeen() -> std::vector<MiscSeen>&
{
    static std::vector<MiscSeen> seen;
    return seen;
}

auto zoneMiscMasks() -> std::vector<xi::ZoneMisc>&
{
    static std::vector<xi::ZoneMisc> masks;
    return masks;
}

// Zone file reads made for the misc mask (first use of a zone in this process). The minute line's "misc files".
int64 gMinuteMiscFiles{};

void rememberZoneMisc(const uint16 id, const bool found, const xi::ZoneMisc misc)
{
    if (id >= MAX_ZONEID)
    {
        return;
    }
    auto& seen  = zoneMiscSeen();
    auto& masks = zoneMiscMasks();
    if (seen.size() != MAX_ZONEID)
    {
        seen.assign(MAX_ZONEID, MiscSeen::Unread);
        masks.assign(MAX_ZONEID, xi::ZoneMisc{});
    }
    seen[id]  = found ? MiscSeen::Read : MiscSeen::NoFile;
    masks[id] = misc;
}

// zoneutils::CanZoneUseMisc with the zone file read once.
auto zoneUsesMisc(const xi::ZoneId zone, const xi::ZoneMisc misc) -> bool
{
    const auto id = static_cast<uint16>(zone);
    if (id >= MAX_ZONEID)
    {
        return zoneutils::CanZoneUseMisc(zone, misc);
    }
    auto& seen = zoneMiscSeen();
    if (seen.size() != MAX_ZONEID || seen[id] == MiscSeen::Unread)
    {
        ++gMinuteMiscFiles;
        if (const auto settings = xi::data::loadZoneFile<ZoneSettingsDataset>(zone))
        {
            rememberZoneMisc(id, true, settings->Misc);
        }
        else
        {
            rememberZoneMisc(id, false, xi::ZoneMisc{});
        }
    }
    if (zoneMiscSeen()[id] != MiscSeen::Read)
    {
        return false;
    }
    return (zoneMiscMasks()[id] & misc) == misc;
}

auto zoneMountOk(const xi::ZoneId zone) -> bool
{
    return zoneUsesMisc(zone, xi::ZoneMisc::Mount);
}

// The type bit, from the live zone or from zone.yaml. Cached. loadZone is not called: that would
// push gEdges while a caller still holds an element. An unloaded dungeon used to look like a field,
// so a shop still walked King Ranperre's Tomb and then stalled.
// nullopt: the plan is out of file reads. The caller waits a slice and asks again.
auto zoneTypeMask(const xi::ZoneId zone) -> std::optional<xi::ZoneType>
{
    const auto id = static_cast<uint16>(zone);
    if (id >= MAX_ZONEID)
    {
        return xi::ZoneType::Unknown;
    }
    auto& seen  = zoneTypeSeen();
    auto& masks = zoneTypeMasks();
    if (seen.size() != MAX_ZONEID)
    {
        seen.assign(MAX_ZONEID, 0);
        masks.assign(MAX_ZONEID, xi::ZoneType::Unknown);
    }
    if (seen[id] != 0)
    {
        return masks[id];
    }
    if (const auto* area = zoneutils::GetZone(zone); area != nullptr)
    {
        rememberZoneType(id, area->GetTypeMask());
        return masks[id];
    }
    if (gFileLoads != nullptr && *gFileLoads >= kFilesPerPlan)
    {
        return std::nullopt;
    }
    if (gFileLoads != nullptr)
    {
        ++*gFileLoads;
    }
    xi::ZoneType type = xi::ZoneType::Unknown;
    if (const auto settings = xi::data::loadZoneFile<ZoneSettingsDataset>(zone))
    {
        type = settings->Type;
        rememberZoneMisc(id, true, settings->Misc);
    }
    else
    {
        rememberZoneMisc(id, false, xi::ZoneMisc{});
    }
    rememberZoneType(id, type);
    return type;
}

// A dungeon zone. The zone-line coordinates sit close together, so a straight line
// prices King Ranperre's Tomb and Oldton Movalpolos as a shortcut. The walk does not finish them.
// nullopt means the type is not known yet. It is not "not a dungeon".
auto dungeonZone(const xi::ZoneId zone) -> std::optional<bool>
{
    const auto type = zoneTypeMask(zone);
    if (!type)
    {
        return std::nullopt;
    }
    return (*type & xi::ZoneType::Dungeon) != xi::ZoneType::Unknown;
}

// Straight line out of Jeuno is 18 to 23 minutes for every nation except San d'Oria.
// The walk across the four city zones and then the fields runs past the 30 minute hop cap.
// 1.25 only withholds the last fifth. 1.7 withholds a straight line past about 17.6 minutes.
constexpr float kJeunoSlack = 1.7f;

// The 1.7 cap is a citizen whose home is Jeuno, on both legs and every replan.
// The home is citizenHomeZone. The zone this plan started in is a different fact:
// the way home from San d'Oria starts in San d'Oria, and a Bastok citizen walks back from Lower Jeuno.
auto jeunoCitizen(const std::string_view what, const uint32 charId) -> bool
{
    return what == "citizen" && jeunoHome(citizenHomeZone(charId));
}

auto yalmsPerSecond(const CCharEntity* PChar) -> float
{
    const float raw = PChar != nullptr ? static_cast<float>(PChar->GetSpeed()) : 0.0f;
    // moveToward's owner reports twice GetSpeed. Courtesy near a player is BotPathOwner, not this estimate.
    const float speed = raw > 0.0f ? raw * 2.0f : 80.0f;
    return speed * kYalmsPerSpeed;
}

// Straight line, not the navmesh. The mesh query is the one guardWalk does for the hop being walked.
// A full pair matrix for every line does not fit the plan budget.
auto walkSeconds(const CCharEntity* PChar, const position_t& from, const position_t& to) -> float
{
    const float speed = yalmsPerSecond(PChar);
    if (speed <= 0.0f)
    {
        return kZoneSeconds;
    }
    return distance(from, to, true) / speed;
}

auto rentalChocobo(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->StatusEffectContainer == nullptr)
    {
        return false;
    }
    const auto* effect = PChar->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::Mounted);
    // xi.mount.CHOCOBO is 0. A personal chocobo sets a sub power, so this is a rental.
    return effect != nullptr && effect->GetPower() == 0 && effect->GetSubPower() == 0;
}

// rental_chocobo.lua: 15 minutes under 20, else 30 plus CHOCOBO_RIDING_TIME. Seconds still on the effect when already mounted.
auto rideSeconds(const CCharEntity* PChar) -> float
{
    if (PChar == nullptr)
    {
        return 15.0f * 60.0f;
    }
    float minutes = PChar->GetMLevel() >= 20 ? 30.0f : 15.0f;
    if (PChar->GetMLevel() >= 20)
    {
        minutes += static_cast<float>(PChar->getMod(xi::Mod::CHOCOBO_RIDING_TIME));
    }
    return minutes * 60.0f;
}

auto rideLeft(const CCharEntity* PChar) -> float
{
    if (!rentalChocobo(PChar))
    {
        return rideSeconds(PChar);
    }
    const auto* effect = PChar->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::Mounted);
    if (effect == nullptr)
    {
        return 0.0f;
    }
    const auto end  = effect->GetStartTime() + effect->GetDuration();
    const auto left = std::chrono::duration_cast<std::chrono::seconds>(end - timer::now());
    return left.count() > 0 ? static_cast<float>(left.count()) : 0.0f;
}

// required: a real player's follow. The shared path budget must not keep that search from ever starting.
auto planAskFor(const bool required, const bool continuing) -> pathshare::PlanAsk
{
    pathshare::PlanAsk ask;
    ask.maxPlans   = static_cast<int>(movePlansPerTick());
    ask.limitNs    = planLimitNs();
    ask.minSlices  = static_cast<int>(std::min<uint32>(movePlanMinSlices(), 1000));
    ask.continuing = continuing;
    ask.budgetRoom = !pathbudget::over();
    ask.required   = required;
    // S415 R9: the reserve stops at PATH_BUDGET_MS + MOVE_PLAN_MS of shared path time this tick.
    ask.reserveRoom = !pathbudget::overBy(planLimitNs());
    return ask;
}

// One slice of the planner (bot_path_share.h PlanWindow::grant).
// S415 R5: the 2 ms is the planner's own search time this tick (gPlanWindow), so another bot's think between
// two plans (a far zone-line search above all) no longer closes it.
// S415 R7: a plan in progress (continuing) is not one of the MOVE_PLANS_PER_TICK new plans; only the 2 ms bounds it.
// S415 R8: the first MOVE_PLAN_MIN_SLICES slices of a tick do not ask PATH_BUDGET_MS (the bots in a real player's
// zone think first and used to spend it all, leaving the planner ~1 slice per tick). After them a slice needs budget
// room, or is the tick's one real-player follow past a spent budget (more would let several followers blow the
// budget every tick). A budget refusal is a deferred query, as before.
auto takePlanSlot(const timer::time_point tick, const bool required = false, const bool continuing = false) -> pathshare::PlanGrant
{
    const auto grant = gPlanWindow.grant(tickKey(tick), planAskFor(required, continuing));
    if (grant == pathshare::PlanGrant::Budget)
    {
        pathbudget::noteDefer();
    }
    return grant;
}

auto granted(const pathshare::PlanGrant grant) -> bool
{
    return grant != pathshare::PlanGrant::No && grant != pathshare::PlanGrant::Budget;
}

// True when this tick can still start a search. Does not take the slot; resume() does.
auto planRoom(const timer::time_point tick, const bool required = false) -> bool
{
    const auto grant = gPlanWindow.grant(tickKey(tick), planAskFor(required, false), true);
    if (grant == pathshare::PlanGrant::Budget)
    {
        pathbudget::noteDefer();
    }
    return granted(grant);
}

// A party trip that failed stands and tries again after the zone-loop hold. It does not travel.
constexpr auto kPartyRetry = std::chrono::seconds(60);
// A member does not search again for a pfollow or camp goal inside this gap.
constexpr auto kMemberSearchGap = std::chrono::seconds(10);

std::map<uint32, timer::time_point> gClosedHold;

// A search that already returned no hop for this goal. The row is not a reason to skip the first search:
// an outpost, a ferry, or a warp can still cross. It only stops a later tick from planning that miss again.
struct ShipDrop
{
    xi::ZoneId        goal{};
    timer::time_point at{};
};

std::map<uint32, ShipDrop> gShipDrop;
// char id in the high 32, start zone in the next 16, goal in the low 16.
// Set only when the plan is already over the cap before the walk starts. A wall-clock
// cap mid-trip does not write one: the bot may be closer on the next try.
// endRoute clears the 60s party hold and must not clear this. Logout does.
// The window is moveHopMinutes.
std::map<uint64, timer::time_point> gHopDeny;

// SPELL_FUND_KEEP, HOP_PURSE_CAP: char id -> the goals whose free road failed it in the last hour.
std::map<uint32, spellfund::FailedRoads> gFreeRoadFailed;

void noteFreeRoad(const uint32 id);

auto hopDenyKey(const uint32 id, const uint16 from, const uint16 goal) -> uint64
{
    return (static_cast<uint64>(id) << 32) | (static_cast<uint64>(from) << 16) | goal;
}

void noteUnboardedRide(const Walk& walk, const std::string_view name, const std::string_view why);
std::map<uint32, timer::time_point> gMemberSearch; // when this member last started a pfollow or camp search

// One list. Party labels and the free-time labels both refuse the instant hop.
// "party" is on the list only while MOVE_PARTY is on. MOVE_MISSIONS alone still takes the fallback hop.
// A citizen trip is closed too. It does not take the 60s party hold.
auto closedTrip(const std::string_view what) -> bool
{
    if (what == "party")
    {
        return movePartyOn();
    }
    return what == "citizen" || what == "pfollow" || what == "camp" || what == "recruit" || what == "starter" || what == kazhamride::kLabel || moveFreeLabel(what);
}

auto partyClosed(const std::string_view what) -> bool
{
    if (what == "citizen")
    {
        return false;
    }
    return closedTrip(what);
}

// A walk to a real player. Pool pfollow stays a closed trip. This one may take the 60s instant hop.
auto realFollow(const Walk& walk) -> bool
{
    return (walk.tripWhat == "pfollow" || walk.tripWhat == "follow") && walk.routeBot != nullptr && walk.routeBot->playerFollowParty != 0;
}

// Follow and camp each search on their own. The 10s gap is per member, not per party.
auto memberPlan(const std::string_view what) -> bool
{
    return what == "pfollow" || what == "camp";
}

auto failRoute(const uint32 id, const std::string_view name, const std::string_view why) -> RouteMove
{
    // The fallback count is per trip. dropRoute keeps it for the next zone of that trip.
    // A failed closed trip drops it, or the next pfollow stalls once and gives up.
    bool        dropFallback = false;
    std::string label        = "walk";
    if (const auto it = gWalks.find(id); it != gWalks.end())
    {
        // The hop-cap deny is not written here. Only an up-front plan that is already
        // over the cap records it. A wall-clock failure just ends this walk.
        noteUnboardedRide(it->second, name, fmt::format("route failed: {}", why));
        if (partyClosed(it->second.tripWhat))
        {
            gClosedHold[id] = timer::now() + kPartyRetry;
        }
        dropFallback = closedTrip(it->second.tripWhat);
        if (it->second.tripWhat == "party" && meetKeepsTripOn())
        {
            noteMeetWalkFailed(id);
        }
        noteFreeRoad(id);
        if (!it->second.tripWhat.empty())
        {
            label = it->second.tripWhat;
        }
    }
    ShowInfoFmt("bots: {} route failed ({}): {}", name, label, why);
    noteWalkTrouble(id, timer::now()); // S415 R15: PARTY_LOCAL_FIRST reads it (recorded either way)
    eraseWalk(id);
    if (dropFallback)
    {
        gFallback.erase(id);
    }
    return RouteMove::Failed;
}

auto gilOf(const CCharEntity* PChar) -> uint32;
auto tripLiteral(const std::string& what) -> const char*;

// The walk in hand failed on a free road.
void noteFreeRoad(const uint32 id)
{
    if (const auto it = gWalks.find(id); it != gWalks.end() && it->second.freeRoad)
    {
        gFreeRoadFailed[id].note(static_cast<uint16>(it->second.goal), tickMs(timer::now()));
    }
}

// What this bot may pay on this trip. routeBot is valid inside routeToZone, which every caller runs under.
auto fundOf(const Walk& walk, CCharEntity* PChar) -> Search::Fund
{
    Search::Fund out;
    if ((!spellFundOn() && !hopPurseCapOn()) || walk.routeBot == nullptr || PChar == nullptr)
    {
        return out;
    }
    const auto& bot       = *walk.routeBot;
    const auto  saves     = spellFundOn() ? spellSavings(*walk.routeBot, PChar, walk.routeTick) : SpellSavings{};
    const auto  gil       = gilOf(PChar);
    out.goal              = saves.need != 0 ? saves.goal : std::string_view{};
    out.reserve           = walk.tripWhat == "shop" ? saves.buying : 0u;
    out.limits.purse      = gil;
    out.limits.halfPurse  = hopPurseCapOn();
    out.limits.saves      = saves.need != 0 && out.reserve == 0; // the reserve is stricter where it counts
    out.limits.spare      = gil > saves.need ? gil - saves.need : 0u;
    out.on                = saves.need != 0 || out.limits.halfPurse;
    const auto           failed = gFreeRoadFailed.find(PChar->id);
    spellfund::TripFacts facts;
    facts.label      = walk.tripWhat;
    facts.player     = bot.withPlayer || bot.playerFollowParty != 0 || partyHasRealPlayer(PChar->PParty);
    facts.inParty    = PChar->PParty != nullptr;
    out.trip         = walk.tripWhat == "party" ? "meet" : std::string_view(tripLiteral(walk.tripWhat));
    if (facts.inParty)
    {
        const auto clock = partyClock(bot, PChar, walk.routeTick);
        facts.clockKnown = clock.leftMs.has_value();
        facts.leftMs     = clock.leftMs.value_or(0);
        facts.needed     = clock.needed;
        out.clocked      = facts.clockKnown;
        out.leftMs       = facts.leftMs;
        if (clock.trip != nullptr)
        {
            out.trip = clock.trip;
        }
    }
    facts.stuck      = walk.replanned || walk.escaped;
    facts.roadFailed = failed != gFreeRoadFailed.end() && failed->second.lately(static_cast<uint16>(walk.goal), tickMs(timer::now()));
    out.why          = spellfund::exempt(facts);
    return out;
}

// The gil no hop may touch: the price of the scroll this trip buys.
auto buyReserve(const Walk& walk, CCharEntity* PChar) -> uint32
{
    return spellFundOn() && walk.tripWhat == "shop" ? fundOf(walk, PChar).reserve : 0u;
}

// second: walk.search found a plan with a refused hop, and this one looks for a road without. It and the dungeon pass keep
// what the first search decided.
void beginSearch(Walk& walk, CCharEntity* PChar, const bool dungeonPass = false, const bool second = false)
{
    const bool again = (dungeonPass || second) && walk.search != nullptr;
    // S415 R8: a search replaced before it finished is abandoned. A wait that stopped asking the planner (a hold, a
    // fight, the closed-trip hold) is not kept: the FIFO place restarts at this search's first ask.
    if (walk.search != nullptr && gResumeDepth == 0)
    {
        ++gMinuteAbandoned;
    }
    if (walk.planSince != timer::time_point{} && !planAskFresh(walk, timer::now()))
    {
        walk.planSince = {};
    }
    walk.planGate    = false;
    walk.meetServed  = false;
    walk.overSec     = 0.0f; // S415 R52c (review 11): no price carried over from an earlier search
    walk.meetPlanRefuse = false;
    walk.planSlices  = 0; // S415 R7: a new search starts as a new plan (planSince is kept: the wait goes on)
    walk.serviceOver = false;
    const bool keepCount = again ? walk.search->countDungeons : false;
    const auto keepRefused = again ? std::optional<bool>(walk.search->landingRefused) : std::nullopt; // R46c
    const auto keepAgo     = again ? std::optional<int32>(walk.search->landingAgoSec) : std::nullopt;
    auto search    = std::make_unique<Search>();
    search->goal   = static_cast<uint16>(walk.goal);
    search->countDungeons = again ? keepCount
                                  : (walk.tripWhat != "citizen" && walk.tripWhat != "shop" && partylocal::partyTypeTrip(walk.tripWhat));
    search->fund   = again ? walk.search->fund : fundOf(walk, PChar);
    walk.plannedAlone = PChar->PParty == nullptr;
    walk.partyTrip = PChar->PParty != nullptr || spellfund::partyLabel(walk.tripWhat);
    // KAZHAM_RIDE measures the road and the ship: no crystal, spell, or outpost out of it.
    const bool byShip = walk.tripWhat == kazhamride::kLabel;
    search->warps     = moveWarpsOn() && !byShip;
    if (keepRefused)
    {
        search->landingRefused = *keepRefused;
        search->landingAgoSec  = keepAgo.value_or(-1); // the first pass fixed the door; keep its seconds with it
    }
    else
    {
        // S415 R48: the landing door is refused within 5 min of the bot's last zone-in (any cause), then a normal road.
        // The seconds are taken on this same clock read, so the line cannot cross 300 s between the decision and the hop.
        const auto nowMs       = steadyMs(timer::now());
        search->landingRefused = zoneEntries().refused(PChar->id, nowMs);
        search->landingAgoSec  = -1;
        if (const auto stamp = zoneEntries().at.find(PChar->id); stamp != zoneEntries().at.end())
        {
            const auto sec        = (nowMs - stamp->second) / 1000;
            search->landingAgoSec = static_cast<int32>(sec < 0 ? 0 : sec);
        }
    }
    // S415 R29: North Gustaberg's terrace is a node of its own (one per layer) after the zone nodes. A bot standing in
    // North Gustaberg starts on the node it entered the zone on (S415 R30: ngStandY, not its y mid-zone, so an in-zone
    // or stuck replan on the lowland-plateau slope stays on the lowland node).
    search->nodes  = partylocal::NgNodes{ static_cast<uint16>(MAX_ZONEID), search->warps };
    // S415 R34c: the dungeon pass keeps a copy of the layout per counted dungeon crossed (0 .. kMaxRoadDungeons).
    search->dungeonPass = dungeonPass;
    search->nodes.tiers = static_cast<uint8>(dungeonPass ? partylocal::kMaxRoadDungeons + 1 : 1);
    search->width  = search->nodes.width();
    const auto here = static_cast<uint16>(PChar->getZone());
    search->start  = here < MAX_ZONEID ? search->nodes.nodeOf(here, false, ngStandY(PChar)) : here;
    const auto wide = static_cast<std::size_t>(search->width);
    search->dist.assign(wide, std::numeric_limits<float>::infinity());
    search->gil.assign(wide, 0);
    search->via.assign(wide, -1);
    search->prev.assign(wide, 0);
    search->entry.assign(wide, position_t{});
    search->settled.assign(wide, 0);
    search->mounted.assign(wide, 0);
    search->mountEpoch.assign(wide, 0);
    search->mountCap.assign(wide, 0);
    search->level = PChar->GetMLevel();
    if (moveServicesOn())
    {
        search->notes = charutils::GetPoints(PChar, "allied_notes");
    }
    if (moveServicesOn() && rentalChocobo(PChar) && search->start < search->width)
    {
        search->mounted[search->start]  = 1;
        search->mountCap[search->start] = rideLeft(PChar);
    }
    if (here < MAX_ZONEID)
    {
        search->dist[search->start]  = 0.0f;
        search->entry[search->start] = PChar->loc.p;
    }
    if (second)
    {
        search->second = true;
        search->paid   = std::move(walk.search);
    }
    walk.search = std::move(search);
}

void resetTouch(Walk& walk)
{
    walk.touch = Touch{};
}

void resetWarp(Walk& walk)
{
    walk.warp    = WarpRun{};
    walk.warp.at = static_cast<std::size_t>(-1);
}

// What a hop change clears. announced, refusals, and backing always go.
// The other fields are only cleared by the copies that cleared them.
struct HopClear
{
    bool zeroAt{};
    bool mesh{};
    bool search{};
    bool touch{};
    bool warp{};
    bool ride{};
};

// The no-progress clock and guardWalk's stuck window both belong to one leg. A new plan starts at
// hop 0, which is where the dropped plan usually stalled, so clearing the hop index is not enough.
void bumpStallLeg(Walk& walk)
{
    ++walk.stallLeg;
    walk.progressOn = false;
    if (walk.id != 0)
    {
        clearStuck(walk.id);
    }
}

void resetHop(Walk& walk, const HopClear clear)
{
    if (clear.zeroAt)
    {
        walk.at = 0;
    }
    walk.announced       = false;
    walk.detourDoor      = 0; // a new hop is not the plan's landing-door detour until installHops (or adoptLine) says so
    walk.detourAgoSec    = -1;
    walk.valkurmLineDead = false;
    walk.refusals  = 0;
    walk.backing   = false;
    walk.bridge    = {};
    if (clear.mesh)
    {
        walk.meshSet = false;
        walk.meshFar = false;
        walk.farRoute.clear();
        walk.farKind   = FarRoute::None;
        walk.farHop    = static_cast<std::size_t>(-1);
        walk.farLegOn  = false;
        walk.farPlanAt = {};
        walk.farStarted = false;
        walk.farPlans   = 0;
        walk.farRetryAt = {};
        walk.farPend    = {};
        leaveFarSlice(walk.id);
        walk.farChainOn = false;
        walk.farChain   = 0;
        walk.farChainEnd   = 0.0f;
        walk.farChainBarAt = 0.0f;
        walk.farPlainOn    = false;
        walk.farPlainVia   = -1;
        walk.rejudging     = false;
        walk.standPutOff   = false;
        walk.standBack     = false;
        walk.vias       = {};
        walk.viasLogged = -1;
        walk.viasLine   = 0;
        walk.viasHop    = static_cast<std::size_t>(-1);
    }
    if (clear.search)
    {
        dropSearch(walk); // S415 R8: counted as abandoned unless resume() is finishing it (installHops)
    }
    if (clear.touch)
    {
        resetTouch(walk);
    }
    if (clear.warp)
    {
        resetWarp(walk);
    }
    if (clear.ride)
    {
        walk.ride = RideRun{};
    }
    bumpStallLeg(walk);
}

// The next hop in the list. zeroAt is ignored: at moves forward by one.
void advanceHop(Walk& walk, const HopClear clear)
{
    ++walk.at;
    HopClear step = clear;
    step.zeroAt   = false;
    resetHop(walk, step);
}

auto hopPoint(const Planned& hop) -> position_t
{
    if (hop.kind == HopKind::Line && hop.line < gEdges.size())
    {
        return gEdges[hop.line].origin;
    }
    return hop.warp.stand;
}

// LINE_CROSS_FIX. routeBot is read for a follow label only, as in realFollow: valid inside routeToZone.
auto behindRealPlayer(const Walk& walk) -> bool
{
    partylocal::RealFollowFacts facts;
    if (walk.tripWhat == "hunt help")
    {
        facts.huntFollow = huntHelpFollows(walk.id);
    }
    else if (partylocal::followLabel(walk.tripWhat) && walk.routeBot != nullptr)
    {
        const auto* PChar  = walk.routeBot->entity();
        facts.playerFollow = walk.routeBot->playerFollowParty != 0;
        facts.withPlayer   = walk.routeBot->withPlayer;
        facts.realInGroup  = PChar != nullptr && partyHasRealPlayer(PChar->PParty);
    }
    return partylocal::followsRealPlayer(walk.tripWhat, facts);
}

auto lineBlocked(const Walk& walk, const uint32 index) -> bool
{
    if (index < gEdges.size() && gEdges[index].cutOff && !behindRealPlayer(walk))
    {
        return true;
    }
    return std::find(walk.blocked.begin(), walk.blocked.end(), index) != walk.blocked.end();
}

void markBlocked(Walk& walk, const uint32 index)
{
    if (!lineBlocked(walk, index))
    {
        walk.blocked.push_back(index);
    }
}

// Log only, no switch (bot_travel_plan.h). gRideLedger: one ferry or airship trip per bot, kept across walks, for the
// hourly ride funnel and the "drops the <ride>" line. gEdgeCensus: paid edges priced and won per kind, once an hour.
travelplan::RideLedger gRideLedger;
travelplan::EdgeCensus gEdgeCensus;

auto edgeKindOf(const HopKind kind) -> travelplan::EdgeKind
{
    switch (kind)
    {
        case HopKind::Home:
            return travelplan::EdgeKind::Home;
        case HopKind::Guide:
            return travelplan::EdgeKind::Guide;
        case HopKind::Spell:
            return travelplan::EdgeKind::Spell;
        case HopKind::Outpost:
            return travelplan::EdgeKind::Outpost;
        case HopKind::Chocobo:
            return travelplan::EdgeKind::Chocobo;
        case HopKind::Ride:
            return travelplan::EdgeKind::Ride;
        case HopKind::Line:
        case HopKind::Exit:
            break;
    }
    return travelplan::EdgeKind::Count;
}

// One paid edge priced into this search.
void noteEdgeOffer(Search& search, const HopKind kind)
{
    const auto edge = edgeKindOf(kind);
    gEdgeCensus.offer(edge);
    search.offered = static_cast<uint8>(search.offered | travelplan::edgeBit(edge));
}

// A plan was installed: the ride ledger's verdict on the bot's open trip. Defined with the ride table.
void noteRidePlan(const Walk& walk);

struct MeetFit
{
    bool   fits{ true };
    float  estimate{};
    float  budget{};
    float  ceiling{};
    uint16 walking{};
};

// Party meet, switch on: walking time against the sum of scaled hop budgets. A ride adds neither.
auto partyMeetPlanFit(const Walk& walk, const std::vector<Planned>& hops) -> MeetFit
{
    MeetFit out;
    if (!meetWalkFixOn() || walk.tripWhat != "party")
    {
        return out;
    }
    auto* PChar = zoneutils::GetChar(walk.id);
    if (PChar == nullptr)
    {
        return out;
    }
    const float speed    = yalmsPerSecond(PChar);
    const float floorSec = static_cast<float>(moveHopMinutes()) * 60.0f;
    auto        at       = PChar->loc.p;
    for (const auto& hop : hops)
    {
        if (hop.kind == HopKind::Ride)
        {
            at = hop.warp.land;
            continue;
        }
        position_t aim{};
        bool       have = false;
        if (hop.kind == HopKind::Line && hop.line < gEdges.size())
        {
            aim  = gEdges[hop.line].origin;
            have = true;
        }
        else if (hop.kind != HopKind::Line)
        {
            aim  = hop.warp.stand;
            have = true;
        }
        if (!have)
        {
            continue;
        }
        const float yalms = distance(at, aim, true);
        const float sec   = speed > 0.0f ? yalms / speed : 0.0f;
        out.estimate += sec;
        out.budget += meetwalk::scaledHopSeconds(yalms, speed, floorSec, false);
        ++out.walking;
        if (hop.kind == HopKind::Line && hop.line < gEdges.size())
        {
            at = gEdges[hop.line].destination;
        }
        else
        {
            at = hop.warp.land;
        }
    }
    out.ceiling = static_cast<float>(meetTripMaxMinutes()) * 60.0f;
    out.fits    = meetwalk::tripFits(out.estimate, out.ceiling);
    return out;
}

// Party meets (MEET_WALK_FIX) and farm walks (FARM_WALK_FIX) share the per-hop clock.
auto perHopClock(const Walk& walk) -> bool
{
    if (meetWalkFixOn() && walk.tripWhat == "party")
    {
        return true;
    }
    return farmwalk::skipsTripClock(farmWalkFixOn(), walk.tripWhat);
}

auto hopMarkOf(const Planned& hop) -> meetwalk::HopMark
{
    meetwalk::HopMark mark;
    if (hop.kind == HopKind::Line)
    {
        mark.kind = 0;
        mark.line = hop.line;
        return mark;
    }
    mark.kind = static_cast<int>(hop.kind);
    mark.line = hop.warp.index;
    mark.from = static_cast<uint16>(hop.warp.from);
    mark.to   = static_cast<uint16>(hop.warp.to);
    return mark;
}

auto storedHopMark(const Walk& walk) -> meetwalk::HopMark
{
    meetwalk::HopMark mark;
    mark.kind = walk.hopMarkKind;
    mark.line = walk.hopMarkLine;
    mark.from = walk.hopMarkFrom;
    mark.to   = walk.hopMarkTo;
    return mark;
}

void storeHopMark(Walk& walk, const meetwalk::HopMark& mark)
{
    walk.hopMarkOn   = true;
    walk.hopMarkKind = static_cast<uint8>(mark.kind);
    walk.hopMarkLine = mark.line;
    walk.hopMarkFrom = mark.from;
    walk.hopMarkTo   = mark.to;
}

void notePlanUsesClosed(const Walk& walk);

// S415 R46b: (bot, goal zone) whose last installed plan used something other than zone lines (a home point, survival
// guide, Warp, ferry, dungeon exit, chocobo or outpost teleporter), for kNonFootPlanMs. The camp pick's head-out fit
// (foot hops x 12 min) does not judge such a road (partyRouteNonFoot).
std::map<std::pair<uint32, uint16>, timer::time_point> gNonFootPlans;
constexpr auto kNonFootPlanTime = std::chrono::minutes(30);

void noteNonFootPlan(const Walk& walk)
{
    if (!partylocal::partyTypeTrip(walk.tripWhat))
    {
        return; // R46c: only party-type walks feed the camp pick
    }
    const std::pair<uint32, uint16> key{ walk.id, static_cast<uint16>(walk.goal) };
    const bool nonFoot = std::any_of(walk.hops.begin(), walk.hops.end(), [](const Planned& hop) { return hop.kind != HopKind::Line; });
    if (!nonFoot)
    {
        gNonFootPlans.erase(key);
        return;
    }
    const auto now = timer::now();
    gNonFootPlans[key] = now;
    if (gNonFootPlans.size() > 4096)
    {
        std::erase_if(gNonFootPlans, [&](const auto& row) { return now - row.second > kNonFootPlanTime; });
    }
}

auto installHops(Walk& walk, std::vector<Planned> hops, const timer::time_point tick) -> PlanResult
{
    const auto fit = partyMeetPlanFit(walk, hops);
    if (!fit.fits)
    {
        walk.meetPlanRefuse = true;
        walk.overSec        = fit.estimate;
        walk.meetBudgetSec  = fit.ceiling;
        walk.meetHopCount   = fit.walking;
        walk.search.reset();
        return PlanResult::Over;
    }
    const bool clockLive = walk.hopMarkOn && walk.hopClock != timer::time_point{} && walk.hopBudgetHop == walk.at && walk.at < walk.hops.size();
    const bool keepHopClock = perHopClock(walk) && clockLive && !hops.empty() &&
                              meetwalk::sameHopMark(storedHopMark(walk), hopMarkOf(hops.front()));
    // A line is the same hop when its index was already unreachable. A nearby origin can be a different line.
    // A warp keeps the old 2-yalm check.
    if (walk.hadFailure && !hops.empty() && hops.front().kind == walk.failedKind)
    {
        const bool same = hops.front().kind == HopKind::Line ? lineBlocked(walk, hops.front().line)
                                                              : distance(hopPoint(hops.front()), walk.failedAt, true) <= kSameHop;
        if (same)
        {
            walk.search.reset();
            return PlanResult::Same;
        }
    }
    walk.hadFailure = false;
    walk.hops       = std::move(hops);
    // Read before resetHop: it drops the search, and it clears the log fields. They are set again just after.
    // refusedDoorTo is only kept when the first hop is the Valkurm <-> Konschtat pair (landingDetour).
    uint16 detourTo = 0;
    int32  detourAgo = -1;
    bool   deadNoted = false;
    if (walk.search)
    {
        // Party trips only. A presence, mission or shop walk that also drops z304 is not the H2 pace.
        deadNoted = walk.search->valkurmLineDead && partylocal::partyTypeTrip(walk.tripWhat);
        if (!walk.hops.empty() && walk.hops.front().kind == HopKind::Line && walk.hops.front().line < gEdges.size())
        {
            const auto hopTo   = static_cast<uint16>(gEdges[walk.hops.front().line].to);
            const auto hopFrom = static_cast<uint16>(gEdges[walk.hops.front().line].from);
            if (partylocal::landingDetour(partyLocalFirstOn(), partylocal::partyTypeTrip(walk.tripWhat), walk.search->landingRefused, walk.search->refusedDoorTo,
                                          hopTo, hopFrom))
            {
                detourTo  = walk.search->refusedDoorTo;
                detourAgo = walk.search->landingAgoSec;
            }
        }
    }
    noteNonFootPlan(walk);
    // A stuck replan and a refusal both call installHops again, and a goal change starts a new walk: the ledger counts
    // a ride once per trip (the same ride in the bot's next plan is the same trip), not once per walk.
    noteRidePlan(walk);
    // Log only: which paid edge kinds this plan's search priced, and which it uses (the hourly edge line).
    {
        uint8 won = 0;
        for (const auto& hop : walk.hops)
        {
            won = static_cast<uint8>(won | travelplan::edgeBit(edgeKindOf(hop.kind)));
        }
        gEdgeCensus.plan(walk.search ? walk.search->offered : static_cast<uint8>(0), won);
    }
    resetHop(walk, HopClear{ .zeroAt = true, .mesh = true, .search = true, .touch = true, .warp = true });
    // A re-plan of the same hop keeps its clock. Anything else, including the switch off, starts over.
    if (keepHopClock)
    {
        walk.hopBudgetHop = 0;
    }
    else
    {
        walk.hopBudgetHop = static_cast<std::size_t>(-1);
    }
    if (meetWalkFixOn() && walk.tripWhat == "party" && walk.meetTripAt == timer::time_point{})
    {
        walk.meetTripAt    = tick;
        walk.meetBudgetSec = fit.budget;
        walk.meetPausedSec = 0.0f;
        walk.meetPauseAt   = {};
    }
    if (walk.tripWhat == "party")
    {
        clearMeetWalkFailed(walk.id);
    }
    walk.detourDoor      = detourTo; // resetHop clears it; an escape or a fallback that skips installHops stays clear
    walk.detourAgoSec    = detourAgo;
    walk.valkurmLineDead = deadNoted;
    // A stuck replan keeps the clock. A homepoint clears it before the new search.
    if (walk.started == timer::time_point{})
    {
        walk.started = tick;
    }
    notePlanUsesClosed(walk);
    return PlanResult::Ready;
}

// Defined after the crystal and guide tables. Adds one Home Point, Survival Guide, or Warp out of a layer-0 zone.
void considerWarps(Search& search, CCharEntity* PChar, uint16 node, bool rental, float cap, float tie, std::string_view what);

// Ferry, airship, and dungeon-exit edges. Same layer as the node they leave, so the walk can continue.
void considerRides(Search& search, CCharEntity* PChar, uint16 node, bool rental, float cap, float tie, const std::vector<uint16>& missed, const std::vector<uint16>& missedRides, std::string_view what);

// True when this chain already holds a Home Point warp and an outpost, and OUTPOST_AFTER_HOME is on.
auto chainHasKind(const Search& search, uint16 node, HopKind kind) -> bool;
auto thirdPaidHop(const Search& search, uint16 node) -> bool;

// Chocobo rentals and outpost teleporters. Same hop cap as the other edges.
void considerServices(Search& search, CCharEntity* PChar, uint16 node, bool rental, float cap, float tie, std::string_view what);

// One zone line, on foot or mounted. A rental chocobo is not offered into a zone without the Mount flag.
void relaxLine(Search& search, CCharEntity* PChar, uint16 u, uint16 v, const Edge& edge, uint32 ei, bool rental, float cap, float tie);

// The chocobo hop that was priced into a stay-stable line. Empty when that zone does not rent in place.
auto stayRentHop(const Search& search, uint16 zone) -> std::optional<Planned>;

auto chainHasService(const Search& search, uint16 node) -> bool;

// The second search does without the hops this bot should not pay (bot_spell_fund.h).
auto leavesOut(const Search& search, const HopKind kind, const uint32 gil, const uint16 fromNode) -> bool
{
    return search.second && spellfund::refuses(search.fund.limits, kind == HopKind::Ride, gil, search.gil[fromNode]);
}

// Take the new label when it is faster by more than the tie band, or faster without costing more gil,
// or within the band and cheaper. A settled node is left alone. An over-cap label does not replace a legal one.
void relaxNode(Search& search, uint16 v, float next, uint32 gil, int32 via, uint16 prevNode, const position_t& entry, float cap, float tie)
{
    if (v >= search.width || search.settled[v] != 0)
    {
        return;
    }
    const float  old    = search.dist[v];
    const uint32 oldGil = search.gil[v];
    const bool   have   = old < std::numeric_limits<float>::infinity();
    bool         take   = !have;
    if (have && old <= cap && next > cap)
    {
        take = false;
    }
    else if (have && next + tie < old)
    {
        take = true;
    }
    else if (have && next < old && gil <= oldGil)
    {
        take = true;
    }
    else if (have && gil < oldGil && next <= old + tie)
    {
        take = true;
    }
    if (!take)
    {
        return;
    }
    search.dist[v]  = next;
    search.gil[v]   = gil;
    search.via[v]   = via;
    search.prev[v]  = prevNode;
    search.entry[v] = entry;
    // A warp or a foot line that replaces a mounted label must not keep the old ride.
    if (v < search.mounted.size())
    {
        search.mounted[v]    = 0;
        search.mountEpoch[v] = 0.0f;
        search.mountCap[v]   = 0.0f;
    }
}

auto nodeZone(const Search& search, const uint16 node) -> uint16
{
    return search.nodes.zone(node);
}

// S415 R29: layer 1 (after a warp), the terrace's layer-1 node included.
auto nodeLayer1(const Search& search, const uint16 node) -> bool
{
    return search.nodes.layer1(node);
}

auto nodeMounted(const Search& search, const uint16 node) -> bool
{
    return node < search.mounted.size() && search.mounted[node] != 0;
}

// via and prev matching means relaxNode took this label. A rejected label leaves the old mount flag.
void markMount(Search& search, const uint16 v, const float next, const bool on, const float epoch, const float rideCap, const int32 via, const uint16 prev, const uint32 gil)
{
    if (v >= search.mounted.size() || search.dist[v] != next || search.via[v] != via || search.prev[v] != prev || search.gil[v] != gil)
    {
        return;
    }
    search.mounted[v] = on ? 1 : 0;
    if (on)
    {
        search.mountEpoch[v] = epoch;
        search.mountCap[v]   = rideCap;
    }
}

// via >= 0 is a zone line. via <= -2 is an index into search.links (-2 is the first).
auto chainOf(const Search& search, uint16 node) -> std::vector<Planned>
{
    std::vector<Planned> rev;
    uint16               at = node;
    for (int n = 0; n < 64 && at != search.start; ++n)
    {
        if (at >= search.width)
        {
            return {};
        }
        const auto via = search.via[at];
        Planned    hop;
        if (via >= 0)
        {
            if (static_cast<std::size_t>(via) >= gEdges.size())
            {
                return {};
            }
            hop.kind = HopKind::Line;
            hop.line = static_cast<uint32>(via);
        }
        else if (via <= -2)
        {
            const auto li = static_cast<std::size_t>(-via - 2);
            if (li >= search.links.size())
            {
                return {};
            }
            hop.kind = search.links[li].kind;
            hop.warp = search.links[li];
        }
        else
        {
            return {};
        }
        rev.push_back(std::move(hop));
        // A stay-stable rental does not change zone. The line after it is mounted, and the hop is inserted here.
        if (rev.back().kind == HopKind::Line && nodeMounted(search, at) && !nodeMounted(search, search.prev[at]))
        {
            if (auto rent = stayRentHop(search, nodeZone(search, search.prev[at])))
            {
                rev.push_back(*rent);
            }
        }
        at = search.prev[at];
    }
    if (at != search.start)
    {
        return {};
    }
    std::reverse(rev.begin(), rev.end());
    return rev;
}

// The link recorded on this node. Null when the hop is a zone line, a gap (via == -1),
// or the index is past the table. The caller has already rejected a node past the search width.
// The pointer is into search.links. Do not push links while holding it.
auto linkOn(const Search& search, const uint16 node) -> const WarpLink*
{
    const auto via = search.via[node];
    if (via > -2)
    {
        return nullptr;
    }
    const auto li = static_cast<std::size_t>(-via - 2);
    if (li >= search.links.size())
    {
        return nullptr;
    }
    return &search.links[li];
}

// Walk back from node toward start, at most 64 hops. fn(at) sees the node before prev.
// True from fn stops the walk and returns true. A node past the search width returns false.
template <typename Fn>
auto walkChain(const Search& search, const uint16 node, Fn&& fn) -> bool
{
    auto at = node;
    for (int n = 0; n < 64 && at != search.start; ++n)
    {
        if (at >= search.width)
        {
            return false;
        }
        if (fn(at))
        {
            return true;
        }
        at = search.prev[at];
    }
    return false;
}

// Each warp-style hop on the way back. A zone line, a gap, or a bad index is skipped.
template <typename Fn>
auto forEachLink(const Search& search, const uint16 node, Fn&& fn) -> bool
{
    return walkChain(search, node, [&](const uint16 at) {
        const auto* link = linkOn(search, at);
        return link != nullptr && fn(*link);
    });
}


auto warpKind(const HopKind kind) -> bool
{
    return kind == HopKind::Home || kind == HopKind::Guide || kind == HopKind::Spell;
}

// The hop that entered the goal is a crystal, a guide, or Warp. A player who has it uses that, not the boat.
// This is that one hop, not the walk back: a line into the goal is not a warp even if an earlier hop was.
auto chainLandsByWarp(const Search& search, const uint16 node) -> bool
{
    if (node >= search.width)
    {
        return false;
    }
    const auto* link = linkOn(search, node);
    return link != nullptr && warpKind(link->kind);
}

// A homepoint, guide, or Warp anywhere on the way in, not only the hop that enters the goal.
auto chainHasWarp(const Search& search, const uint16 node) -> bool
{
    return forEachLink(search, node, [](const WarpLink& link) { return warpKind(link.kind); });
}

// Walk to the dock, then the ship. Empty when that boarding was not recorded.
auto rideChain(const Search& search) -> std::vector<Planned>
{
    if (!search.rideToGoal || search.rideVia > -2)
    {
        return {};
    }
    const auto li = static_cast<std::size_t>(-search.rideVia - 2);
    if (li >= search.links.size() || search.links[li].kind != HopKind::Ride)
    {
        return {};
    }
    std::vector<Planned> hops;
    if (search.rideNode != search.start)
    {
        hops = chainOf(search, search.rideNode);
        if (hops.empty())
        {
            return {};
        }
    }
    Planned hop;
    hop.kind = HopKind::Ride;
    hop.warp = search.links[li];
    hops.push_back(std::move(hop));
    return hops;
}

auto edgeByLine(const uint32 lineId) -> const Edge*
{
    if (lineId == 0)
    {
        return nullptr;
    }
    const auto it = gLineIndex.find(lineId);
    if (it == gLineIndex.end() || it->second >= gEdges.size())
    {
        return nullptr;
    }
    return &gEdges[it->second];
}

// The landing of one line sits inside the other's 40-yalm cross, and taking it puts the bot back
// on the first. Pso'Xja zi9g lands on The Shrouded Maw z0a0, about 5 yalms from that line's origin.
auto pairedDoor(const Edge& arrived, const Edge& out) -> bool
{
    if (out.to != arrived.from || arrived.to != out.from)
    {
        return false;
    }
    return distance(out.origin, arrived.destination, true) <= kLineRange && distance(out.destination, arrived.origin, true) <= kLineRange;
}

auto pairedArrival(const CCharEntity* PChar, const Edge& out) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto* arrived = edgeByLine(PChar->m_PrevZonelineID);
    return arrived != nullptr && pairedDoor(*arrived, out);
}

// S415 R8: set by resumeSearch: the last slice ran and stopped only because it settled kExpandPerPlan zones (not on
// time, budget, a file read or a refused slot), so the same think may run another one (resume).
bool gSliceFull = false;

// WALKS2 C: the planner's dead-line test. The setting is read only for a dead line (one edge in the graph), never per edge.
auto planLineDead(const Edge& edge) -> bool
{
    const auto from = static_cast<uint16>(edge.from);
    return partylocal::deadLine(from, edge.tag, edge.lineId) && partylocal::deadLineClosed(unblockGrantsOn(), from, edge.tag, edge.lineId);
}

// A line the floor rule may count as a closer sibling. planner: resumeSearch's dead test (planLineDead, open while
// UNBLOCK_GRANTS is on). Otherwise nearestExit's deadLine, which refuses the line whether or not grants are on.
// A blocked line, a past zone, or that dead line is not a sibling: it must not hide the last gate still open.
auto floorSibling(const Walk& walk, const uint32 ei, const bool planner) -> bool
{
    if (ei >= gEdges.size() || lineBlocked(walk, ei))
    {
        return false;
    }
    // Copy. The calls below must not see a reference into gEdges.
    const Edge edge = gEdges[ei];
    if (blocksPast(edge.to, walk.goal, walk.tripWhat))
    {
        return false;
    }
    if (planner)
    {
        return !planLineDead(edge);
    }
    return !partylocal::deadLine(static_cast<uint16>(edge.from), edge.tag, edge.lineId);
}

// FAR_ROUTE_FIX. Smallest |origin.y - standY| among `exits` to `to` that `keep` still takes (lineBlocked, blocksPast,
// and the caller's dead-line test). Negative when none remain, so a sole usable line is never the other floor.
// Reads by index: the y is copied before keep, and a later loadZone may grow gEdges.
template <typename Keep>
auto closestFloorDy(const std::vector<uint32>& exits, const xi::ZoneId to, const float standY, Keep&& keep) -> float
{
    // One destination's lines. Past this the rule keeps every line rather than drop one it did not see.
    constexpr std::size_t kFloorSiblings = 32;
    std::array<partylocal::FloorSibling, kFloorSiblings> lines{};
    std::size_t n = 0;
    for (const auto ei : exits)
    {
        if (ei >= gEdges.size() || gEdges[ei].to != to)
        {
            continue;
        }
        if (n >= lines.size())
        {
            return -1.0f;
        }
        lines[n].y    = gEdges[ei].origin.y;
        lines[n].take = keep(ei);
        ++n;
    }
    return partylocal::closestFloorDy(std::span<const partylocal::FloorSibling>(lines.data(), n), standY);
}

struct ClosedHit
{
    bool        skip{};
    std::string from{};
    std::string to{};
};

// MEET_WALK_FIX. A closed door pair is not a road through this zone. Switch off: nothing is closed.
auto closedHit(const Search& search, const uint16 u, const Edge& leaving) -> ClosedHit
{
    ClosedHit out;
    if (!meetWalkFixOn())
    {
        return out;
    }
    const auto zone = static_cast<uint16>(leaving.from);
    const auto* row = meetwalk::closedPair(zone);
    if (row == nullptr)
    {
        return out;
    }
    // A walk that starts in this zone is leaving, not crossing. Both Sarutabaruta doors stay open.
    if (u == search.start)
    {
        return out;
    }
    std::string entered;
    if (u < search.via.size())
    {
        const auto via = search.via[u];
        if (via >= 0)
        {
            const auto idx = static_cast<std::size_t>(via);
            if (idx < gEdges.size())
            {
                entered = gEdges[idx].tag;
            }
        }
    }
    if (!entered.empty())
    {
        if (!meetwalk::crossClosed(zone, entered, leaving.tag))
        {
            return out;
        }
        out.skip = true;
        out.from = std::move(entered);
        out.to   = leaving.tag;
        return out;
    }
    const int leavingSide = meetwalk::pairSide(zone, leaving.tag);
    if (leavingSide == 0 || u >= search.entry.size())
    {
        return out;
    }
    const auto place = search.entry[u];
    const int  side  = meetwalk::islandSide(place.x, place.z);
    if (!meetwalk::pairDoorClosed(false, false, false, side, leavingSide))
    {
        return out;
    }
    out.skip = true;
    out.from = side == 1 ? row->outA : row->outB;
    out.to   = leaving.tag;
    return out;
}

void noteClosedPair(CCharEntity* PChar, const std::string_view from, const std::string_view to, const xi::ZoneId zone)
{
    if (PChar == nullptr || from.empty() || to.empty())
    {
        return;
    }
    static std::unordered_map<uint32, timer::time_point> said;
    if (said.size() >= 4096)
    {
        said.clear();
    }
    const auto now = timer::now();
    const auto it  = said.find(PChar->id);
    if (it != said.end() && now - it->second < std::chrono::hours(1))
    {
        return;
    }
    said[PChar->id] = now;
    ShowInfoFmt("bots: {} would use closed pair {} -> {} in {}", PChar->getName(), from, to, zoneLabel(zone));
}

// The installed plan, not an edge the search only looked at.
void notePlanUsesClosed(const Walk& walk)
{
    if (!meetWalkFixOn())
    {
        return;
    }
    std::string entered;
    for (const auto& hop : walk.hops)
    {
        if (hop.kind != HopKind::Line || hop.line >= gEdges.size())
        {
            continue;
        }
        const Edge edge = gEdges[hop.line];
        const auto from = static_cast<uint16>(edge.from);
        const auto to   = static_cast<uint16>(edge.to);
        if (meetwalk::closedPair(to) != nullptr)
        {
            entered = edge.tag;
        }
        if (meetwalk::closedPair(from) != nullptr && meetwalk::crossClosed(from, entered, edge.tag))
        {
            noteClosedPair(zoneutils::GetChar(walk.id), entered, edge.tag, edge.from);
            return;
        }
    }
}

auto paidHopsOf(const std::vector<Planned>& hops) -> std::vector<spellfund::PaidHop>
{
    std::vector<spellfund::PaidHop> out;
    for (const auto& hop : hops)
    {
        if (hop.kind != HopKind::Line && hop.warp.gil != 0)
        {
            out.push_back({ hop.kind == HopKind::Ride, hop.warp.gil });
        }
    }
    return out;
}

auto paidGil(const std::vector<Planned>& hops) -> uint32
{
    uint32 gil = 0;
    for (const auto& hop : paidHopsOf(hops))
    {
        gil += hop.gil;
    }
    return gil;
}

// A bot pays a hop it would rather not.
void noteFundPaid(const CCharEntity* PChar, const std::string_view hops, const uint32 gil, const std::string_view trip, const std::string_view goal, const spellfund::Why why)
{
    ShowInfoFmt("bots: {} takes a paid hop ({}, {} gil, {} trip) {}{}: {}", PChar->getName(), hops, gil, trip, goal.empty() ? "over half its purse" : "while saving for ",
                goal, spellfund::whyName(why));
}

// installHops, and what a plan pays or keeps when this bot has a limit on its hops.
auto installFunded(Walk& walk, const CCharEntity* PChar, std::vector<Planned> hops, const timer::time_point tick) -> PlanResult
{
    if (walk.search == nullptr || !walk.search->fund.on)
    {
        return installHops(walk, std::move(hops), tick);
    }
    const auto fund   = walk.search->fund; // installHops drops the search
    const bool second = walk.search->second;
    const auto before = second && walk.search->paid ? paidGil(walk.search->paid->paidHops) : 0u;
    const auto result = installHops(walk, std::move(hops), tick);
    if (result != PlanResult::Ready)
    {
        return result;
    }
    const auto verdict = spellfund::judge(fund.limits, paidHopsOf(walk.hops));
    if (verdict.refused > 0)
    {
        walk.freeRoad = false;
        if (!fund.goal.empty() || fund.why == spellfund::Why::NoRoad)
        {
            std::string kinds;
            for (const auto& hop : walk.hops)
            {
                if (hop.kind != HopKind::Line && hop.warp.gil != 0)
                {
                    kinds += (kinds.empty() ? "" : ", ") + std::string(travelplan::edgeName(edgeKindOf(hop.kind)));
                }
            }
            noteFundPaid(PChar, kinds, paidGil(walk.hops), fund.trip, fund.limits.saves ? fund.goal : std::string_view{}, fund.why);
        }
        return result;
    }
    if (second)
    {
        walk.freeRoad  = true;
        const auto now = paidGil(walk.hops);
        // Once per walk: a second plan of the same trip keeps the same gil.
        if (before > now && !std::exchange(walk.keptNoted, true))
        {
            noteKeptGil(before - now, fund.limits.saves);
            ShowInfoFmt("bots: {} takes the free road on a {} trip to {}, {} gil kept ({}{})", PChar->getName(), fund.trip, zoneLabel(walk.goal), before - now,
                        fund.limits.saves ? "saving for " : "over half its purse", fund.limits.saves ? fund.goal : std::string_view{});
        }
    }
    return result;
}

// The real time of the road a first search found. byRide: it ends with the search's ride to the goal.
auto realRoadSeconds(const Search& search, const bool byRide) -> float
{
    const auto node  = byRide ? search.rideNode : static_cast<uint16>(search.bestGoal);
    float      total = byRide ? search.rideReal - search.dist[node] : 0.0f;
    static_cast<void>(walkChain(search, node, [&](const uint16 at) {
        total += spellfund::realSeconds(search.via[at] >= 0 && !nodeMounted(search, at), search.dist[at] - search.dist[search.prev[at]]);
        return false;
    }));
    return total;
}

// What is left of the clock that ends this walk, whatever its road. Empty: it is counted per hop or per zone.
auto walkClockLeft(const Walk& walk, const timer::time_point tick) -> std::optional<float>
{
    const auto           seconds = [](const auto span) { return std::max(0.0f, std::chrono::duration<float>(span).count()); };
    std::optional<float> left;
    if (!perHopClock(walk) && !questgroup::legClock(questTripsOn(), walk.tripWhat))
    {
        const auto gone = walk.started == timer::time_point{} ? timer::duration{} : tick - walk.started;
        left            = seconds(std::chrono::minutes(moveHopMinutes()) - gone);
    }
    if (walk.tripWhat == "shop" && walk.routeBot != nullptr && walk.routeBot->shop)
    {
        const auto shop = seconds(walk.routeBot->shop->until - tick);
        left            = left ? std::min(*left, shop) : shop;
    }
    return left;
}

auto resumeSearch(Walk& walk, CCharEntity* PChar, const timer::time_point tick, const bool extra = false) -> PlanResult
{
    gSliceFull = false;
    if (!walk.search)
    {
        return PlanResult::None;
    }
    const bool required   = realFollow(walk);
    const bool continuing = walk.planSlices > 0;
    const auto grant      = takePlanSlot(tick, required, continuing);
    if (!granted(grant))
    {
        // An extra slice of the same think that is refused is not a wait: this bot already had one this tick.
        if (!extra)
        {
            notePlannerWait(PChar != nullptr ? PChar->id : 0, tick);
        }
        return PlanResult::Pending;
    }
    // S415 R8: only a slice granted from the shared budget stops when that budget is spent. A reserved slice and the
    // real-player follow run to MOVE_PLAN_MS (or 48 nodes / 2 file loads) whatever the shared budget says.
    const bool budgetBound = grant == pathshare::PlanGrant::Shared;
    // S415 R9: a reserved slice stops when the tick's shared path time reaches PATH_BUDGET_MS + MOVE_PLAN_MS.
    const bool reserveBound = grant == pathshare::PlanGrant::Reserved;
    if (grant == pathshare::PlanGrant::Reserved)
    {
        ++gMinuteReserved;
    }
    // S415 R7: minute counts; a first slice starts a plan.
    ++gMinuteSlices;
    if (!continuing)
    {
        ++gMinuteStarted;
    }
    if (walk.planSlices < std::numeric_limits<uint16>::max())
    {
        ++walk.planSlices;
    }
    // Only the meet's "search queue" / "route search" wait line reads this. The slot is unchanged.
    walk.meetServed = true;
    // Declared before PlanOpen: its destructor reads them.
    int loads = 0;
    int steps = 0;
    // S415 R5: this slice's own time is the planner's MOVE_PLAN_MS (gPlanWindow), added on every return.
    struct PlanOpen
    {
        const int* steps{};
        const int* loads{};
        PlanOpen()
        {
            gPlanOpen = timer::now();
        }
        ~PlanOpen()
        {
            const auto ns = planOpenNs();
            gPlanWindow.spentNs += ns;
            gPlanOpen = {};
            // S415 R8: what one slice costs (the minute line's slice avg / max, nodes, files).
            gSliceStats.add(ns, steps != nullptr ? *steps : 0, loads != nullptr ? *loads : 0);
        }
        PlanOpen(const PlanOpen&)        = delete;
        auto operator=(const PlanOpen&) = delete;
    };
    PlanOpen planOpen;

    // This search's wall time counts toward PATH_BUDGET_MS. Off: the charge does not read the clock.
    [[maybe_unused]] pathbudget::RouteCharge routeSpent;
    tickprof::Span          routeSpan(tickprof::Part::Route);
    const bool rental = rentalChocobo(PChar);
    // S415 R52 (1) QUEST_TRIPS: a mission, bag or hourglass walk prices its road against QUEST_TRIP_MINUTES.
    float cap = static_cast<float>(questgroup::tripCapMinutes(questTripsOn(), walk.tripWhat, moveHopMinutes(), questTripMinutes())) * 60.0f;
    // A party meet is priced against MEET_TRIP_MAX_MINUTES. installHops refuses a walking estimate over that.
    if (meetWalkFixOn() && walk.tripWhat == "party")
    {
        cap = static_cast<float>(meetTripMaxMinutes()) * 60.0f;
    }
    if (walk.search->second)
    {
        cap = walk.search->limitSec;
    }
    const auto tie    = walk.search->warps ? static_cast<float>(moveTieSeconds()) : 0.0f;
    // A citizen trip never prices a dungeon as a road, on either leg and on every replan.
    // A shop trip is the same: King Ranperre's Tomb and Inner Horutoto look short and then stall.
    // The 1.7 cap stays with a Jeuno home. A Bastok citizen leaving Lower Jeuno keeps the ordinary cap.
    const bool citizen   = walk.tripWhat == "citizen";
    const bool noDungeon = citizen || walk.tripWhat == "shop";
    // S415 R34d (2): the dungeon count (pass 1 dungeon-free, pass 2 at most kMaxRoadDungeons) is for the party-type trips
    // only, those with the instant fallback (partylocal::partyTypeTrip: party, pfollow, follow, camp, recruit). Mission, hourglass,
    // bag, home, starter and free trips plan with dungeons open as on 41.5.17 (z304 dead and the Oldton seal still apply).
    const bool countDungeons = !noDungeon && walk.search->countDungeons;
    const bool jeunoCap = citizen && PChar != nullptr && jeunoCitizen(walk.tripWhat, PChar->id);
    planOpen.steps = &steps;
    planOpen.loads = &loads;
    // Type reads of zones this plan has not loaded share the file budget. Restored on every return.
    struct RestoreLoads
    {
        int* saved;
        ~RestoreLoads()
        {
            gFileLoads = saved;
        }
    };
    RestoreLoads restore{ gFileLoads };
    gFileLoads = &loads;
    static_cast<void>(restore);
    // S415 R9: settings and the char var read once for the slice (planServicesOn, planShipsOn, pickStable).
    struct MemoOpen
    {
        explicit MemoOpen(const bool byShip)
        {
            gSliceMemo          = SliceMemo{};
            gSliceMemo.services = moveServicesOn() && !byShip;
            gSliceMemo.ships    = moveShipsOn();
            gSliceMemo.open     = true;
        }
        ~MemoOpen()
        {
            gSliceMemo = SliceMemo{};
        }
        MemoOpen(const MemoOpen&)        = delete;
        auto operator=(const MemoOpen&) = delete;
    };
    MemoOpen memoOpen{ walk.tripWhat == kazhamride::kLabel };
    const bool shipsOn    = gSliceMemo.ships;
    const bool servicesOn = gSliceMemo.services;
    const auto limitNs    = planLimitNs();
    // S415 R9: phase clocks (the minute line's per-node split). A steady-clock read costs tens of ns.
    using PhaseClock = std::chrono::steady_clock;
    auto phaseAt     = PhaseClock::now();
    const auto lap   = [&phaseAt](const pathshare::SlicePhase phase)
    {
        const auto now = PhaseClock::now();
        gSliceStats.addPhase(phase, std::chrono::duration_cast<std::chrono::nanoseconds>(now - phaseAt).count());
        phaseAt = now;
    };
    const auto stopNow = [&]() -> bool
    {
        return planOver() || (budgetBound && pathbudget::over()) || (reserveBound && pathbudget::overBy(limitNs));
    };
    bool over  = false;
    bool none  = false;
    bool done  = false;

    while (steps < kExpandPerPlan && walk.search)
    {
        if (stopNow())
        {
            return PlanResult::Pending;
        }
        phaseAt      = PhaseClock::now();
        auto& search = *walk.search;
        int   best     = -1;
        float bestCost = std::numeric_limits<float>::infinity();
        for (uint16 i = 0; i < search.width; ++i)
        {
            if (search.settled[i] != 0 || !(search.dist[i] < bestCost))
            {
                continue;
            }
            best     = static_cast<int>(i);
            bestCost = search.dist[i];
        }
        lap(pathshare::SlicePhase::Pick);
        if (best < 0)
        {
            none = search.bestGoal < 0;
            done = true;
            break;
        }
        // The second search looks no further than its limit.
        if (search.second && bestCost > cap)
        {
            done = true;
            break;
        }
        // A legal route is already in hand, and everything left is outside the tie band.
        if (search.bestGoal >= 0 && search.bestGoalTime <= cap && bestCost > search.bestGoalTime + tie)
        {
            done = true;
            break;
        }
        const auto u = static_cast<uint16>(best);
        const bool layer1 = nodeLayer1(search, u);
        const auto zone   = nodeZone(search, u);
        const bool isGoal = zone == search.goal;
        if (isGoal)
        {
            // A Jeuno-home citizen uses the same cap as footReach. A straight line that still
            // fits the raw hop cap does not fit the walk across the city and the fields.
            const float allow = jeunoCap && !search.second ? cap / kJeunoSlack : cap;
            if (search.dist[u] > allow && (search.bestGoal < 0 || search.bestGoalTime > allow))
            {
                search.overAt = u;
                walk.overSec  = search.dist[u]; // S415 R52: the price the "over the hop cap" line names
                const bool service = moveShipsOn() && chainHasService(search, u);
                if (service)
                {
                    // The dock wait ran past the hop cap. That is still the route a player boards.
                    search.serviceOver  = true;
                    search.bestGoal     = static_cast<int>(u);
                    search.bestGoalTime = search.dist[u];
                    search.bestGoalGil  = search.gil[u];
                    search.settled[u]   = 1;
                    done                = true;
                    break;
                }
                search.serviceOver = false;
                over               = true;
                break;
            }
            const bool better = search.bestGoal < 0 || search.dist[u] + tie < search.bestGoalTime ||
                                (search.dist[u] < search.bestGoalTime && search.gil[u] <= search.bestGoalGil) ||
                                (search.gil[u] < search.bestGoalGil && search.dist[u] <= search.bestGoalTime + tie);
            if (search.dist[u] <= allow && better)
            {
                search.bestGoal     = static_cast<int>(u);
                search.bestGoalTime = search.dist[u];
                search.bestGoalGil  = search.gil[u];
            }
            search.settled[u] = 1;
            if (!search.warps)
            {
                done = true;
                break;
            }
            continue;
        }

        if (zone >= MAX_ZONEID || gLoaded.size() != MAX_ZONEID || gLoaded[zone] == 0)
        {
            if (loads >= kFilesPerPlan || stopNow())
            {
                return PlanResult::Pending;
            }
            loadZone(zone);
            ++loads;
        }
        // Know each door's zone type before this zone is settled. A Pending here expands it again
        // next slice; settling first would drop the unread door. S415 R34c: every walk (noDungeon skips a dungeon, the
        // others count it).
        if (zone < gExits.size())
        {
            for (const auto ei : gExits[zone])
            {
                if (ei >= gEdges.size())
                {
                    continue;
                }
                const Edge out = gEdges[ei];
                if (out.to == walk.goal || blocksPast(out.to, walk.goal, walk.tripWhat))
                {
                    continue;
                }
                if (!dungeonZone(out.to).has_value())
                {
                    return PlanResult::Pending;
                }
            }
        }
        search.settled[u] = 1;
        lap(pathshare::SlicePhase::Load);
        if (search.warps && !layer1)
        {
            considerWarps(search, PChar, u, rental, cap, tie, walk.tripWhat);
            lap(pathshare::SlicePhase::Warps);
        }
        if (shipsOn)
        {
            considerRides(search, PChar, u, rental, cap, tie, walk.exitMiss, walk.rideMiss, walk.tripWhat);
            lap(pathshare::SlicePhase::Rides);
        }
        if (servicesOn)
        {
            considerServices(search, PChar, u, rental, cap, tie, walk.tripWhat);
            lap(pathshare::SlicePhase::Services);
        }
        std::vector<uint32> exits;
        if (zone < gExits.size())
        {
            exits = gExits[zone];
        }
        // FAR_ROUTE_FIX. Northern San d'Oria only (kNorthernSanDoria). The stand is this node's entry: the bot's own
        // position at the start, the landing y of the line that entered the zone later.
        const bool floorFix = farRouteFixOn() && search.nodes.zone(u) == partylocal::kNorthernSanDoria;
        float      standY   = 0.0f;
        if (floorFix && u < search.entry.size())
        {
            standY = search.entry[u].y;
        }
        // Planner dead test: a dead line stays a road while UNBLOCK_GRANTS is on, and then it is a real sibling.
        const auto floorKeep = [&](const uint32 ei) -> bool
        {
            return floorSibling(walk, ei, true);
        };
        const auto exitOpen = [&](const uint32 ei) -> bool
        {
            if (ei >= gEdges.size() || lineBlocked(walk, ei))
            {
                return false;
            }
            // Copy. dungeonZone and anything it calls must not see a reference into gEdges.
            const Edge out = gEdges[ei];
            if (closedHit(search, u, out).skip)
            {
                return false;
            }
            if (floorFix && partylocal::fartherFloorLine(true, out.origin.y, standY, closestFloorDy(exits, out.to, standY, floorKeep), partylocal::kSameFloorGap))
            {
                return false;
            }
            if (blocksPast(out.to, walk.goal, walk.tripWhat))
            {
                return false;
            }
            if (skipRoadDeathZone(PChar, static_cast<uint16>(out.to), static_cast<uint16>(walk.goal), walk.tripWhat))
            {
                return false;
            }
            // Same rule as footReach: a dungeon is not a road on a citizen or shop trip. The goal itself stays open.
            if (noDungeon && dungeonZone(out.to).value_or(false) && out.to != walk.goal)
            {
                return false;
            }
            // S415 R34c: any other walk counts the dungeons it crosses (not the goal, nor what the goal lies behind): none
            // on the first pass, up to kMaxRoadDungeons on the dungeon pass (lineTarget moves up a tier, or refuses).
            // The Oldton seal, a dead line, a zone with no index, and a North Gustaberg line off the walker's level
            // are shared rejects. They are not a dungeon skip: pass 2 would refuse them too, and skippedDungeon
            // would send the search around again for nothing. Which lines are accepted does not change.
            const bool counted  = countDungeons && dungeonZone(out.to).value_or(false) && !partylocal::dungeonFree(static_cast<uint16>(out.to), static_cast<uint16>(walk.goal));
            const bool oldton   = partylocal::oldtonThrough(static_cast<uint16>(out.to), static_cast<uint16>(walk.goal), static_cast<uint16>(out.from));
            const bool dead     = planLineDead(out); // WALKS2 C: open with UNBLOCK_GRANTS (deadLineCross crosses the stall)
            const auto dest     = zoneIndex(out.to);
            const bool offLevel = partylocal::ngLineOffLevel(search.nodes.zone(u), out.tag, search.nodes.isTerrace(u));
            switch (partylocal::roadLineReject(oldton || dead || dest < 0 || offLevel, counted, search.dungeonPass))
            {
                case partylocal::RoadLine::Shared:
                    return false;
                case partylocal::RoadLine::Dungeon:
                    search.skippedDungeon = true;
                    return false;
                case partylocal::RoadLine::Open:
                    break;
            }
            // S415 R29: a North Gustaberg line leaves only from its own level (lowland / plateau or terrace).
            const auto target = search.nodes.lineTarget(u, out.tag, static_cast<uint16>(dest), out.destination.y, counted);
            if (!target)
            {
                return false;
            }
            const auto v = *target;
            if (v >= search.width || search.settled[v] != 0)
            {
                return false;
            }
            // MOVE_SERVICES off: a bot already on a rental still cannot enter a no-mount zone.
            // On, the line is a dismount and then a walk, so it counts as open.
            if (!servicesOn && rental && !zoneMountOk(out.to))
            {
                return false;
            }
            return true;
        };
        int openExits = 0;
        for (const auto ei : exits)
        {
            if (exitOpen(ei))
            {
                ++openExits;
            }
        }
        for (const auto ei : exits)
        {
            if (ei >= gEdges.size() || lineBlocked(walk, ei))
            {
                continue;
            }
            // Copy before dungeonZone and relaxLine. relaxLine calls zoneReach, which loadZone's
            // and can reallocate gEdges. An index stays valid; a reference does not.
            const Edge edge = gEdges[ei];
            if (closedHit(search, u, edge).skip)
            {
                continue;
            }
            // Same floor test as exitOpen. A line it dropped must not be priced here either.
            if (floorFix && partylocal::fartherFloorLine(true, edge.origin.y, standY, closestFloorDy(exits, edge.to, standY, floorKeep), partylocal::kSameFloorGap))
            {
                continue;
            }
            // A present-day mission has no business walking into a [S] zone to get somewhere else.
            if (blocksPast(edge.to, walk.goal, walk.tripWhat))
            {
                continue;
            }
            if (skipRoadDeathZone(PChar, static_cast<uint16>(edge.to), static_cast<uint16>(walk.goal), walk.tripWhat))
            {
                continue;
            }
            if (noDungeon && dungeonZone(edge.to).value_or(false) && edge.to != walk.goal)
            {
                continue;
            }
            const bool counted  = countDungeons && dungeonZone(edge.to).value_or(false) && !partylocal::dungeonFree(static_cast<uint16>(edge.to), static_cast<uint16>(walk.goal));
            const bool oldton   = partylocal::oldtonThrough(static_cast<uint16>(edge.to), static_cast<uint16>(walk.goal), static_cast<uint16>(edge.from));
            const bool dead     = planLineDead(edge); // WALKS2 C
            const auto dest     = zoneIndex(edge.to);
            const bool offLevel = partylocal::ngLineOffLevel(search.nodes.zone(u), edge.tag, search.nodes.isTerrace(u));
            // Shared rejects first (exitOpen uses the same order). A dead, sealed, or off-level line is not a dungeon skip.
            switch (partylocal::roadLineReject(oldton || dead || dest < 0 || offLevel, counted, search.dungeonPass))
            {
                case partylocal::RoadLine::Shared:
                    // Log only. z304 is dropped here, before the landing-door check, so refusedDoorTo cannot name Valkurm.
                    // The walk line says so when this search started on that line (u == start: standing in Konschtat).
                    // An Oldton seal on the same edge continues without the log, as the seal check used to come first.
                    if (dead && !oldton && partyLocalFirstOn() && u == search.start &&
                        partylocal::valkurmDeadSkip(static_cast<uint16>(edge.from), static_cast<uint16>(edge.to)))
                    {
                        search.valkurmLineDead = true;
                    }
                    continue;
                case partylocal::RoadLine::Dungeon:
                    search.skippedDungeon = true;
                    continue;
                case partylocal::RoadLine::Open:
                    break;
            }
            // S415 R29: North Gustaberg is two nodes (R28's blanket terrace-line skip is gone). A line leaves only from its
            // own level, and one into the zone lands on the node its landing y picks: lowland -> z2y2 -> South Gustaberg
            // -> z2z6 -> terrace -> z2y6 -> Konschtat is a plan, and the terrace no longer offers the lowland lines.
            const auto target = search.nodes.lineTarget(u, edge.tag, static_cast<uint16>(dest), edge.destination.y, counted);
            if (!target)
            {
                continue;
            }
            const auto v = *target;
            if (v >= search.width || search.settled[v] != 0)
            {
                continue;
            }
            // Entering through a door and leaving through the door you are standing on does not move you.
            // The way back stays when it is the goal or the only exit. 40 yalms is the cross, not the landing.
            const auto via = u < search.via.size() ? search.via[u] : -1;
            const bool reverse = via >= 0 && static_cast<std::size_t>(via) < gEdges.size() && pairedDoor(gEdges[static_cast<std::size_t>(via)], edge);
            const bool onLanding = u < search.entry.size() && distance(search.entry[u], edge.origin, true) <= kReturnLanding && pairedArrival(PChar, edge);
            if (partylocal::returnDoorSkipped(reverse, onLanding, search.landingRefused, edge.to == walk.goal, openExits, partyLocalFirstOn()))
            {
                // The door the bot is standing on, at the start node only (a later node's entry is not this landing).
                const bool landingSkip = onLanding && (search.landingRefused || !partyLocalFirstOn());
                if (landingSkip && u == search.start && search.refusedDoorTo == 0 && edge.to != walk.goal)
                {
                    search.refusedDoorTo = static_cast<uint16>(edge.to);
                }
                continue;
            }
            relaxLine(search, PChar, u, v, edge, ei, rental, cap, tie);
        }
        lap(pathshare::SlicePhase::Lines);
        ++steps;
    }
    // A plan is found. One with a hop this bot should not pay is searched once more without it, and never a third time.
    const auto settle = [&](std::vector<Planned> hops, const bool byRide) -> PlanResult
    {
        auto&      search  = *walk.search;
        const auto verdict = search.fund.on && !search.second && search.fund.why == spellfund::Why::Saves ? spellfund::judge(search.fund.limits, paidHopsOf(hops))
                                                                                                         : spellfund::Verdict{};
        if (verdict.refused == 0)
        {
            return installFunded(walk, PChar, std::move(hops), tick);
        }
        // A party's clock went on while this was planned. The dungeon pass was already the second search.
        const auto fresh = search.fund.clocked ? fundOf(walk, PChar) : search.fund;
        if (search.dungeonPass || fresh.why != spellfund::Why::Saves)
        {
            search.fund.why = search.dungeonPass ? spellfund::Why::NoRoad : fresh.why;
            return installFunded(walk, PChar, std::move(hops), tick);
        }
        spellfund::RoadFacts road;
        road.paidSec      = realRoadSeconds(search, byRide);
        road.meet         = walk.tripWhat == "party";
        road.partySec     = fresh.clocked ? std::optional<float>(static_cast<float>(fresh.leftMs) / 1000.0f) : std::nullopt;
        road.walkSec      = walkClockLeft(walk, tick);
        search.paidHops   = std::move(hops);
        const auto slices = walk.planSlices; // the same plan goes on
        beginSearch(walk, PChar, false, true);
        walk.planSlices                   = slices;
        walk.search->limitSec             = spellfund::roadLimit(road);
        walk.search->fund.limits.ferryOk  = verdict.dearer;
        return PlanResult::Pending;
    };
    auto takeRide = [&](const Search& search, const bool warpThere) -> std::vector<Planned>
    {
        if (warpThere || (search.second && search.rideReal > cap))
        {
            return {};
        }
        auto ridden = rideChain(search);
        if (ridden.empty())
        {
            return {};
        }
        const auto dockHops = search.rideNode == search.start ? 0u : chainOf(search, search.rideNode).size();
        const bool nearDock = dockHops <= 1;
        const bool noWalk   = !(search.bestGoal >= 0 && search.bestGoalTime <= cap);
        const bool faster   = search.bestGoal < 0 || search.rideReal + tie < search.bestGoalTime;
        // The dock used to beat a homepoint whose last hop was a zone line. Near the dock, the ship
        // wins only when that walk has no crystal, guide, or Warp anywhere on it.
        const bool landWarp = search.bestGoal >= 0 && chainHasWarp(search, static_cast<uint16>(search.bestGoal));
        if ((nearDock && !landWarp) || noWalk || faster)
        {
            return ridden;
        }
        return {};
    };
    // S415 R34c: the first pass (no counted dungeon) found no road under the cap: plan again with up to kMaxRoadDungeons.
    // S415 R34d: party-type trips only (countDungeons), and only when pass 1 actually left a counted dungeon line out
    // (a). (b) It runs BEFORE takeRide: pass 2 offers the same rides and its takeRide weighs the ship against the dungeon
    // road, so a ship found by pass 1 is not installed over a road pass 2 would find.
    const auto dungeonRetry = [&]() -> bool
    {
        if (!countDungeons || !walk.search || walk.search->dungeonPass || !walk.search->skippedDungeon)
        {
            return false;
        }
        beginSearch(walk, PChar, true);
        return true;
    };
    if ((over || done) && walk.search && walk.search->second)
    {
        std::vector<Planned> hops;
        bool                 warpThere = false;
        if (walk.search->bestGoal >= 0 && walk.search->bestGoalTime <= cap)
        {
            hops      = chainOf(*walk.search, static_cast<uint16>(walk.search->bestGoal));
            warpThere = chainLandsByWarp(*walk.search, static_cast<uint16>(walk.search->bestGoal));
        }
        if (auto ridden = takeRide(*walk.search, warpThere); !ridden.empty())
        {
            hops = std::move(ridden);
        }
        // A meet's walk has a ceiling of its own. The plan in hand is not lost to it.
        if (!hops.empty() && partyMeetPlanFit(walk, hops).fits)
        {
            return installFunded(walk, PChar, std::move(hops), tick);
        }
        // No road without the hop in time: the plan in hand.
        auto first             = std::move(walk.search->paid);
        walk.search            = std::move(first);
        walk.search->fund.why  = spellfund::Why::NoRoad;
        auto paid              = std::move(walk.search->paidHops);
        return installFunded(walk, PChar, std::move(paid), tick);
    }
    if (over && walk.search)
    {
        if (dungeonRetry())
        {
            return PlanResult::Pending;
        }
        if (auto ridden = takeRide(*walk.search, false); !ridden.empty())
        {
            return settle(std::move(ridden), true);
        }
        walk.serviceOver = walk.search->serviceOver;
        walk.search.reset();
        return PlanResult::Over;
    }
    if (done && walk.search)
    {
        // S415 R34d (b): no road under the cap on pass 1: pass 2 first (it weighs the rides itself).
        if (!(walk.search->bestGoal >= 0 && walk.search->bestGoalTime <= cap) && dungeonRetry())
        {
            return PlanResult::Pending;
        }
        std::vector<Planned> hops;
        bool                 warpThere = false;
        bool                 byRide    = false;
        if (walk.search->bestGoal >= 0 && walk.search->bestGoalTime <= cap)
        {
            hops      = chainOf(*walk.search, static_cast<uint16>(walk.search->bestGoal));
            warpThere = chainLandsByWarp(*walk.search, static_cast<uint16>(walk.search->bestGoal));
        }
        if (auto ridden = takeRide(*walk.search, warpThere); !ridden.empty())
        {
            hops   = std::move(ridden);
            byRide = true;
        }
        if (hops.empty() && walk.search->serviceOver && walk.search->bestGoal >= 0)
        {
            hops = chainOf(*walk.search, static_cast<uint16>(walk.search->bestGoal));
        }
        if (!hops.empty())
        {
            return settle(std::move(hops), byRide);
        }
        if (dungeonRetry())
        {
            return PlanResult::Pending;
        }
        // A goal under the cap whose chain broke used to be no route, so the escape hop still runs.
        // Falling through to Over made that a hop-cap failure.
        const bool noGoal = walk.search->bestGoal < 0 || walk.search->bestGoalTime <= cap;
        walk.serviceOver  = walk.search->serviceOver;
        walk.search.reset();
        return noGoal ? PlanResult::None : PlanResult::Over;
    }
    if (done)
    {
        return none ? PlanResult::None : PlanResult::Over;
    }
    gSliceFull = steps >= kExpandPerPlan && walk.search != nullptr;
    return PlanResult::Pending;
}

// S415 R7: one plan slice with the FIFO bookkeeping. planSince is stamped by the first ask and cleared when the search
// ends (any result but Pending), so the module's order (routePlanWaiters) puts a waiting or unfinished plan first.
auto resume(Walk& walk, CCharEntity* PChar, const timer::time_point tick) -> PlanResult
{
    if (!walk.search)
    {
        return PlanResult::None;
    }
    if (walk.planSince == timer::time_point{})
    {
        walk.planSince = tick;
    }
    walk.planAsk  = tick; // S415 R8: the waiter is live while it keeps asking
    walk.planGate = false;
    struct Depth
    {
        Depth()
        {
            ++gResumeDepth;
        }
        ~Depth()
        {
            --gResumeDepth;
        }
        Depth(const Depth&)            = delete;
        auto operator=(const Depth&) = delete;
    };
    // S415 R8: the structural cap. resume() ran ONE slice (48 zones) per call, and a bot calls it once per think: an
    // away bot thinks every AWAY_THINK_EVERY ticks, so a search needing 13 slices took 13 thinks (21 s at 4) at best,
    // and the planner as a whole could never run more slices per tick than bots asking that tick. Now one think may
    // run up to AWAY_THINK_EVERY slices (so an away bot plans as fast as one that thinks every tick), as long as each
    // slice stopped only on the 48-zone cap and the next one is granted (MOVE_PLAN_MS, the reserved share or budget
    // room). The FIFO puts the oldest waiter first, so the extra slices finish the oldest plans first.
    PlanResult result = PlanResult::Pending;
    {
        [[maybe_unused]] Depth depth;
        // S415 R9: MOVE_PLAN_MIN_SLICES 0 is the R7 rule in full: one slice per think.
        const int perThink = movePlanMinSlices() == 0 ? 1 : static_cast<int>(std::clamp<uint32>(awayThinkEvery(), 1, 8));
        result             = resumeSearch(walk, PChar, tick);
        for (int run = 1; run < perThink && result == PlanResult::Pending && gSliceFull && walk.search != nullptr; ++run)
        {
            result = resumeSearch(walk, PChar, tick, true);
        }
    }
    if (result != PlanResult::Pending)
    {
        walk.planSince  = {};
        walk.planSlices = 0;
        ++gMinuteFinished;
    }
    return result;
}

auto doFallback(Walk& walk, CCharEntity* PChar, const std::string_view reason) -> RouteMove;

auto replan(const uint32 id, const std::string_view name, const position_t& at, const HopKind kind = HopKind::Line, const uint32 line = static_cast<uint32>(-1)) -> RouteMove
{
    const auto it = gWalks.find(id);
    if (it == gWalks.end())
    {
        return RouteMove::Failed;
    }
    auto& walk = it->second;
    if (walk.replanned)
    {
        if (moveFallbackSeconds() > 0)
        {
            if (auto* PChar = zoneutils::GetChar(id); PChar != nullptr)
            {
                return doFallback(walk, PChar, "same hop");
            }
        }
        return failRoute(id, name, "same hop");
    }
    if (kind == HopKind::Line && line != static_cast<uint32>(-1))
    {
        markBlocked(walk, line);
    }
    walk.replanned  = true;
    walk.hadFailure = true;
    walk.failedKind = kind;
    walk.failedAt   = at;
    walk.hops.clear();
    resetHop(walk, HopClear{ .zeroAt = true, .mesh = true, .search = true, .touch = true, .warp = true, .ride = true });
    ShowInfoFmt("bots: {} route replanned", name);
    return RouteMove::Moving;
}

void stepBack(CCharEntity* PChar, const position_t& origin, const timer::time_point tick, const std::string_view what)
{
    float dx  = PChar->loc.p.x - origin.x;
    float dz  = PChar->loc.p.z - origin.z;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len < 0.5f)
    {
        dx = 1.0f;
        dz = 0.0f;
    }
    else
    {
        dx /= len;
        dz /= len;
    }
    position_t back = PChar->loc.p;
    back.x += dx * 8.0f;
    back.z += dz * 8.0f;
    const auto label = what.empty() ? std::string_view("a zone line") : what;
    const auto goal = guardWalk(PChar, back, kLineStand, tick, label);
    if (goal.take != WalkTake::Stop)
    {
        moveToward(PChar, goal.point, goal.stop, tick);
    }
}

// ZoneHop keeps this pointer after the walk string is gone. Every trip name is a literal.
auto tripLiteral(const std::string& what) -> const char*
{
    if (const auto* own = questgroup::ownTripLiteral(what))
    {
        return own;
    }
    if (what == "follow" || what == "pfollow")
    {
        return "follow";
    }
    if (what == "camp")
    {
        return "camp";
    }
    if (what == "recruit")
    {
        return "recruit";
    }
    if (what == "starter")
    {
        return "starter";
    }
    if (what == kazhamride::kLabel)
    {
        return kazhamride::kLabel;
    }
    if (what == "party")
    {
        return "party";
    }
    if (what == "citizen")
    {
        return "citizen";
    }
    if (what == "prey")
    {
        return "prey";
    }
    if (what == "roam")
    {
        return "roam";
    }
    if (what == "solo")
    {
        return "solo";
    }
    if (what == "seeking")
    {
        return "seeking";
    }
    if (what == "farm")
    {
        return "farm";
    }
    if (what == "gather")
    {
        return "gather";
    }
    if (what == "fish")
    {
        return "fish";
    }
    if (what == "craft")
    {
        return "craft";
    }
    if (what == "shop")
    {
        return "shop";
    }
    if (what == "bazaar")
    {
        return "bazaar";
    }
    if (what == "auction")
    {
        return "auction";
    }
    if (what == "dynamis")
    {
        return "dynamis";
    }
    if (what == "idle")
    {
        return "idle";
    }
    return "walk";
}

// The trip name is a string literal in the caller. ZoneHop keeps that pointer.
auto walkCaller(const CCharEntity* PChar) -> const char*
{
    if (PChar == nullptr)
    {
        return "walk";
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end())
    {
        return "walk";
    }
    return tripLiteral(it->second.tripWhat);
}

auto tryCross(CCharEntity* PChar, const Edge& hop) -> Cross
{
    if (PChar->loc.zone == nullptr)
    {
        return Cross::No;
    }
    if (PChar->m_PMonstrosity != nullptr)
    {
        ShowInfoFmt("bots: {} zone line {} refused (monstrosity)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    auto* line = PChar->loc.zone->GetZoneLine(hop.lineId);
    if (line == nullptr || line->destinationZoneId != hop.to)
    {
        ShowInfoFmt("bots: {} zone line {} refused (missing)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (zoneutils::GetZoneIPP(hop.to) == 0)
    {
        ShowInfoFmt("bots: {} zone line {} refused (closed)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (zoneutils::IsZoneAtPlayerCap(hop.to, PChar->m_GMlevel > 0))
    {
        ShowInfoFmt("bots: {} zone line {} refused (full)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (rentalChocobo(PChar) && !zoneMountOk(hop.to))
    {
        ShowInfoFmt("bots: {} zone line {} refused (mounted)", PChar->getName(), hop.tag);
        return Cross::No;
    }
    if (walkZoneHeld(PChar, hop.to, walkCaller(PChar)))
    {
        return Cross::Held;
    }

    // The same fields GP_CLI_COMMAND_MAPRECT writes on a normal line. A bot has no client to send that packet.
    // nextSpawnPosition is the zone line's landing. A bad y there is what SendToZone writes into chars.
    position_t landed    = line->nextSpawnPosition();
    auto       dest      = line->destinationZoneId;
    const auto asked     = dest;
    const bool landingOk = charsPosOk(landed);
    const bool kept      = keepPosition(PChar, landed, dest, "zone line");
    // A bad landing can be replaced with a home point, and dest with that home zone. The walk
    // would then believe the bot arrived on hop.to. Refuse the line instead.
    if (!landingOk || !kept || dest != asked)
    {
        // Once per character per line. The walk steps back and replans onto the same line.
        static std::set<std::pair<uint32, std::string>> seen;
        if (seen.emplace(PChar->id, hop.tag).second)
        {
            ShowInfoFmt("bots: {} zone line {} refused (bad position)", PChar->getName(), hop.tag);
        }
        return Cross::No;
    }
    stand(PChar);
    PChar->ClearTrusts();
    PChar->status              = xi::Status::Disappear;
    PChar->loc.boundary        = 0;
    PChar->loc.destination     = dest;
    PChar->loc.p               = landed;
    PChar->requestedZoneChange = true;
    charutils::SavePrevZoneLineID(PChar, line->zoneLineId);
    if (PChar->shouldPetPersistThroughZoning())
    {
        PChar->setPetZoningInfo();
    }
    // travel() notes the swap. A walked line has to as well, or the one-minute hold never starts.
    if (const auto it = gWalks.find(PChar->id); it != gWalks.end() && moveFreeLabel(it->second.tripWhat))
    {
        noteMoveSwap(PChar, dest, tripLiteral(it->second.tripWhat));
    }
    return Cross::Went;
}

// realFollow: a walk to a real player. A leftover selected target with auto-attack off is not a fight
// there; treating it as one froze the follow after a pool party (routeToZone stood every tick and
// never logged a zone line). Every other trip keeps the old rule: a battle target pauses the walk,
// so a bot that is casting on or pulling a mob does not walk onto a zone line mid-fight.
auto paused(const CCharEntity* PChar, const bool realFollowWalk) -> bool
{
    if (PChar->PAI == nullptr || PChar->isDead())
    {
        return true;
    }
    if (PChar->PAI->IsEngaged())
    {
        return true;
    }
    return !realFollowWalk && PChar->GetBattleTarget() != nullptr;
}

struct CrystalRow
{
    uint16 zone;
    uint8  local;
    uint8  index;
};

struct GuideRow
{
    uint16 zone;
    uint8  bit;
    uint8  set;
    uint8  menu;
    float  x;
    float  y;
    float  z;
    uint8  rot;
};

// homepoint.lua homepointData, index 0-121. live is 0 for Al Zahbi (index 67) and any 0,0 landing.
struct HomeDef
{
    uint8  group;
    uint8  fee;
    uint16 zone;
    float  x;
    float  y;
    float  z;
    uint8  rot;
    uint8  live;
};

// homepoint.lua homepointData, index 0-121. group, fee, zone, landing, rotation, live.
constexpr HomeDef kHome[122] = {
    { 1, 1, 230, -85.554f, 1.000f, -64.554f, 45, 1 }, // 0
    { 1, 1, 230, 44.100f, 2.000f, -34.500f, 170, 1 }, // 1
    { 1, 1, 230, 140.500f, -2.000f, 121.000f, 0, 1 }, // 2
    { 1, 1, 231, -178.000f, 4.000f, 71.000f, 0, 1 }, // 3
    { 1, 1, 231, 10.000f, -0.200f, 95.000f, 0, 1 }, // 4
    { 1, 1, 231, 70.000f, -0.200f, 10.000f, 0, 1 }, // 5
    { 1, 1, 232, -38.000f, -4.000f, -63.000f, 0, 1 }, // 6
    { 1, 1, 232, 48.000f, -12.000f, -105.000f, 0, 1 }, // 7
    { 1, 1, 232, -6.000f, -13.000f, -150.000f, 0, 1 }, // 8
    { 2, 1, 234, 39.000f, 0.000f, -43.000f, 0, 1 }, // 9
    { 2, 1, 234, 118.000f, 1.000f, -58.000f, 0, 1 }, // 10
    { 2, 1, 235, -342.000f, -10.000f, -154.000f, 0, 1 }, // 11
    { 2, 1, 235, -328.000f, -12.000f, -33.000f, 0, 1 }, // 12
    { 2, 1, 235, -189.000f, -8.000f, 26.000f, 0, 1 }, // 13
    { 2, 1, 236, 124.000f, 8.000f, 7.000f, 0, 1 }, // 14
    { 2, 1, 236, 42.000f, 8.500f, -244.000f, 0, 1 }, // 15
    { 2, 1, 237, 46.000f, -14.000f, -19.000f, 0, 1 }, // 16
    { 3, 1, 238, -32.000f, -5.000f, 132.000f, 0, 1 }, // 17
    { 3, 1, 238, 138.500f, 0.000f, -14.000f, 0, 1 }, // 18
    { 3, 1, 239, -72.000f, -5.000f, 125.000f, 0, 1 }, // 19
    { 3, 1, 239, -212.000f, 0.000f, -99.000f, 0, 1 }, // 20
    { 3, 1, 239, 31.000f, -6.500f, -40.000f, 0, 1 }, // 21
    { 3, 1, 240, -188.000f, -4.000f, 101.000f, 0, 1 }, // 22
    { 3, 1, 240, -207.000f, -8.000f, 210.000f, 0, 1 }, // 23
    { 3, 1, 240, 180.000f, -12.000f, 226.000f, 0, 1 }, // 24
    { 3, 1, 241, 9.000f, -2.000f, 0.000f, 0, 1 }, // 25
    { 3, 1, 241, 107.000f, -5.000f, -56.000f, 0, 1 }, // 26
    { 3, 1, 241, -92.000f, -5.000f, 62.000f, 0, 1 }, // 27
    { 3, 1, 241, 74.000f, -7.000f, -139.000f, 0, 1 }, // 28
    { 4, 1, 243, -6.000f, 3.000f, 0.000f, 0, 1 }, // 29
    { 4, 1, 243, 53.000f, 9.000f, -57.000f, 0, 1 }, // 30
    { 4, 1, 243, -67.000f, 6.000f, -25.000f, 1, 1 }, // 31
    { 4, 1, 244, -99.000f, 0.000f, 167.000f, 0, 1 }, // 32
    { 4, 1, 244, 32.000f, -1.000f, -44.000f, 0, 1 }, // 33
    { 4, 1, 244, -52.000f, 1.000f, 16.000f, 0, 1 }, // 34
    { 4, 1, 245, -99.000f, 0.000f, -183.000f, 0, 1 }, // 35
    { 4, 1, 245, 18.000f, -1.000f, 54.000f, 0, 1 }, // 36
    { 4, 1, 246, 37.000f, 0.000f, 9.000f, 0, 1 }, // 37
    { 4, 1, 246, -155.000f, -1.000f, -4.000f, 0, 1 }, // 38
    { 0, 1, 250, 78.000f, -13.000f, -94.000f, 0, 1 }, // 39
    { 0, 1, 249, -13.000f, -15.000f, 87.000f, 0, 1 }, // 40
    { 8, 1, 252, -27.000f, 0.000f, -47.000f, 0, 1 }, // 41
    { 9, 1, 247, -29.000f, 0.000f, -76.000f, 0, 1 }, // 42
    { 0, 1, 248, 36.000f, -11.000f, 35.000f, 0, 1 }, // 43
    { 5, 1, 256, -84.000f, 4.000f, -32.000f, 128, 1 }, // 44
    { 5, 1, 257, -51.000f, 0.000f, 59.000f, 128, 1 }, // 45
    { 0, 2, 261, -107.000f, 3.000f, 295.000f, 128, 1 }, // 46
    { 0, 2, 262, -193.000f, -0.500f, -252.000f, 128, 1 }, // 47
    { 0, 2, 265, -415.000f, -63.200f, 409.000f, 106, 1 }, // 48
    { 0, 2, 263, -420.000f, 0.000f, -62.000f, 64, 1 }, // 49
    { 0, 2, 266, -23.000f, 0.000f, 174.000f, 0, 1 }, // 50
    { 0, 2, 267, 210.000f, 20.299f, 315.000f, 192, 1 }, // 51
    { 0, 2, 142, 434.000f, -40.000f, 171.000f, 0, 1 }, // 52
    { 0, 2, 143, 109.000f, -38.000f, -147.000f, 0, 1 }, // 53
    { 0, 2, 145, -132.000f, -3.000f, -303.000f, 0, 1 }, // 54
    { 0, 2, 204, 243.000f, -24.000f, 62.000f, 0, 1 }, // 55
    { 0, 2, 208, -984.000f, 17.000f, -289.000f, 0, 1 }, // 56
    { 0, 2, 160, -80.000f, 46.000f, 62.000f, 0, 1 }, // 57
    { 0, 2, 162, -554.000f, -70.000f, 66.000f, 0, 1 }, // 58
    { 0, 2, 130, 5.000f, -42.000f, 526.000f, 0, 1 }, // 59
    { 0, 2, 130, -312.000f, -42.000f, -422.000f, 0, 1 }, // 60
    { 0, 2, 130, -499.000f, -42.000f, 167.000f, 0, 1 }, // 61
    { 0, 2, 130, 500.000f, -42.000f, 158.000f, 0, 1 }, // 62
    { 0, 2, 130, 305.000f, -42.000f, -427.000f, 0, 1 }, // 63
    { 6, 1, 26, -1.000f, -28.000f, 107.000f, 0, 1 }, // 64
    { 7, 1, 50, -21.000f, 0.000f, -21.000f, 0, 1 }, // 65
    { 0, 1, 53, -20.000f, 0.000f, -25.000f, 0, 1 }, // 66
    { 0, 1, 48, 0.000f, 0.000f, 0.000f, 0, 0 }, // 67
    { 0, 1, 80, -85.000f, 1.000f, -66.000f, 0, 1 }, // 68
    { 0, 1, 87, -293.000f, -10.000f, -102.000f, 0, 1 }, // 69
    { 0, 1, 94, -32.000f, -5.000f, 131.000f, 0, 1 }, // 70
    { 0, 2, 158, -365.000f, -176.500f, -36.000f, 0, 1 }, // 71
    { 0, 2, 178, -13.000f, 48.000f, 61.000f, 0, 1 }, // 72
    { 0, 2, 29, -520.000f, -18.000f, 505.000f, 127, 1 }, // 73
    { 0, 2, 52, -98.000f, -10.000f, -493.000f, 192, 1 }, // 74
    { 0, 2, 79, -449.000f, 13.000f, -497.000f, 0, 1 }, // 75
    { 0, 2, 5, 64.000f, -196.000f, 181.000f, 0, 1 }, // 76
    { 0, 2, 5, 380.000f, 23.000f, -62.000f, 0, 1 }, // 77
    { 0, 2, 5, 424.000f, -32.000f, 221.000f, 0, 1 }, // 78
    { 0, 2, 5, 64.000f, -96.000f, 461.000f, 0, 1 }, // 79
    { 0, 2, 5, -220.000f, -1.000f, -62.000f, 0, 1 }, // 80
    { 0, 2, 7, -200.000f, -10.000f, 342.000f, 0, 1 }, // 81
    { 0, 2, 9, -58.000f, 40.000f, 14.000f, 64, 1 }, // 82
    { 0, 2, 12, 445.000f, 27.000f, -22.000f, 0, 1 }, // 83
    { 0, 2, 30, 189.000f, 0.000f, 362.000f, 0, 1 }, // 84
    { 0, 2, 33, 7.000f, 0.000f, 709.000f, 192, 1 }, // 85
    { 0, 2, 33, -532.000f, 0.000f, 447.000f, 128, 1 }, // 86
    { 0, 2, 33, 569.000f, 0.000f, 410.000f, 192, 1 }, // 87
    { 0, 2, 34, -12.000f, 0.000f, -288.000f, 192, 1 }, // 88
    { 0, 2, 35, -426.000f, 0.000f, 368.000f, 224, 1 }, // 89
    { 0, 2, 61, -540.844f, -4.000f, 70.809f, 74, 1 }, // 90
    { 0, 2, 113, -303.000f, -8.000f, 526.000f, 0, 1 }, // 91
    { 0, 2, 153, 88.000f, -15.000f, -217.000f, 0, 1 }, // 92
    { 0, 2, 160, 182.000f, 34.000f, -62.000f, 223, 1 }, // 93
    { 0, 2, 204, 102.000f, 0.000f, 269.000f, 191, 1 }, // 94
    { 0, 2, 205, -63.000f, 50.000f, 81.000f, 192, 1 }, // 95
    { 0, 2, 208, 573.000f, 9.000f, -500.000f, 0, 1 }, // 96
    { 1, 1, 230, -165.000f, -1.000f, 12.000f, 65, 1 }, // 97
    { 1, 1, 231, -132.000f, 12.000f, 194.000f, 170, 1 }, // 98
    { 2, 1, 234, 87.000f, 7.000f, 1.000f, 0, 1 }, // 99
    { 2, 1, 235, -192.000f, -6.000f, -69.000f, 0, 1 }, // 100
    { 2, 1, 236, -127.000f, -6.000f, 8.000f, 206, 1 }, // 101
    { 2, 1, 237, -76.000f, 2.000f, 3.000f, 124, 1 }, // 102
    { 3, 1, 238, 5.000f, -4.000f, -175.000f, 130, 1 }, // 103
    { 8, 1, 252, -65.000f, -5.000f, 54.000f, 127, 1 }, // 104
    { 9, 1, 247, -21.000f, 8.000f, 110.000f, 64, 1 }, // 105
    { 7, 1, 50, 130.000f, 0.000f, -16.000f, 0, 1 }, // 106
    { 7, 1, 50, -108.000f, -6.000f, 108.000f, 192, 1 }, // 107
    { 7, 1, 50, -99.000f, 0.000f, -68.000f, 0, 1 }, // 108
    { 5, 1, 256, 32.000f, 0.000f, -164.000f, 32, 1 }, // 109
    { 5, 1, 257, -51.000f, 0.000f, -96.000f, 96, 1 }, // 110
    { 0, 2, 137, 223.000f, -13.000f, -254.000f, 0, 1 }, // 111
    { 0, 2, 281, 5.539f, -0.434f, 8.133f, 73, 1 }, // 112
    { 0, 2, 155, -554.000f, -70.000f, 66.000f, 128, 1 }, // 113
    { 0, 1, 126, -212.000f, -21.000f, 93.000f, 64, 1 }, // 114
    { 0, 1, 169, -257.500f, 24.000f, 82.000f, 192, 1 }, // 115
    { 0, 2, 276, 757.000f, 120.000f, 17.500f, 128, 1 }, // 116
    { 0, 2, 25, -65.000f, -17.500f, 563.000f, 224, 1 }, // 117
    { 3, 1, 238, -92.000f, -2.000f, 54.000f, 155, 1 }, // 118
    { 3, 1, 241, -43.500f, 0.000f, -145.000f, 0, 1 }, // 119
    { 6, 1, 26, 14.000f, -9.960f, -5.000f, 0, 1 }, // 120
    { 6, 1, 26, 73.590f, -36.149f, 38.870f, 0, 1 }, // 121
};

// zone, HomePoint#N, hpIndex. Built from the zone scripts' hpIndex. 67 is omitted.
constexpr CrystalRow kCrystals[] = {
    { 5, 1, 76 },
    { 5, 2, 77 },
    { 5, 3, 78 },
    { 5, 4, 79 },
    { 5, 5, 80 },
    { 7, 1, 81 },
    { 9, 1, 82 },
    { 12, 1, 83 },
    { 25, 1, 117 },
    { 26, 1, 64 },
    { 26, 2, 120 },
    { 26, 3, 121 },
    { 29, 1, 73 },
    { 30, 1, 84 },
    { 33, 1, 85 },
    { 33, 2, 86 },
    { 33, 3, 87 },
    { 34, 1, 88 },
    { 35, 1, 89 },
    { 50, 1, 65 },
    { 50, 2, 106 },
    { 50, 3, 107 },
    { 50, 4, 108 },
    { 52, 1, 74 },
    { 53, 1, 66 },
    { 61, 1, 90 },
    { 79, 1, 75 },
    { 80, 1, 68 },
    { 87, 1, 69 },
    { 94, 1, 70 },
    { 113, 1, 91 },
    { 126, 1, 114 },
    { 130, 1, 59 },
    { 130, 2, 60 },
    { 130, 3, 61 },
    { 130, 4, 62 },
    { 130, 5, 63 },
    { 137, 1, 111 },
    { 142, 1, 52 },
    { 143, 1, 53 },
    { 145, 1, 54 },
    { 153, 1, 92 },
    { 155, 1, 113 },
    { 158, 1, 71 },
    { 160, 1, 57 },
    { 160, 2, 93 },
    { 162, 1, 58 },
    { 169, 1, 115 },
    { 178, 1, 72 },
    { 204, 1, 55 },
    { 204, 2, 94 },
    { 205, 1, 95 },
    { 208, 1, 56 },
    { 208, 2, 96 },
    { 230, 1, 0 },
    { 230, 2, 1 },
    { 230, 3, 2 },
    { 230, 4, 97 },
    { 231, 1, 3 },
    { 231, 2, 4 },
    { 231, 3, 5 },
    { 231, 4, 98 },
    { 232, 1, 6 },
    { 232, 2, 7 },
    { 232, 3, 8 },
    { 234, 1, 9 },
    { 234, 2, 10 },
    { 234, 3, 99 },
    { 235, 1, 11 },
    { 235, 2, 12 },
    { 235, 3, 13 },
    { 235, 4, 100 },
    { 236, 1, 14 },
    { 236, 2, 15 },
    { 236, 3, 101 },
    { 237, 1, 16 },
    { 237, 2, 102 },
    { 238, 1, 17 },
    { 238, 2, 18 },
    { 238, 3, 103 },
    { 238, 4, 118 },
    { 239, 1, 19 },
    { 239, 2, 20 },
    { 239, 3, 21 },
    { 240, 1, 22 },
    { 240, 2, 23 },
    { 240, 3, 24 },
    { 241, 1, 25 },
    { 241, 2, 26 },
    { 241, 3, 27 },
    { 241, 4, 28 },
    { 241, 5, 119 },
    { 243, 1, 29 },
    { 243, 2, 30 },
    { 243, 3, 31 },
    { 244, 1, 32 },
    { 244, 2, 33 },
    { 244, 3, 34 },
    { 245, 1, 35 },
    { 245, 2, 36 },
    { 246, 1, 37 },
    { 246, 2, 38 },
    { 247, 1, 42 },
    { 247, 2, 105 },
    { 248, 1, 43 },
    { 249, 1, 40 },
    { 250, 1, 39 },
    { 252, 1, 41 },
    { 252, 2, 104 },
    { 256, 1, 44 },
    { 256, 2, 109 },
    { 257, 1, 45 },
    { 257, 2, 110 },
    { 261, 1, 46 },
    { 262, 1, 47 },
    { 263, 1, 49 },
    { 265, 1, 48 },
    { 266, 1, 50 },
    { 267, 1, 51 },
    { 276, 1, 116 },
    { 281, 1, 112 },
};

// zone, bit (groupIndex - 1), set (group - 1), menu id, stand. survival_guide_map.lua.
constexpr GuideRow kGuides[] = {
    { 2, 23, 1, 15, 224.99f, -2.00f, -529.26f, 192 },
    { 4, 24, 1, 31, 493.72f, -3.04f, 728.05f, 0 },
    { 11, 18, 0, 65, -260.78f, 8.00f, -54.00f, 128 },
    { 24, 16, 0, 66, -554.00f, -6.20f, -57.11f, 192 },
    { 25, 25, 1, 67, -60.98f, -29.96f, 262.22f, 64 },
    { 26, 19, 2, 4, -4.99f, -28.08f, 103.10f, 64 },
    { 27, 26, 1, 68, 253.18f, 0.00f, -266.02f, 128 },
    { 28, 27, 1, 69, -219.99f, -12.00f, 58.27f, 64 },
    { 50, 20, 2, 5, 133.13f, 0.00f, 16.17f, 224 },
    { 51, 28, 1, 70, -838.97f, -20.00f, 99.19f, 64 },
    { 53, 21, 2, 74, -18.80f, 0.00f, -33.01f, 128 },
    { 54, 26, 2, 75, 475.97f, -15.64f, -20.00f, 128 },
    { 62, 27, 2, 73, 503.23f, -0.17f, 241.76f, 32 },
    { 65, 29, 1, 71, 217.16f, -23.84f, -103.14f, 32 },
    { 68, 30, 1, 72, 5.00f, 20.67f, -89.98f, 128 },
    { 79, 25, 2, 76, -660.00f, -13.36f, 342.78f, 64 },
    { 80, 22, 2, 77, 82.02f, 1.00f, -66.79f, 64 },
    { 81, 31, 1, 78, 662.02f, -18.96f, -595.91f, 64 },
    { 82, 0, 2, 79, -193.97f, -7.75f, -493.80f, 64 },
    { 83, 1, 2, 85, -521.01f, -32.36f, 205.91f, 192 },
    { 84, 2, 2, 80, -404.00f, -16.02f, -164.28f, 192 },
    { 87, 23, 2, 82, -246.17f, 0.00f, 94.13f, 160 },
    { 88, 3, 2, 83, -289.00f, 38.64f, 531.99f, 192 },
    { 89, 4, 2, 84, 794.00f, 71.48f, 773.16f, 64 },
    { 90, 5, 2, 86, 547.80f, 25.00f, -341.00f, 0 },
    { 91, 6, 2, 87, -38.00f, 0.50f, -866.97f, 224 },
    { 94, 24, 2, 89, -57.08f, -5.71f, 215.99f, 128 },
    { 95, 7, 2, 90, 83.00f, -24.65f, 566.09f, 192 },
    { 96, 8, 2, 91, 125.37f, -20.91f, 605.38f, 224 },
    { 97, 9, 2, 92, 732.90f, -33.50f, -10.00f, 0 },
    { 98, 10, 2, 93, 475.97f, -8.04f, -438.29f, 192 },
    { 100, 0, 0, 6, -451.40f, -19.75f, -218.00f, 128 },
    { 102, 28, 0, 10, 774.35f, 29.00f, -18.57f, 224 },
    { 103, 1, 0, 11, 137.90f, -7.50f, 97.00f, 162 },
    { 104, 2, 0, 16, 62.99f, 0.00f, -12.75f, 65 },
    { 105, 29, 0, 17, -67.00f, -1.70f, 448.25f, 192 },
    { 106, 3, 0, 20, -581.84f, 40.00f, 53.14f, 96 },
    { 108, 30, 0, 12, -223.00f, 71.07f, 828.00f, 32 },
    { 109, 4, 0, 24, 466.06f, 24.00f, 410.91f, 32 },
    { 110, 31, 0, 25, -227.97f, 4.54f, 386.94f, 64 },
    { 111, 7, 0, 40, -28.92f, -59.00f, -124.07f, 32 },
    { 112, 8, 0, 42, 203.98f, -24.27f, -204.31f, 192 },
    { 113, 13, 0, 53, -186.67f, 7.90f, -67.00f, 128 },
    { 114, 12, 0, 50, -258.88f, 8.60f, -265.00f, 128 },
    { 115, 5, 0, 28, -14.75f, -12.00f, 315.75f, 0 },
    { 117, 0, 1, 32, -160.00f, 47.25f, 647.11f, 192 },
    { 118, 6, 0, 33, -485.74f, -32.00f, 47.32f, 64 },
    { 119, 10, 0, 36, -297.76f, 17.00f, 422.22f, 224 },
    { 120, 1, 1, 37, 344.83f, 6.22f, -255.30f, 96 },
    { 121, 11, 0, 47, -44.98f, 0.27f, -149.86f, 64 },
    { 122, 15, 1, 48, 13.75f, -28.25f, 54.04f, 32 },
    { 123, 14, 0, 57, -239.51f, 0.00f, -402.77f, 64 },
    { 124, 15, 0, 61, 197.82f, 0.00f, -81.82f, 160 },
    { 125, 16, 1, 51, 419.33f, -3.12f, 11.68f, 32 },
    { 126, 9, 0, 44, -251.98f, -19.96f, 298.21f, 64 },
    { 127, 28, 2, 45, 337.41f, 26.63f, -73.95f, 128 },
    { 128, 30, 2, 54, -163.30f, -8.29f, 23.04f, 0 },
    { 130, 17, 0, 64, 12.99f, -54.16f, -594.21f, 192 },
    { 136, 11, 2, 95, -144.01f, -80.13f, 232.59f, 192 },
    { 138, 12, 2, 96, 372.00f, -12.05f, -23.78f, 64 },
    { 141, 2, 1, 7, -142.24f, -19.93f, 7.75f, 96 },
    { 147, 3, 1, 26, -263.99f, 1.59f, 105.86f, 192 },
    { 149, 4, 1, 18, 221.75f, -1.00f, -10.00f, 0 },
    { 151, 5, 1, 38, -221.00f, 0.25f, -14.25f, 192 },
    { 154, 29, 2, 49, -60.33f, -1.17f, -33.69f, 160 },
    { 159, 17, 1, 62, 60.01f, -8.00f, 58.19f, 64 },
    { 161, 6, 1, 43, 372.00f, -12.05f, -23.85f, 64 },
    { 164, 13, 2, 94, -301.80f, -6.08f, 127.37f, 128 },
    { 166, 7, 1, 41, -145.24f, 4.37f, -298.79f, 160 },
    { 167, 19, 0, 8, -12.88f, 0.10f, 25.45f, 0 },
    { 169, 20, 0, 29, -308.25f, 15.00f, 260.78f, 192 },
    { 171, 14, 2, 88, 363.99f, -32.20f, -22.07f, 64 },
    { 172, 0, 3, 21, -10.05f, 0.00f, 5.81f, 192 },
    { 173, 18, 1, 22, -463.82f, -10.08f, -22.20f, 32 },
    { 174, 19, 1, 55, -16.84f, -20.47f, -237.00f, 0 },
    { 175, 15, 2, 81, 419.29f, -52.25f, -99.41f, 128 },
    { 176, 20, 1, 58, 223.97f, -23.71f, 334.99f, 128 },
    { 184, 8, 1, 46, 462.73f, 0.00f, -51.00f, 0 },
    { 190, 9, 1, 9, -120.23f, 0.00f, 248.57f, 0 },
    { 191, 10, 1, 23, -23.16f, 0.35f, 0.15f, 160 },
    { 192, 11, 1, 30, 452.94f, -8.00f, 181.07f, 192 },
    { 193, 12, 1, 13, -102.91f, 0.10f, 632.90f, 128 },
    { 195, 21, 0, 19, 419.21f, -52.25f, -99.50f, 128 },
    { 196, 13, 1, 14, 59.91f, -67.93f, -267.18f, 192 },
    { 197, 22, 0, 27, 364.00f, -32.20f, -22.03f, 64 },
    { 198, 14, 1, 34, -338.99f, -12.21f, -179.00f, 0 },
    { 200, 23, 0, 39, -381.75f, -6.00f, 363.50f, 128 },
    { 205, 31, 2, 63, 89.00f, 0.32f, -298.11f, 192 },
    { 212, 21, 1, 56, 296.68f, -40.42f, 64.68f, 96 },
    { 213, 22, 1, 35, -62.30f, -20.10f, -280.69f, 160 },
    { 231, 24, 0, 0, -175.21f, -4.00f, 80.00f, 0 },
    { 234, 25, 0, 1, 18.82f, 0.00f, -115.00f, 0 },
    { 240, 26, 0, 2, -220.00f, -8.09f, 180.15f, 64 },
    { 243, 27, 0, 3, 44.25f, 10.00f, -69.00f, 128 },
    { 247, 18, 2, 52, -3.41f, -2.70f, -93.60f, 64 },
    { 250, 16, 2, 59, -41.21f, -10.00f, -93.00f, 0 },
    { 252, 17, 2, 60, -13.84f, 1.10f, -33.14f, 32 },
    { 257, 1, 3, 97, -53.50f, 0.15f, -116.93f, 64 },
};

auto crystalIndex(const uint16 zone, const int local) -> int
{
    if (local <= 0 || local > 255)
    {
        return -1;
    }
    const auto number = static_cast<uint8>(local);
    for (const auto& row : kCrystals)
    {
        if (row.zone == zone && row.local == number)
        {
            return row.index;
        }
    }
    return -1;
}

auto guideRow(const uint16 zone) -> const GuideRow*
{
    for (const auto& row : kGuides)
    {
        if (row.zone == zone)
        {
            return &row;
        }
    }
    return nullptr;
}

// "HomePoint#3" -> 3. Anything else is not a crystal. The script name is the NPC's internal name.
auto homeNumber(const std::string& name) -> int
{
    if (name.compare(0, 10, "HomePoint#") != 0)
    {
        return -1;
    }
    int number = 0;
    for (std::size_t i = 10; i < name.size(); ++i)
    {
        const auto c = static_cast<unsigned char>(name[i]);
        if (c < '0' || c > '9')
        {
            return -1;
        }
        number = number * 10 + static_cast<int>(c - '0');
    }
    return number > 0 ? number : -1;
}

auto holdsBit(const uint32 access[4], const uint8 bit, const uint8 set) -> bool
{
    if (set > 3 || bit > 31)
    {
        return true;
    }
    return (access[set] & (1u << bit)) != 0;
}

auto sameHome(const location_t& saved, const location_t& now) -> bool
{
    return saved.destination == now.destination && saved.p.x == now.p.x && saved.p.y == now.p.y && saved.p.z == now.p.z &&
           saved.p.rotation == now.p.rotation;
}

auto homePos(const HomeDef& row) -> position_t
{
    position_t at{};
    at.x        = row.x;
    at.y        = row.y;
    at.z        = row.z;
    at.rotation = row.rot;
    return at;
}

auto guidePos(const GuideRow& row) -> position_t
{
    position_t at{};
    at.x        = row.x;
    at.y        = row.y;
    at.z        = row.z;
    at.rotation = row.rot;
    return at;
}

// One live crystal in this zone, in table order. Index 122 and a dead landing are not origins.
struct CrystalPick
{
    uint8          index{};
    uint8          local{};
    position_t     at{};
    const HomeDef* def{};
};

auto crystalsIn(const uint16 zone) -> std::vector<CrystalPick>
{
    std::vector<CrystalPick> origins;
    for (const auto& row : kCrystals)
    {
        if (row.zone != zone || row.index >= 122)
        {
            continue;
        }
        const auto& def = kHome[row.index];
        if (def.live == 0)
        {
            continue;
        }
        origins.push_back(CrystalPick{ row.index, row.local, homePos(def), &def });
    }
    return origins;
}

auto homeLink(const uint8 index, const uint8 local, const uint32 gil, const uint16 fromZone, const HomeDef& dest, const position_t& standAt) -> WarpLink
{
    WarpLink link;
    link.kind   = HopKind::Home;
    link.index  = index;
    link.local  = local;
    link.gil    = gil;
    link.option = kHomeTeleport | (static_cast<uint32>(index) << 16);
    link.from   = static_cast<xi::ZoneId>(fromZone);
    link.to     = static_cast<xi::ZoneId>(dest.zone);
    link.stand  = standAt;
    link.land   = homePos(dest);
    return link;
}

auto guideLink(const uint8 menu, const uint32 gil, const uint16 fromZone, const GuideRow& dest, const position_t& standAt) -> WarpLink
{
    WarpLink link;
    link.kind   = HopKind::Guide;
    link.menu   = menu;
    link.gil    = gil;
    link.option = kGuideTeleport | (static_cast<uint32>(menu) << 16);
    link.from   = static_cast<xi::ZoneId>(fromZone);
    link.to     = static_cast<xi::ZoneId>(dest.zone);
    link.stand  = standAt;
    link.land   = guidePos(dest);
    return link;
}

// The same pay the home point and survival guide scripts use. Commit writes the inventory row.
auto payMenuGil(CCharEntity* PChar, const uint32 gil) -> bool
{
    if (gil == 0)
    {
        return true;
    }
    if (PChar == nullptr)
    {
        return false;
    }
    auto transaction = ItemClaimTransaction::start(PChar);
    return transaction && transaction->pay(gil) && transaction->commit();
}

// Slot 0 is the gil the stock delGil reads. A missing stack is nothing to spend.
auto gilOf(const CCharEntity* PChar) -> uint32
{
    if (PChar == nullptr)
    {
        return 0;
    }
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return 0;
    }
    auto* item = bag->GetItem(0);
    if (item == nullptr || !item->isType(ITEM_CURRENCY))
    {
        return 0;
    }
    return item->getQuantity();
}

// modules/custom/lua/homepoint.lua replaces the teleport menu when it is loaded and xi.pre(SOA) is true.
// xi.pre is RESTRICT_CONTENT on and ENABLE_SOA off. A server that never lists the file keeps the stock menu.
auto eraHomeMenu() -> bool
{
    static int listed = -1;
    if (listed < 0)
    {
        bool              found = false;
        std::ifstream     file("./modules/init.txt");
        std::string       line;
        const std::string target = "./modules/custom/lua/homepoint.lua";
        while (std::getline(file, line))
        {
            if (line.empty() || line[0] == '#')
            {
                continue;
            }
            const auto path = trim("./modules/" + line, " \t\r\n");
            if (path == target || (!path.empty() && target.starts_with(path.back() == '/' ? path : path + "/")))
            {
                found = true;
            }
        }
        listed = found ? 1 : 0;
    }
    if (listed == 0)
    {
        return false;
    }
    // xi.pre(SOA): the override menu exists only while content is restricted and Seekers is off.
    const bool restricted = settings::get<uint8>("main.RESTRICT_CONTENT") != 0;
    const bool soa        = settings::get<uint8>("main.ENABLE_SOA") != 0;
    return restricted && !soa;
}

// Stock onTrigger teleports only when HOMEPOINT_TELEPORT is 1. The era menu has no teleport option.
auto homeWarpOpen() -> bool
{
    return settings::get<uint8>("main.HOMEPOINT_TELEPORT") == 1 && !eraHomeMenu();
}

// homepoint.lua getCost. Same non-zero group is free. Otherwise 500 * dest.fee, / 5 with Rhapsody in White.
auto homeCost(const HomeDef& from, const HomeDef& to, const bool rhyme) -> uint32
{
    if (from.group != 0 && from.group == to.group)
    {
        return 0;
    }
    const uint32 raw = 500u * static_cast<uint32>(to.fee);
    return rhyme ? raw / 5u : raw;
}

// survival_guide.lua: 1000 gil, or floor(1000/5) with Rhapsody in White. Valor and the tutorial bit are not used.
auto guideCost(const bool rhyme) -> uint32
{
    return rhyme ? 200u : 1000u;
}

void offerWarp(Search& search, uint16 fromNode, WarpLink link, float seconds, float cap, float tie)
{
    const auto dest = zoneIndex(link.to);
    if (dest < 0 || fromNode >= search.width)
    {
        return;
    }
    const auto v = search.nodes.nodeOf(static_cast<uint16>(dest), true, link.land.y, search.nodes.tier(fromNode));
    if (v >= search.width)
    {
        return;
    }
    const auto spent = search.gil[fromNode] + link.gil;
    const auto idx   = static_cast<int32>(search.links.size());
    noteEdgeOffer(search, link.kind);
    search.links.push_back(std::move(link));
    const float next = search.dist[fromNode] + seconds;
    relaxNode(search, v, next, spent, -2 - idx, fromNode, search.links.back().land, cap, tie);
}

// One warp out of this zone, onto layer 1. Later zones on that layer only walk lines.
void considerWarps(Search& search, CCharEntity* PChar, const uint16 node, bool rental, float cap, float tie, const std::string_view what)
{
    // S415 R29: node is a layer-0 node (North Gustaberg's terrace included); zone is its zone.
    const auto zone = nodeZone(search, node);
    if (PChar == nullptr || zone >= MAX_ZONEID || node >= search.width)
    {
        return;
    }
    const bool   rhyme = charutils::hasKeyItem(PChar, xi::KeyItem::RhapsodyInWhite);
    // The trip that buys a scroll: what is left above its price after the hops before this one.
    const uint32 kept  = search.fund.reserve != 0 ? search.fund.reserve + search.gil[node] : 0u;
    const uint32 gil   = gilOf(PChar) > kept ? gilOf(PChar) - kept : 0u;
    const auto   blockMount = [&](const xi::ZoneId dest) {
        return rental && !zoneMountOk(dest);
    };

    if (homeWarpOpen())
    {
        // Shorter walk wins. The same walk keeps the cheaper crystal. nearerWarp ranks by cost only.
        const auto origins = crystalsIn(zone);
        if (!origins.empty())
        {
            const auto* access = PChar->teleport.homepoint.access;
            for (uint8 index = 0; index < 122; ++index)
            {
                const auto& dest = kHome[index];
                if (dest.live == 0 || dest.zone == zone)
                {
                    continue;
                }
                if (blocksPast(static_cast<xi::ZoneId>(dest.zone), static_cast<xi::ZoneId>(search.goal), what))
                {
                    continue;
                }
                if (skipRoadDeathZone(PChar, dest.zone, search.goal, what))
                {
                    continue;
                }
                if (!holdsBit(access, static_cast<uint8>(index % 32), static_cast<uint8>(index / 32)))
                {
                    continue;
                }
                const CrystalPick* best     = nullptr;
                float              bestWalk = std::numeric_limits<float>::infinity();
                uint32             bestGil  = 0;
                for (const auto& origin : origins)
                {
                    const auto cost = homeCost(*origin.def, dest, rhyme);
                    if (gil < cost)
                    {
                        continue;
                    }
                    // S415 R30 (6): a crystal on the other North Gustaberg level from this node is cliffs away.
                    if (partylocal::ngStandOffLevel(zone, origin.at.x, origin.at.y, origin.at.z, search.nodes.isTerrace(node)))
                    {
                        continue;
                    }
                    const auto walk = walkSeconds(PChar, search.entry[node], origin.at);
                    if (best != nullptr && (walk > bestWalk || (walk == bestWalk && cost >= bestGil)))
                    {
                        continue;
                    }
                    best     = &origin;
                    bestWalk = walk;
                    bestGil  = cost;
                }
                if (best == nullptr || blockMount(static_cast<xi::ZoneId>(dest.zone)))
                {
                    continue;
                }
                if (leavesOut(search, HopKind::Home, bestGil, node))
                {
                    continue;
                }
                offerWarp(search, node, homeLink(index, best->local, bestGil, zone, dest, best->at), bestWalk + kZoneSeconds, cap, tie);
            }
        }
    }

    // S415 R30 (6): not a guide on the other North Gustaberg level from this node (the NG guide stands on the terrace,
    // y 40: a lowland walk to it ends under the cliff).
    if (const auto* here = guideRow(zone); here != nullptr && !guideMissed(zone, PChar->id) &&
        !partylocal::ngStandOffLevel(zone, here->x, here->y, here->z, search.nodes.isTerrace(node)))
    {
        const auto cost = guideCost(rhyme);
        if (gil >= cost)
        {
            const auto* access  = PChar->teleport.survival.access;
            const auto  standAt = guidePos(*here);
            const auto  walk    = walkSeconds(PChar, search.entry[node], standAt);
            for (const auto& dest : kGuides)
            {
                if (dest.zone == zone || dest.menu > 97)
                {
                    continue;
                }
                if (blocksPast(static_cast<xi::ZoneId>(dest.zone), static_cast<xi::ZoneId>(search.goal), what))
                {
                    continue;
                }
                if (skipRoadDeathZone(PChar, dest.zone, search.goal, what))
                {
                    continue;
                }
                if (!holdsBit(access, dest.bit, dest.set))
                {
                    continue;
                }
                if (blockMount(static_cast<xi::ZoneId>(dest.zone)))
                {
                    continue;
                }
                if (leavesOut(search, HopKind::Guide, cost, node))
                {
                    continue;
                }
                offerWarp(search, node, guideLink(dest.menu, cost, zone, dest, standAt), walk + kZoneSeconds, cap, tie);
            }
        }
    }

    const bool mounted = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Mounted);
    const auto& home = PChar->profile.home_point;
    if (!mounted && zoneIndex(home.destination) >= 0 && static_cast<uint16>(home.destination) != zone && !(home.p.x == 0.0f && home.p.z == 0.0f) &&
        !blockMount(home.destination) && !blocksPast(home.destination, static_cast<xi::ZoneId>(search.goal), what) &&
        !skipRoadDeathZone(PChar, static_cast<uint16>(home.destination), search.goal, what))
    {
        xi::Spell pick = xi::Spell::Warp;
        float   best = std::numeric_limits<float>::infinity();
        uint16  wait = 20;
        for (const auto id : { xi::Spell::Warp, xi::Spell::WarpIi })
        {
            auto* spell = spell::GetSpell(id);
            if (spell == nullptr)
            {
                continue;
            }
            const bool level = spell::CanUseSpellWith(id, PChar->GetMJob(), PChar->GetMLevel()) ||
                               spell::CanUseSpellWith(id, PChar->GetSJob(), PChar->GetSLevel());
            if (!level || !PChar->CanUseSpell(spell) || PChar->health.mp < static_cast<int32>(spell->getMPCost()))
            {
                continue;
            }
            const auto  ms   = std::chrono::duration_cast<std::chrono::milliseconds>(spell->getCastTime()).count();
            const float cast = static_cast<float>(ms) / 1000.0f;
            if (cast >= best)
            {
                continue;
            }
            best = cast;
            pick = id;
            wait = static_cast<uint16>(std::ceil(cast + kWarpEffect + 12.0f));
        }
        if (best < std::numeric_limits<float>::infinity())
        {
            WarpLink link;
            link.kind    = HopKind::Spell;
            link.spell   = static_cast<uint16>(pick);
            link.waitSec = wait;
            link.from    = static_cast<xi::ZoneId>(zone);
            link.to      = home.destination;
            link.stand   = search.entry[node];
            link.land    = home.p;
            offerWarp(search, node, std::move(link), best + kWarpEffect + kZoneSeconds, cap, tie);
        }
    }
}

// What a ride costs the bot before it will board. Passes are earned, never bought.
enum class RideNeed : uint8
{
    None = 0,
    Pass,    // AIRSHIP_PASS
    Kazham,  // AIRSHIP_PASS_FOR_KAZHAM
    Ferry,   // FERRY_TICKET, 100 gil
    Silver,  // SILVER_SEA_FERRY_TICKET, 100 gil
    OpenSea, // boarding permit and a ferry ticket
};

// One precomputed boarding. The clock is earth seconds since the Vana'diel epoch, the same clock ShipHandler uses.
struct RideDef
{
    uint16      from{};
    uint16      to{};
    uint16      voyage{};
    uint16      voyageAlt{}; // pirate ship. It still docks at `to`.
    uint16      boardEvent{};
    uint16      arriveEvent{};
    uint16      ticketEvent{};
    uint32      ticketOption{};
    uint32      gil{};
    RideNeed    need{RideNeed::None};
    uint32      every{};
    uint32      offset{};
    uint32      dockStart{}; // seconds into the cycle when the ship is alongside
    uint32      departAt{};  // seconds into the cycle when TransportDepart runs
    uint32      voyageSec{};
    bool        stepIn{}; // Selbina: the sale starts outside the dock line; the bot walks across before it finishes
    float       sx{}, sy{}, sz{}; // where to stand to buy, outside a shared berth
    float       dx{}, dy{}, dz{}; // inside the boarding boundary
    float       lx{}, ly{}, lz{}; // estimate of the landing, for the walk after
    const char* npc{};
    const char* name{};
};

// A door or aureole. `npc` empty means the zone starts the cutscene when the bot stands at the point.
struct ExitDef
{
    uint16      from{};
    uint16      to{};
    uint16      event{};
    uint32      option{1};
    float       x{}, y{}, z{};
    float       lx{}, ly{}, lz{};
    const char* npc{};
    const char* name{};
};

// Schedules are the transport blocks in each dock's zone.yaml. Voyage seconds are
// (disembark + every - depart) mod every, the span Voyage::aboard uses.
const RideDef kRides[] = {
    // Selbina -> Mhaura. Lucia sells only from outside the dock line, and only grants the ticket once inside it.
    { 248, 249, 221, 228, 200, 512, 221, 0, 100, RideNeed::Ferry, 1152, 920, 41, 234, 943, true, 30.552f, -2.558f, -28.2f, 9.294f, 0.0f, -69.775f, 14.960f, -3.430f, 18.423f, "Lucia", "selbina ferry" },
    // Mhaura -> Selbina. The berth is shared with the Al Zahbi boat; the script sends hour % 8 == 0 to Selbina.
    { 249, 248, 220, 227, 200, 255, 221, 333, 100, RideNeed::Ferry, 1152, 920, 41, 234, 944, false, 45.441f, -7.999f, 39.381f, -0.516f, 0.026f, -8.409f, 32.500f, -2.500f, -45.500f, "Felisa", "mhaura ferry" },
    // Mhaura -> Whitegate. Same berth, hour % 8 == 4, and the boarding permit.
    { 249, 50, 46, 0, 200, 1028, 221, 333, 100, RideNeed::OpenSea, 1152, 344, 41, 234, 944, false, 45.441f, -7.999f, 39.381f, -0.516f, 0.026f, -8.409f, -20.726f, 3.389f, -154.231f, "Felisa", "mhaura ship" },
    // Whitegate -> Mhaura. The zone checks the ferry ticket only, not the boarding permit.
    { 50, 249, 47, 0, 200, 1028, 221, 333, 100, RideNeed::Ferry, 1152, 344, 42, 234, 944, false, -5.195f, 0.0f, -98.966f, -20.726f, 3.389f, -154.231f, 14.960f, -3.430f, 18.423f, "Tazhaal", "whitegate ferry" },
    // Whitegate -> Nashmau.
    { 50, 53, 58, 0, 203, 1028, 223, 333, 100, RideNeed::Silver, 1152, 680, 42, 474, 703, false, 5.195f, 0.0f, 98.966f, 20.726f, 3.389f, 154.231f, 11.0f, 2.0f, -102.0f, "Atiza", "silver sea ferry" },
    // Nashmau -> Whitegate.
    { 53, 50, 59, 0, 200, 1028, 221, 333, 100, RideNeed::Silver, 1152, 680, 40, 474, 704, false, 5.148f, 0.0f, -59.025f, 3.273f, 3.389f, -114.213f, 20.726f, 3.389f, 154.231f, "Abihaal", "nashmau ferry" },
    // Airships. The pass is the quest reward. Without it the edge is not offered.
    { 232, 246, 223, 0, 700, 100, 0, 0, 0, RideNeed::Pass, 864, 434, 23, 178, 264, false, 20.0f, -2.0f, 44.0f, 20.0f, -2.0f, 44.0f, -87.0f, 12.0f, 116.0f, "", "san d'oria airship" },
    { 246, 232, 223, 0, 10010, 100, 0, 0, 0, RideNeed::Pass, 864, 2, 26, 180, 260, false, -68.0f, 10.45f, 117.0f, -68.0f, 10.45f, 117.0f, -1.0f, 0.0f, 44.0f, "", "jeuno airship" },
    { 236, 246, 224, 0, 71, 100, 0, 0, 0, RideNeed::Pass, 864, 2, 29, 176, 265, false, -36.458f, 6.365f, -77.322f, -36.458f, 6.365f, -77.322f, -50.0f, 12.0f, -116.0f, "", "bastok airship" },
    { 246, 236, 224, 0, 10012, 100, 0, 0, 0, RideNeed::Pass, 864, 434, 26, 180, 266, false, -70.0f, 10.45f, -117.0f, -70.0f, 10.45f, -117.0f, -36.458f, 6.365f, -77.322f, "", "jeuno airship" },
    { 240, 246, 225, 0, 10002, 100, 0, 0, 0, RideNeed::Pass, 864, 650, 40, 183, 259, false, 242.281f, -3.522f, 61.994f, 242.281f, -3.522f, 61.994f, 16.0f, 12.0f, -117.0f, "", "windurst airship" },
    { 246, 240, 225, 0, 10011, 100, 0, 0, 0, RideNeed::Pass, 864, 218, 26, 180, 277, false, -6.0f, 10.45f, -117.0f, -6.0f, 10.45f, -117.0f, 242.281f, -3.522f, 61.994f, "", "jeuno airship" },
    { 250, 246, 226, 0, 10000, 10, 0, 0, 0, RideNeed::Kazham, 864, 218, 40, 175, 285, false, -4.0f, -3.497f, 32.125f, -4.0f, -3.497f, 32.125f, -24.0f, 12.0f, 116.0f, "", "kazham airship" },
    { 246, 250, 226, 0, 10013, 10, 0, 0, 0, RideNeed::Kazham, 864, 650, 45, 166, 290, false, -4.0f, 10.45f, 117.0f, -4.0f, 10.45f, 117.0f, -4.0f, -3.0f, 14.0f, "", "jeuno airship" },
};

// The real way out of a dungeon whose zone lines never leave it.
const ExitDef kExits[] = {
    { 158, 184, 2, 1, 320.0f, 13.511f, 20.0f, 524.0f, 16.0f, 20.0f, "_4e1", "delkfutt door" },
    { 157, 184, 0, 1, -33.0f, -49.5f, 86.0f, 412.0f, -32.0f, 80.0f, "", "delkfutt porter" },
    { 19, 108, 14, 1, -0.074f, -119.249f, -359.984f, 139.974f, 19.103f, 219.989f, "Radiant_Aureole", "spire exit" },
    { 17, 102, 14, 1, 0.044f, -119.249f, 360.028f, 340.082f, 19.103f, -59.979f, "Radiant_Aureole", "spire exit" },
    { 21, 117, 14, 1, 0.062f, -119.249f, -359.975f, 179.92f, 35.15f, 260.137f, "Radiant_Aureole", "spire exit" },
    { 23, 9, 15, 1, -0.074f, -119.249f, -359.957f, -379.947f, 48.045f, 334.059f, "Radiant_Aureole", "spire exit" },
    // Heaven's Tower has no zone line. Area 1 plays event 41 and setPos into Windurst Walls.
    { 242, 239, 41, 0, 0.0f, 0.0f, -34.0f, 0.0f, -17.0f, 135.0f, "", "heavens tower" },
};

// Aht Urhgan. The Mhaura ship is the bridge, and it asks for a boarding permit.
constexpr uint16 kToau[] = { 48, 50, 51, 52, 53, 54, 57, 58, 59, 61, 62, 64, 65, 67, 68, 72, 78, 79 };

auto listed(const uint16 zone, const uint16* rows, const std::size_t n) -> bool
{
    for (std::size_t i = 0; i < n; ++i)
    {
        if (rows[i] == zone)
        {
            return true;
        }
    }
    return false;
}

auto elshimoZone(const uint16 zone) -> bool
{
    return kazhamride::elshimo(zone); // one list with the sea guard (bot_kazham_ride.h)
}

auto toauZone(const uint16 zone) -> bool
{
    return listed(zone, kToau, std::size(kToau));
}

auto holdsPass(const CCharEntity* PChar, const RideNeed need) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    switch (need)
    {
        case RideNeed::None:
            return true;
        case RideNeed::Pass:
            return charutils::hasKeyItem(PChar, xi::KeyItem::AirshipPass);
        case RideNeed::Kazham:
            return charutils::hasKeyItem(PChar, xi::KeyItem::AirshipPassForKazham);
        case RideNeed::Ferry:
            return true;
        case RideNeed::Silver:
            return true;
        case RideNeed::OpenSea:
            return charutils::hasKeyItem(PChar, xi::KeyItem::BoardingPermit);
    }
    return false;
}

auto ticketKey(const RideNeed need) -> xi::KeyItem
{
    if (need == RideNeed::Silver)
    {
        return xi::KeyItem::SilverSeaFerryTicket;
    }
    return xi::KeyItem::FerryTicket;
}

auto hasTicket(const CCharEntity* PChar, const RideDef& ride) -> bool
{
    if (ride.gil == 0 || PChar == nullptr)
    {
        return true;
    }
    return charutils::hasKeyItem(PChar, ticketKey(ride.need));
}

// Seconds until TransportDepart, measured from `at`. Matches ShipHandler's (at - offset) % every.
auto untilDepart(const RideDef& ride, const uint32 at) -> uint32
{
    if (ride.every == 0)
    {
        return 0;
    }
    const auto into = (at - ride.offset) % ride.every;
    if (into < ride.departAt)
    {
        return ride.departAt - into;
    }
    return ride.every - into + ride.departAt;
}

auto inBoardWindow(const RideDef& ride) -> bool
{
    if (ride.every == 0)
    {
        return true;
    }
    const auto now  = earth_time::vanadiel_timestamp();
    const auto into = (now - ride.offset) % ride.every;
    return into >= ride.dockStart && into < ride.departAt;
}

// KAZHAM_RIDE: the same clock, with a few seconds past the departure.
auto onDeckNow(const RideDef& ride) -> bool
{
    if (ride.every == 0)
    {
        return true;
    }
    return kazhamride::deckTime((earth_time::vanadiel_timestamp() - ride.offset) % ride.every, ride.dockStart, ride.departAt);
}

// Dock cuboid from the zone script. TransportDepart boards whoever is inside it.
// Y is the slab a player stands in. The ship model sits on the ceiling, outside the box.
struct DockBox
{
    uint32 boundary{};
    float  x0{};
    float  y0{};
    float  z0{};
    float  x1{};
    float  y1{};
    float  z1{};
    float  rot{};
};

auto dockBox(const RideDef& ride) -> std::optional<DockBox>
{
    const auto box = [](const uint32 id, const float x0, const float y0, const float z0, const float x1, const float y1, const float z1, const float rot = 0.f) -> DockBox
    {
        return DockBox{ id, x0, y0, z0, x1, y1, z1, rot };
    };
    switch (ride.from)
    {
        case 248:
            return box(485, -2.9f, -6.6f, -77.7f, 19.6f, 0.1f, -59.5f);
        case 249:
            return box(493, -12.7f, -6.6f, -16.4f, 9.8f, 0.1f, 1.8f);
        case 50:
            return ride.to == 249 ? box(569, -32.9f, -3.2f, -162.2f, -10.4f, 3.5f, -144.0f)
                                  : box(570, 10.4f, -3.2f, 144.0f, 32.9f, 3.5f, 162.2f);
        case 53:
            return box(571, -8.9f, -3.2f, -122.2f, 13.6f, 3.5f, -104.0f);
        case 232:
            return box(369, 3.9f, -5.3f, 40.1f, 36.1f, 0.5f, 68.2f);
        case 236:
            return box(315, -40.3f, 3.1f, -93.4f, -12.3f, 8.9f, -61.2f);
        case 240:
            return box(416, 235.43f, -6.8f, 53.05f, 263.51f, -1.0f, 85.3f, -2.3562f);
        case 250:
            return box(512, -7.9f, -6.8f, 16.0f, 20.2f, -1.0f, 48.3f);
        case 246:
            if (ride.to == 232)
            {
                return box(474, -84.1f, 7.1f, 113.1f, -51.9f, 12.9f, 141.2f);
            }
            if (ride.to == 236)
            {
                return box(475, -86.1f, 7.1f, -141.2f, -53.9f, 12.9f, -113.1f);
            }
            if (ride.to == 240)
            {
                return box(476, -22.1f, 7.1f, -141.2f, 10.1f, 12.9f, -113.1f);
            }
            return box(477, -20.1f, 7.1f, 113.1f, 12.1f, 12.9f, 141.2f);
        default:
            return std::nullopt;
    }
}

// Same test as CCuboidTriggerArea::isPointInside, including the Windurst berth rotation.
auto pointInDock(const DockBox& box, float x, float y, float z) -> bool
{
    if (box.rot != 0.f)
    {
        const float xc = (box.x0 + box.x1) * 0.5f;
        const float zc = (box.z0 + box.z1) * 0.5f;
        const float dx = x - xc;
        const float dz = z - zc;
        const float c  = std::cos(box.rot);
        const float s  = std::sin(box.rot);
        x              = xc + dx * c + dz * s;
        z              = zc + dz * c - dx * s;
    }
    return box.x0 <= x && box.y0 <= y && box.z0 <= z && box.x1 >= x && box.y1 >= y && box.z1 >= z;
}

// True when the walked point is inside the berth. Y is not written: the stand is the dock
// floor just under the cuboid lid, and a forced height sinks the bot into the pier.
// The flag is not set here. onTriggerAreaEnter alone skips Lua, and CheckTriggerAreas then
// runs the leave. Clearing ZoningIn lets that tick enter and fire Lua.
auto claimDock(CCharEntity* PChar, const DockBox& box) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (PChar->GetLocalVar("ZoningIn") > 0)
    {
        PChar->SetLocalVar("ZoningIn", 0);
    }
    return pointInDock(box, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z);
}

auto onAnyVoyage(const uint16 zone) -> bool
{
    for (const auto& ride : kRides)
    {
        if (zone == ride.voyage || (ride.voyageAlt != 0 && zone == ride.voyageAlt))
        {
            return true;
        }
    }
    return false;
}

// How long a bot with no ride hop may stand on a deck before the old fallback runs.
// Three crossings of whichever ship uses this zone.
auto deckWaitLimit(const uint16 zone) -> std::chrono::seconds
{
    uint32 sec = 0;
    for (const auto& ride : kRides)
    {
        if (zone == ride.voyage || (ride.voyageAlt != 0 && zone == ride.voyageAlt))
        {
            sec = std::max(sec, ride.voyageSec);
        }
    }
    if (sec == 0)
    {
        sec = 960;
    }
    return std::chrono::seconds(static_cast<std::chrono::seconds::rep>(sec * 3));
}

auto chainHasService(const Search& search, const uint16 node) -> bool
{
    return forEachLink(search, node, [](const WarpLink& link) {
        return link.kind == HopKind::Ride || link.kind == HopKind::Exit;
    });
}

auto placed(const float x, const float y, const float z) -> position_t
{
    position_t at{};
    at.x = x;
    at.y = y;
    at.z = z;
    return at;
}

// Inside the boarding box. KAZHAM_RIDE: the row's own point for the Kazham ship is the middle of the ship, off the navmesh.
auto boardPoint(const RideDef& ride, const CCharEntity* PChar) -> position_t
{
    if (ride.need == RideNeed::Kazham && kazhamBerths(PChar))
    {
        const auto deck = kazhamride::berthOf(ride.from).board;
        return placed(deck.x, deck.y, deck.z);
    }
    return placed(ride.dx, ride.dy, ride.dz);
}

// An earlier hop in this chain already boarded on a held ticket of this kind. The next one has to buy its own.
auto chainSpentTicket(const Search& search, const uint16 node, const RideNeed need) -> bool
{
    const auto key = ticketKey(need);
    return forEachLink(search, node, [&](const WarpLink& link) {
        if (link.kind != HopKind::Ride || link.gil != 0)
        {
            return false;
        }
        const auto index = link.index;
        return index < std::size(kRides) && kRides[index].gil > 0 && ticketKey(kRides[index].need) == key;
    });
}

// A ship or an exit stays on the layer it left, so the rest of the route can still walk.
void offerSame(Search& search, const uint16 fromNode, WarpLink link, const float seconds, const float cap, const float tie)
{
    const auto dest = zoneIndex(link.to);
    if (dest < 0 || fromNode >= search.width)
    {
        return;
    }
    const auto v = search.nodes.nodeOf(static_cast<uint16>(dest), nodeLayer1(search, fromNode), link.land.y, search.nodes.tier(fromNode));
    if (v >= search.width)
    {
        return;
    }
    const auto  idx  = static_cast<int32>(search.links.size());
    const auto  land = link.land;
    const auto  gil  = search.gil[fromNode] + link.gil;
    noteEdgeOffer(search, link.kind);
    search.links.push_back(std::move(link));
    const float next = search.dist[fromNode] + seconds;
    relaxNode(search, v, next, gil, -2 - idx, fromNode, land, cap, tie);
}

void considerRides(Search& search, CCharEntity* PChar, const uint16 node, const bool rental, const float cap, const float tie, const std::vector<uint16>& missed, const std::vector<uint16>& missedRides, const std::string_view what)
{
    if (PChar == nullptr || node >= search.width)
    {
        return;
    }
    const auto zone = nodeZone(search, node);
    if (zone >= MAX_ZONEID)
    {
        return;
    }
    const auto here = search.entry[node];
    const auto gil  = gilOf(PChar);
    const auto blockMount = [&](const uint16 dest) {
        return rental && !zoneMountOk(static_cast<xi::ZoneId>(dest));
    };

    for (uint16 i = 0; i < std::size(kExits); ++i)
    {
        const auto& ex = kExits[i];
        if (ex.from != zone || blockMount(ex.to) || std::ranges::find(missed, i) != missed.end())
        {
            continue;
        }
        if (blocksPast(static_cast<xi::ZoneId>(ex.to), static_cast<xi::ZoneId>(search.goal), what))
        {
            continue;
        }
        if (skipRoadDeathZone(PChar, ex.to, search.goal, what))
        {
            continue;
        }
        const auto stand = placed(ex.x, ex.y, ex.z);
        const auto walk  = walkSeconds(PChar, here, stand);
        WarpLink   link;
        link.kind  = HopKind::Exit;
        link.index = static_cast<uint8>(i);
        link.option = ex.option;
        link.from  = static_cast<xi::ZoneId>(ex.from);
        link.to    = static_cast<xi::ZoneId>(ex.to);
        link.stand = stand;
        link.land  = placed(ex.lx, ex.ly, ex.lz);
        offerSame(search, node, std::move(link), walk + kZoneSeconds, cap, tie);
    }

    // OUTPOST_AFTER_HOME: Home Point then the outpost already used both paid hops. No ferry after them.
    // Exits above stay: a dungeon exit is not that third hop. The switch off does not reach this return.
    if (thirdPaidHop(search, node))
    {
        return;
    }

    for (uint16 i = 0; i < std::size(kRides); ++i)
    {
        const auto& ride = kRides[i];
        if (ride.from != zone || blockMount(ride.to) || !holdsPass(PChar, ride.need) || std::ranges::find(missedRides, i) != missedRides.end())
        {
            continue;
        }
        if (blocksPast(static_cast<xi::ZoneId>(ride.to), static_cast<xi::ZoneId>(search.goal), what))
        {
            continue;
        }
        // Standing at a dock is no progress to a short party (5 min), so a free road for one has no ship.
        if (search.second && search.fund.clocked)
        {
            continue;
        }
        // A ticket spent by an earlier hop in this chain is not still in the inventory.
        const bool held  = hasTicket(PChar, ride);
        const bool owned = held && (ride.gil == 0 || !chainSpentTicket(search, node, ride.need));
        if (!owned && gil < search.gil[node] + ride.gil + search.fund.reserve)
        {
            continue;
        }
        const auto stand  = boardPoint(ride, PChar);
        const auto walk   = walkSeconds(PChar, here, stand);
        const auto ahead  = std::max(0.0f, search.dist[node] + walk);
        const auto arrive = earth_time::vanadiel_timestamp() + static_cast<uint32>(ahead);
        const auto wait   = static_cast<float>(untilDepart(ride, arrive) + ride.voyageSec);
        const auto edge   = walk + wait + kZoneSeconds;
        if (skipRoadDeathZone(PChar, ride.to, search.goal, what))
        {
            continue;
        }
        if (!owned && leavesOut(search, HopKind::Ride, ride.gil, node))
        {
            continue;
        }
        // A wait past the hop cap used to drop the boat, and the trip then took the instant hop.
        const auto before = search.links.size();
        WarpLink link;
        link.kind   = HopKind::Ride;
        link.index  = static_cast<uint8>(i);
        link.gil    = owned ? 0u : ride.gil;
        link.option = ride.ticketOption;
        link.from   = static_cast<xi::ZoneId>(ride.from);
        link.to     = static_cast<xi::ZoneId>(ride.to);
        link.stand  = stand;
        link.land   = placed(ride.lx, ride.ly, ride.lz);
        offerSame(search, node, std::move(link), edge, cap, tie);
        if (ride.to == search.goal && search.links.size() == before + 1)
        {
            const float real = search.dist[node] + edge;
            if (!search.rideToGoal || real < search.rideReal)
            {
                search.rideToGoal = true;
                search.rideNode   = node;
                search.rideVia    = -2 - static_cast<int32>(before);
                search.rideReal   = real;
            }
        }
    }
}

// A real player, not another bot. Dead and vanished characters are not standing on the crystal.
auto crowded(CCharEntity* PChar, const position_t& at) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return true;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (near || other == nullptr || other == PChar || isPoolChar(other->id) || other->isDead() || other->status != xi::Status::Normal)
        {
            return;
        }
        if (distance(other->loc.p, at) <= kCrowd)
        {
            near = true;
        }
    });
    return near;
}

void sendTouchTalk(Bot& bot, PacketSystem& packets, const CBaseEntity* PNpc)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = PNpc->id;
    action->ActIndex = PNpc->targid;
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Talk;
    send(bot, packets, *packet);
}

// Option 0. scripts/globals/homepoint.lua selection.SET_HOMEPOINT is 1 and TELEPORT is 2.
// onEventFinish ignores every other choice, so the death homepoint is left alone and goToHP does not run.
void declineTouchMenu(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar->currentEvent == nullptr || !PChar->isInEvent())
    {
        return;
    }
    const auto* target = PChar->currentEvent->targetEntity;
    auto        packet = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto*       end    = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo      = target != nullptr ? target->id : PChar->id;
    end->ActIndex      = target != nullptr ? target->targid : PChar->targid;
    end->EndPara       = 0;
    end->Mode          = static_cast<uint16_t>(GP_CLI_COMMAND_EVENTEND_MODE::End);
    end->EventNum      = static_cast<uint16_t>(PChar->getZone());
    end->EventPara     = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

void clearCrystalSkips(const uint32 charId)
{
    for (auto it = gCrystalMissBy.begin(); it != gCrystalMissBy.end();)
    {
        it->second.erase(charId);
        if (it->second.empty())
        {
            it = gCrystalMissBy.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void clearCrystalSkip(const uint32 charId, const uint16 index)
{
    const auto it = gCrystalMissBy.find(index);
    if (it == gCrystalMissBy.end())
    {
        return;
    }
    it->second.erase(charId);
    if (it->second.empty())
    {
        gCrystalMissBy.erase(it);
    }
}

// A skip from another zone, or one older than about 10 minutes, is gone.
auto crystalSkipped(CCharEntity* PChar, const uint16 index) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto it = gCrystalMissBy.find(index);
    if (it == gCrystalMissBy.end())
    {
        return false;
    }
    const auto row = it->second.find(PChar->id);
    if (row == it->second.end())
    {
        return false;
    }
    const auto now  = timer::now();
    const auto zone = PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->getZone()) : row->second.zone;
    if (now - row->second.at >= kCrystalSkipFor || row->second.zone != zone)
    {
        it->second.erase(row);
        if (it->second.empty())
        {
            gCrystalMissBy.erase(it);
        }
        return false;
    }
    return true;
}

void noteCrystalZone(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    const auto it   = gCrystalZone.find(PChar->id);
    if (it == gCrystalZone.end())
    {
        gCrystalZone.emplace(PChar->id, zone);
        return;
    }
    if (it->second == zone)
    {
        return;
    }
    clearCrystalSkips(PChar->id);
    it->second = zone;
}

void noteTouch(CCharEntity* PChar, Touch& touch, const bool registered)
{
    if (touch.noted)
    {
        return;
    }
    touch.noted = true;
    if (registered)
    {
        if (touch.guide)
        {
            ShowInfoFmt("bots: {} registers survival guide in {}", PChar->getName(), zoneLabel(PChar->getZone()));
        }
        else
        {
            clearCrystalSkip(PChar->id, touch.index);
            ShowInfoFmt("bots: {} registers home point {} in {}", PChar->getName(), touch.index, zoneLabel(PChar->getZone()));
        }
    }
    if (!sameHome(touch.home, PChar->profile.home_point))
    {
        ShowInfoFmt("bots: {} home point changed", PChar->getName());
    }
    if (!touch.wasZoning && PChar->requestedZoneChange)
    {
        ShowInfoFmt("bots: {} warped from the home point", PChar->getName());
    }
}

auto touchBits(const CCharEntity* PChar, const Touch& touch) -> const uint32*
{
    return touch.guide ? PChar->teleport.survival.access : PChar->teleport.homepoint.access;
}

// The bot holds the bit of at least one home point in this zone.
auto holdsZoneCrystal(const CCharEntity* PChar, const uint16 zone) -> bool
{
    for (const auto& row : kCrystals)
    {
        if (row.zone == zone && row.index < 122 &&
            holdsBit(PChar->teleport.homepoint.access, static_cast<uint8>(row.index % 32), static_cast<uint8>(row.index / 32)))
        {
            return true;
        }
    }
    return false;
}

// Once per hop. A Home Point inside the cap wins over a guide, so a city walk spends its one detour on the crystal.
// The guide is chosen when no unregistered crystal fits. The extra time is a straight line, same as the hop estimate.
void chooseTouch(Walk& walk, CCharEntity* PChar, const Edge& hop)
{
    walk.touch.phase = TouchPhase::Done;
    if (PChar->loc.zone == nullptr)
    {
        return;
    }
    const auto  zone = static_cast<uint16>(PChar->getZone());
    const float cap  = static_cast<float>(moveDetourMinutes()) * 60.0f;
    const auto* PGuide = guideRow(zone);

    struct Best
    {
        bool   ok{};
        float  extra{};
        uint32 id{};
        uint16 targid{};
        uint8  index{};
        uint8  bit{};
        uint8  set{};
    };
    Best crystal;
    Best guide;

    PChar->loc.zone->ForEachNpc([&](CNpcEntity* PNpc) {
        if (PNpc == nullptr || PNpc->status != xi::Status::Normal || PNpc->contentDisabled() || PNpc->PAI == nullptr || !PNpc->PAI->IsSpawned())
        {
            return;
        }
        const auto& name = PNpc->getName();
        const auto  local = homeNumber(name);
        const bool  isGuide = name == "Survival_Guide";
        if (local < 0 && !isGuide)
        {
            return;
        }
        uint8 index = 0;
        uint8 bit   = 0;
        uint8 set   = 0;
        if (local >= 0)
        {
            const auto found = crystalIndex(zone, local);
            if (found < 0)
            {
                return;
            }
            index = static_cast<uint8>(found);
            bit   = static_cast<uint8>(index % 32);
            set   = static_cast<uint8>(index / 32);
            if (gCrystalMiss.contains(index))
            {
                return;
            }
            // This bot already gave the crystal up. The next hop must not walk it again.
            if (crystalSkipped(PChar, index))
            {
                return;
            }
            if (holdsBit(PChar->teleport.homepoint.access, bit, set))
            {
                return;
            }
        }
        else
        {
            if (PGuide == nullptr || guideMissed(zone, PChar->id) || holdsBit(PChar->teleport.survival.access, PGuide->bit, PGuide->set))
            {
                return;
            }
            bit = PGuide->bit;
            set = PGuide->set;
        }
        if (crowded(PChar, PNpc->loc.p))
        {
            return;
        }
        const float extra = walkSeconds(PChar, PChar->loc.p, PNpc->loc.p) + walkSeconds(PChar, PNpc->loc.p, hop.origin) -
                            walkSeconds(PChar, PChar->loc.p, hop.origin);
        if (extra > cap)
        {
            return;
        }
        // Southern San d'Oria's West Ronfaure line is a floor below Home Point 1. The straight
        // line still fits the detour cap, and the walk back up the ramp is the stuck log.
        if (local >= 0 && std::fabs(PNpc->loc.p.y - hop.origin.y) > 4.0f)
        {
            const bool nearerLine  = distance(PChar->loc.p, hop.origin, true) <= distance(PChar->loc.p, PNpc->loc.p, true);
            const bool onLineFloor = std::fabs(PChar->loc.p.y - hop.origin.y) + 1.0f < std::fabs(PChar->loc.p.y - PNpc->loc.p.y);
            if (nearerLine || onLineFloor)
            {
                return;
            }
        }
        // Two other bots are already walking this crystal. Standing nearby is not that.
        if (local >= 0)
        {
            int atCrystal = 0;
            for (const auto& [id, other] : gWalks)
            {
                if (id == PChar->id || other.touch.guide || other.touch.index != index)
                {
                    continue;
                }
                if (other.touch.phase != TouchPhase::Going && other.touch.phase != TouchPhase::Waiting)
                {
                    continue;
                }
                // A logout, a handoff, or a death leaves the phase set. Only a live bot in this zone counts.
                auto* who = zoneutils::GetChar(id);
                if (who == nullptr || who->PAI == nullptr || who->isDead() || who->loc.zone == nullptr || who->getZone() != PChar->getZone() ||
                    who->status != xi::Status::Normal)
                {
                    continue;
                }
                ++atCrystal;
                if (atCrystal >= 2)
                {
                    break;
                }
            }
            if (atCrystal >= 2)
            {
                return;
            }
        }
        auto& best = local >= 0 ? crystal : guide;
        if (best.ok && extra >= best.extra)
        {
            return;
        }
        best.ok      = true;
        best.extra   = extra;
        best.id      = PNpc->id;
        best.targid  = PNpc->targid;
        best.index   = index;
        best.bit     = bit;
        best.set     = set;
    });

    // GUIDE_MISS_SHARED: a bot that already holds a home point of this zone can warp here, so a second crystal of
    // the same zone adds nothing new. The guide is the touch then. Still one touch per hop.
    const bool  guideFirst = crystal.ok && guide.ok && guideMissSharedOn() && holdsZoneCrystal(PChar, zone);
    const Best* picked     = guideFirst ? &guide : (crystal.ok ? &crystal : (guide.ok ? &guide : nullptr));
    if (picked == nullptr)
    {
        return;
    }
    walk.touch.phase  = TouchPhase::Going;
    walk.touch.guide  = picked == &guide;
    walk.touch.npcId  = picked->id;
    walk.touch.targid = picked->targid;
    walk.touch.index  = picked->index;
    walk.touch.bit    = picked->bit;
    walk.touch.set    = picked->set;
}

// A home point the walk could not reach. Remembered by index, same as a missed guide, so the next hop skips it.
void missCrystal(CCharEntity* PChar, const uint16 index)
{
    if (PChar == nullptr)
    {
        return;
    }
    // One bot standing still in a login rush is not an unreachable crystal: skip it for everyone
    // only after three different bots gave up. This bot does not walk it again either way.
    // A skip older than about 10 minutes does not count. Changing zones drops that bot's rows.
    const auto now  = timer::now();
    const auto zone = PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->getZone()) : static_cast<uint16>(0);
    auto&      by   = gCrystalMissBy[index];
    std::erase_if(by, [&](const auto& row) { return now - row.second.at >= kCrystalSkipFor; });
    if (const auto have = by.find(PChar->id); have != by.end() && have->second.zone == zone && now - have->second.at < kCrystalSkipFor)
    {
        return;
    }
    by[PChar->id] = CrystalSkip{ now, zone };
    ShowInfoFmt("bots: {} gives up home point {} in {} (stuck)", PChar->getName(), index, zoneLabel(PChar->getZone()));
    if (by.size() < 3 || !gCrystalMiss.insert(index).second)
    {
        return;
    }
    ShowInfoFmt("bots: {} skips home point {} in {}", PChar->getName(), index, zoneLabel(PChar->getZone()));
}

// A guide the mesh cannot put inside talk range. Remembered per zone so the next hop does not try it again.
void missGuide(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    // GUIDE_MISS_SHARED: counted per bot, like a home point miss. This bot skips the guide for 10 minutes; everyone
    // does only once three different bots missed it inside 10 minutes, and that closing ends after 10 minutes.
    if (guideMissSharedOn())
    {
        const auto nowMs = tickMs(timer::now());
        const auto took  = gGuideMisses.note(zone, PChar->id, nowMs);
        if (took == travelplan::GuideMiss::Known)
        {
            return;
        }
        ShowInfoFmt("bots: {} gives up survival guide in {} ({} of {} bots in 10 min)", PChar->getName(), zoneLabel(PChar->getZone()),
                    gGuideMisses.fresh(zone, nowMs), travelplan::kGuideMissBots);
        if (took == travelplan::GuideMiss::Closed)
        {
            ShowInfoFmt("bots: {} skips survival guide in {} (every bot, for 10 min)", PChar->getName(), zoneLabel(PChar->getZone()));
        }
        return;
    }
    if (!gGuideMiss.insert(zone).second)
    {
        return;
    }
    ShowInfoFmt("bots: {} skips survival guide in {}", PChar->getName(), zoneLabel(PChar->getZone()));
}

enum class MeshTake : uint8
{
    Point,
    None,
    Later, // the mesh query waits until next tick; this is not "no point"
};

struct MeshPick
{
    MeshTake   take{ MeshTake::None };
    position_t point{};
};

auto asMeshPick(const MeshSnap& snap) -> MeshPick
{
    if (snap.take == MeshSnapTake::Later)
    {
        return { MeshTake::Later, {} };
    }
    if (snap.take != MeshSnapTake::Point)
    {
        return {};
    }
    return { MeshTake::Point, snap.point };
}

// The nearest navmesh point still inside talk range. None when standing there could not open the guide.
// Later when the query was deferred, so the caller retries instead of marking the guide missed.
// The floor gap is 8. The flat reach is one yalm inside the talk range.
auto guideStand(CZone* zone, const position_t& npc) -> MeshPick
{
    return asMeshPick(snapToMesh(zone, npc, MeshSnapOpt{
        .maxFlat = kCrowd - 1.0f,
        .maxY    = 8.0f,
        .flat    = true,
    }));
}

// True while this tick belongs to the detour. A give-up or a missed menu returns false and the hop continues.
// A survival guide that cannot be reached returns false on that try, so the mission hop is not held.
auto detour(Walk& walk, CCharEntity* PChar, Bot* bot, PacketSystem* packets, const Edge& hop, const timer::time_point tick) -> bool
{
    if (walk.touch.at != walk.at)
    {
        const auto hopAt = walk.at;
        walk.touch       = Touch{};
        walk.touch.at    = hopAt;
    }
    if (walk.touch.phase == TouchPhase::None)
    {
        if (!moveTouchOn() || bot == nullptr || packets == nullptr)
        {
            walk.touch.phase = TouchPhase::Done;
        }
        else
        {
            chooseTouch(walk, PChar, hop);
        }
    }
    if (walk.touch.phase == TouchPhase::Done || bot == nullptr || packets == nullptr)
    {
        return false;
    }

    auto* PNpc = dynamic_cast<CNpcEntity*>(PChar->GetEntity(walk.touch.targid, TYPE_NPC));
    if (PNpc == nullptr || PNpc->id != walk.touch.npcId)
    {
        walk.touch.phase = TouchPhase::Done;
        return false;
    }

    const auto* access = touchBits(PChar, walk.touch);
    if (walk.touch.phase == TouchPhase::Waiting)
    {
        // The menu has to be closed before the home-point check. Option 0 is what closes it.
        if (PChar->isInEvent())
        {
            declineTouchMenu(*bot, *packets, PChar);
            if (PChar->isInEvent())
            {
                if (walk.touch.talked != timer::time_point{} && tick - walk.touch.talked >= kTouchWait)
                {
                    walk.touch.phase = TouchPhase::Done;
                    return false;
                }
                stand(PChar);
                return true;
            }
        }
        // The menu is closed. Log a registration only when this talk set the bit.
        const bool registered = !walk.touch.held && holdsBit(access, walk.touch.bit, walk.touch.set);
        if (registered || walk.touch.menu)
        {
            noteTouch(PChar, walk.touch, registered);
            walk.touch.phase = TouchPhase::Done;
            return false;
        }
        if (walk.touch.talked != timer::time_point{} && tick - walk.touch.talked >= kTouchWait)
        {
            walk.touch.phase = TouchPhase::Done;
            return false;
        }
        stand(PChar);
        return true;
    }

    if (crowded(PChar, PNpc->loc.p))
    {
        walk.touch.phase = TouchPhase::Done;
        return false;
    }
    const bool atGuide = walk.touch.guide && walk.touch.aimed && distance(PChar->loc.p, walk.touch.aim) <= kLineStand;
    if (!atGuide && distance(PChar->loc.p, PNpc->loc.p) > kCrowd)
    {
        const auto label = walk.touch.guide ? std::string_view("a survival guide") : std::string_view("a crystal");
        position_t stand = PNpc->loc.p;
        if (walk.touch.guide)
        {
            if (guideMissed(static_cast<uint16>(PChar->getZone()), PChar->id))
            {
                walk.touch.phase = TouchPhase::Done;
                return false;
            }
            if (!walk.touch.aimed)
            {
                walk.touch.aimed = true;
                const auto mesh  = guideStand(PChar->loc.zone, PNpc->loc.p);
                if (mesh.take == MeshTake::Later)
                {
                    walk.touch.aimed = false;
                    moveToward(PChar, PNpc->loc.p, kCrowd, tick);
                    return true;
                }
                if (mesh.take != MeshTake::Point)
                {
                    missGuide(PChar);
                    walk.touch.phase = TouchPhase::Done;
                    return false;
                }
                walk.touch.aim = mesh.point;
            }
            stand = walk.touch.aim;
        }
        const auto goal = guardWalk(PChar, stand, kLineStand, tick, label);
        if (goal.take == WalkTake::Stop)
        {
            if (walk.touch.guide)
            {
                missGuide(PChar);
            }
            else
            {
                missCrystal(PChar, walk.touch.index);
            }
            walk.touch.phase = TouchPhase::Done;
            return false;
        }
        moveToward(PChar, goal.point, goal.stop, tick);
        return true;
    }
    if (walk.touch.guide && distance(PChar->loc.p, PNpc->loc.p) > kCrowd)
    {
        missGuide(PChar);
        walk.touch.phase = TouchPhase::Done;
        return false;
    }

    const bool had = holdsBit(access, walk.touch.bit, walk.touch.set);
    walk.touch.held      = had;
    walk.touch.home      = PChar->profile.home_point;
    walk.touch.wasZoning = PChar->requestedZoneChange;
    walk.touch.talked    = tick;
    sendTouchTalk(*bot, *packets, PNpc);
    const bool opened = PChar->isInEvent();
    walk.touch.menu   = opened;
    if (opened)
    {
        declineTouchMenu(*bot, *packets, PChar);
    }
    // Still inside the menu: stand. The next think's event hook answers option 0, then this hop notices the bit.
    if (PChar->isInEvent())
    {
        walk.touch.phase = TouchPhase::Waiting;
        stand(PChar);
        return true;
    }
    const bool registered = !had && holdsBit(touchBits(PChar, walk.touch), walk.touch.bit, walk.touch.set);
    if (registered || opened)
    {
        noteTouch(PChar, walk.touch, registered);
        walk.touch.phase = TouchPhase::Done;
        return false;
    }
    walk.touch.phase = TouchPhase::Waiting;
    stand(PChar);
    return true;
}

auto findNamedNpc(CCharEntity* PChar, const std::string& name) -> CNpcEntity*
{
    if (PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    CNpcEntity* found = nullptr;
    PChar->loc.zone->ForEachNpc([&](CNpcEntity* npc) {
        if (found != nullptr || npc == nullptr || npc->status != xi::Status::Normal || npc->contentDisabled() || npc->PAI == nullptr || !npc->PAI->IsSpawned())
        {
            return;
        }
        if (npc->getName() == name)
        {
            found = npc;
        }
    });
    return found;
}

void sendWarpMenu(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 option)
{
    if (PChar->currentEvent == nullptr || !PChar->isInEvent())
    {
        return;
    }
    const auto* target = PChar->currentEvent->targetEntity;
    auto        packet = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto*       end    = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo      = target != nullptr ? target->id : PChar->id;
    end->ActIndex      = target != nullptr ? target->targid : PChar->targid;
    end->EndPara       = option;
    end->Mode          = static_cast<uint16_t>(GP_CLI_COMMAND_EVENTEND_MODE::End);
    end->EventNum      = static_cast<uint16_t>(PChar->getZone());
    end->EventPara     = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

// The hourly gil line: by kind, and by who the trip was for.
void noteHopGil(const CCharEntity* PChar, const sellloot::Hop kind, const uint32 gil)
{
    const auto it = gWalks.find(PChar->id);
    noteTravelGil(kind, gil, it != gWalks.end() ? it->second.partyTrip : PChar->PParty != nullptr);
}

// before is the gil counted before the script, or before payMenuGil. A spell ignores it.
void logWarpPaid(CCharEntity* PChar, const WarpLink& link, const uint32 before)
{
    if (link.kind == HopKind::Home || link.kind == HopKind::Guide)
    {
        const auto now  = gilOf(PChar);
        const auto paid = before >= now ? before - now : 0u;
        noteHopGil(PChar, link.kind == HopKind::Home ? sellloot::Hop::Home : sellloot::Hop::Guide, paid);
        if (link.kind == HopKind::Home)
        {
            // The origin is appended, so the old prefix still matches.
            ShowInfoFmt("bots: {} warps by home point {} to {} for {} gil (from {} home point #{})", PChar->getName(), link.index, zoneLabel(link.to), paid,
                        zoneLabel(link.from), link.local);
        }
        else
        {
            ShowInfoFmt("bots: {} warps by survival guide to {} for {} gil", PChar->getName(), zoneLabel(link.to), paid);
        }
    }
    else if (link.kind == HopKind::Spell)
    {
        ShowInfoFmt("bots: {} casts {}", PChar->getName(), link.spell == static_cast<uint16>(xi::Spell::WarpIi) ? "warp II" : "warp");
    }
}

// The gil is what the script took, not the estimate. A changed death homepoint is the stage 2 failure line.
void noteWarp(CCharEntity* PChar, Walk& walk, const WarpLink& link)
{
    if (walk.warp.noted)
    {
        return;
    }
    const bool zoned = PChar->getZone() == link.to || PChar->status == xi::Status::Disappear || (PChar->requestedZoneChange && !walk.warp.wasZoning);
    const bool spell = link.kind == HopKind::Spell && (PChar->requestedWarp == WarpRequest::Warp || zoned);
    if (!spell && !zoned)
    {
        return;
    }
    walk.warp.noted = true;
    logWarpPaid(PChar, link, walk.warp.gilBefore);
    if (!sameHome(walk.warp.home, PChar->profile.home_point))
    {
        ShowInfoFmt("bots: {} home point changed", PChar->getName());
    }
}

void dropPaidPlan(Walk& walk, const std::string_view why = "plan dropped")
{
    const auto who = walk.routeBot != nullptr ? std::string_view(walk.routeBot->name) : std::string_view("?");
    noteUnboardedRide(walk, who, why);
    walk.hops.clear();
    resetHop(walk, HopClear{ .zeroAt = true, .mesh = true, .search = true, .touch = true, .warp = true, .ride = true });
    walk.started      = {};
    walk.dockApproach = {};
    walk.rideKept     = false;
    walk.replanned    = false;
    walk.hadFailure   = false;
}

auto spotSet(const position_t& at) -> bool
{
    return !(at.x == 0.0f && at.z == 0.0f);
}

auto stallSeconds(const Walk& walk) -> uint32
{
    if (walk.progressAt == timer::time_point{} || walk.routeTick < walk.progressAt)
    {
        return 0;
    }
    return static_cast<uint32>(std::chrono::duration_cast<std::chrono::seconds>(walk.routeTick - walk.progressAt).count());
}

// Net movement that is not pacing: 5 yalms from where this window started, and farther from where the
// window before it started than this one began. A winding road keeps walking on. A bot pacing between two
// points walks back toward the earlier start, so that does not count.
auto walkedOn(const position_t& at, const position_t& from, const position_t& prev, const bool hasPrev) -> bool
{
    if (distance(at, from, true) < 5.0f)
    {
        return false;
    }
    return !hasPrev || distance(at, prev, true) > distance(from, prev, true);
}

// Once a second. A touch detour clears progressOn so the clock starts over.
// Straight-line distance to a zone line falls while the road curves around a hill, so a bot
// who is still walking is not stalled. Standing still for the fallback window is the stall.
// lineStand: target is a zone line's snapped stand. A party walk standing within 5 yalms of it has
// not crossed: that proximity used to reset the clock forever, so the 60s fallback never armed.
// A warp NPC, a dock, or an exit stand keeps "within 5 yalms" as arrived: the wait there is the hop.
// pocket: FARM_WALK_FIX, still on the joined plan's start. A shuffle there does not reset the clock.
auto progressStalled(Walk& walk, CCharEntity* PChar, const position_t& target, const timer::time_point tick, const bool lineStand = false,
                     const bool pocket = false) -> bool
{
    const auto fallback = moveFallbackSeconds();
    if (fallback == 0 || PChar == nullptr)
    {
        return false;
    }
    if (!stallClockHolds(walk.progressOn, walk.progressHop, walk.progressPlan, walk.at, walk.stallLeg))
    {
        walk.progressHop   = walk.at;
        walk.progressPlan  = walk.stallLeg;
        walk.progressOn    = true;
        walk.progressAt    = tick;
        walk.progressCheck = tick;
        walk.progressDist  = distance(PChar->loc.p, target, true);
        walk.progressPos   = PChar->loc.p;
        walk.progressHasPrev = false;
        return false;
    }
    if (tick - walk.progressCheck < std::chrono::seconds(1))
    {
        return false;
    }
    walk.progressCheck = tick;
    const auto dist    = distance(PChar->loc.p, target, true);
    const bool line    = walkStallLine(farmWalkFixOn(), lineStand, walk.tripWhat);
    const bool within  = dist <= 5.0f;
    const bool gained  = walk.progressDist - dist >= 5.0f;
    const bool moving  = walkedOn(PChar->loc.p, walk.progressPos, walk.progressPrev, walk.progressHasPrev);
    // Walking back toward where the last window started is pacing, and it does not reset the clock.
    if (walkStallResets(pocket, line, within, gained, moving))
    {
        walk.progressAt      = tick;
        walk.progressDist    = std::min(walk.progressDist, dist);
        walk.progressPrev    = walk.progressPos;
        walk.progressHasPrev = true;
        walk.progressPos     = PChar->loc.p;
        return false;
    }
    const auto elapsed = static_cast<uint32>(std::chrono::duration_cast<std::chrono::seconds>(tick - walk.progressAt).count());
    return stallDue(true, false, elapsed, fallback);
}

auto destRank(const Walk& walk, const CCharEntity* PChar, const xi::ZoneId dest) -> int
{
    if (PChar == nullptr || dest == PChar->getZone() || dest == xi::ZoneId::Unknown)
    {
        return 0;
    }
    if (blocksPast(dest, walk.goal, walk.tripWhat))
    {
        return 0;
    }
    // LVL18_FIX: a nearer warp must not land in a cooled road-hunt zone.
    if (skipRoadDeathZone(PChar, static_cast<uint16>(dest), static_cast<uint16>(walk.goal), walk.tripWhat))
    {
        return 0;
    }
    if (dest == walk.goal)
    {
        return 100000;
    }
    int best = 0;
    for (std::size_t i = walk.at; i < walk.hops.size(); ++i)
    {
        const auto& hop = walk.hops[i];
        auto        to  = xi::ZoneId::Unknown;
        if (hop.kind == HopKind::Line && hop.line < gEdges.size())
        {
            to = gEdges[hop.line].to;
        }
        else if (hop.kind != HopKind::Line)
        {
            to = hop.warp.to;
        }
        if (to == dest)
        {
            best = std::max(best, static_cast<int>(i) + 2);
        }
    }
    // Standing in a [S] zone with no present-day line: any registered warp into the present is a way out.
    if (best == 0 && pastZone(PChar->getZone()) && !pastZone(walk.goal) && !pastZone(dest))
    {
        return 1;
    }
    return best;
}

// A registered Home Point or Survival Guide in this zone whose landing is the goal, a later hop, or a way out of [S].
auto nearerWarp(Walk& walk, CCharEntity* PChar) -> std::optional<WarpLink>
{
    if (!moveWarpsOn() || PChar == nullptr || walk.tripWhat == kazhamride::kLabel)
    {
        return std::nullopt;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    if (zone >= MAX_ZONEID)
    {
        return std::nullopt;
    }
    const bool   rhyme = charutils::hasKeyItem(PChar, xi::KeyItem::RhapsodyInWhite);
    const uint32 kept  = buyReserve(walk, PChar);
    const uint32 gil   = gilOf(PChar) > kept ? gilOf(PChar) - kept : 0u;
    std::optional<WarpLink> best;
    int                     bestRank = 0;
    // S415 R30 (6): in North Gustaberg, only a crystal or guide on the level the bot entered on (ngStandY).
    const bool              terrace  = zone == partylocal::kNorthGustaberg && !partylocal::ngOffTerrace(ngStandY(PChar));
    const auto              offLevel = [&](const position_t& at) {
        return partylocal::ngStandOffLevel(zone, at.x, at.y, at.z, terrace);
    };

    const auto keep = [&](WarpLink link, const int rank)
    {
        if (rank <= 0)
        {
            return;
        }
        if (!best || rank > bestRank || (rank == bestRank && link.gil < best->gil))
        {
            bestRank = rank;
            best     = std::move(link);
        }
    };

    if (homeWarpOpen())
    {
        // Cheapest crystal wins. Walk time is not a tie-break here; considerWarps uses it.
        const auto  origins = crystalsIn(zone);
        const auto* access  = PChar->teleport.homepoint.access;
        for (uint8 index = 0; index < 122; ++index)
        {
            const auto& dest = kHome[index];
            if (dest.live == 0 || dest.zone == zone)
            {
                continue;
            }
            const auto to   = static_cast<xi::ZoneId>(dest.zone);
            const auto rank = destRank(walk, PChar, to);
            if (rank <= 0 || !holdsBit(access, static_cast<uint8>(index % 32), static_cast<uint8>(index / 32)))
            {
                continue;
            }
            const CrystalPick* origin = nullptr;
            uint32             cost   = 0;
            for (const auto& row : origins)
            {
                const auto pay = homeCost(*row.def, dest, rhyme);
                if (gil < pay || offLevel(row.at))
                {
                    continue;
                }
                if (origin != nullptr && pay >= cost)
                {
                    continue;
                }
                origin = &row;
                cost   = pay;
            }
            if (origin == nullptr)
            {
                continue;
            }
            keep(homeLink(index, origin->local, cost, zone, dest, origin->at), rank);
        }
    }

    if (const auto* here = guideRow(zone); here != nullptr && !guideMissed(zone, PChar->id) && !offLevel(guidePos(*here)))
    {
        const auto cost = guideCost(rhyme);
        if (gil >= cost)
        {
            const auto* access = PChar->teleport.survival.access;
            for (const auto& dest : kGuides)
            {
                if (dest.zone == zone || dest.menu > 97 || !holdsBit(access, dest.bit, dest.set))
                {
                    continue;
                }
                const auto to   = static_cast<xi::ZoneId>(dest.zone);
                const auto rank = destRank(walk, PChar, to);
                if (rank <= 0)
                {
                    continue;
                }
                keep(guideLink(dest.menu, cost, zone, dest, guidePos(*here)), rank);
            }
        }
    }
    return best;
}

auto instantTarget(const Walk& walk, const CCharEntity* PChar) -> std::pair<xi::ZoneId, position_t>
{
    // A camp on another map hands off into that zone. The next line may only be the gate out of this one.
    if (walk.tripWhat == "camp" && splitMode() && !zoneLocal(walk.goal) && spotSet(walk.goalAt))
    {
        return { walk.goal, walk.goalAt };
    }
    const auto here = PChar != nullptr ? PChar->getZone() : xi::ZoneId::Unknown;
    if (walk.at < walk.hops.size())
    {
        const auto& hop = walk.hops[walk.at];
        auto        to  = xi::ZoneId::Unknown;
        position_t  at{};
        if (hop.kind == HopKind::Line && hop.line < gEdges.size())
        {
            to = gEdges[hop.line].to;
            at = gEdges[hop.line].destination;
        }
        else if (hop.kind != HopKind::Line)
        {
            to = hop.warp.to;
            at = hop.warp.land;
        }
        if (to != here && to != xi::ZoneId::Unknown && spotSet(at))
        {
            return { to, at };
        }
    }
    return { walk.goal, walk.goalAt };
}

auto travelHop(Walk& walk, CCharEntity* PChar, const xi::ZoneId to, const position_t& at) -> RouteMove
{
    if (PChar == nullptr || to == xi::ZoneId::Unknown || !spotSet(at))
    {
        return failRoute(PChar != nullptr ? PChar->id : 0, PChar != nullptr ? PChar->getName() : "", "no path");
    }
    // tripWhat is a string on the walk. The zone-loop log keeps the pointer, so every name is a literal.
    travel(PChar, to, at, tripLiteral(walk.tripWhat));
    if (PChar->requestedZoneChange || PChar->status == xi::Status::Disappear)
    {
        gCityStuck.erase(PChar->id);
        return RouteMove::Zoning;
    }
    // travel() can refuse a zone-loop hold. Wait before spending another fallback on the same spot.
    walk.holdFallback = walk.routeTick + std::chrono::seconds(5);
    walk.holdZone     = PChar->getZone();
    return RouteMove::Moving;
}

struct GapKey
{
    uint16 from{};
    uint16 to{};

    auto operator<(const GapKey& other) const -> bool
    {
        return from < other.from || (from == other.from && to < other.to);
    }
};

std::map<GapKey, int>               gGapCount;
std::map<GapKey, timer::time_point> gGapLogged;

void noteWalkGap(const xi::ZoneId from, const xi::ZoneId to, const std::string_view reason)
{
    if (from == to || from == xi::ZoneId::Unknown || to == xi::ZoneId::Unknown)
    {
        return;
    }
    // "no path" and "no zone line" are the line-only gaps. The ship reasons are what is left once MOVE_SHIPS is on.
    if (reason != "no path" && reason != "no zone line" && reason != "needs kazham airship pass" && reason != "needs boarding permit" &&
        reason != "needs ferry ticket" && reason != "ship wait" && reason != "hop cap")
    {
        return;
    }
    const GapKey key{ static_cast<uint16>(from), static_cast<uint16>(to) };
    ++gGapCount[key];
    const auto now    = timer::now();
    auto&      logged = gGapLogged[key];
    if (logged != timer::time_point{} && now - logged < std::chrono::hours(1))
    {
        return;
    }
    logged = now;
    ShowInfoFmt("bots: walk data gap {} -> {} ({})", zoneLabel(from), zoneLabel(to), reason);
}

void gapCensus(const timer::time_point tick)
{
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + std::chrono::hours(1);
    std::vector<std::pair<int, GapKey>> ranked;
    ranked.reserve(gGapCount.size());
    for (const auto& [key, count] : gGapCount)
    {
        ranked.emplace_back(count, key);
    }
    std::ranges::sort(ranked, [](const auto& a, const auto& b) {
        if (a.first != b.first)
        {
            return a.first > b.first;
        }
        return a.second < b.second;
    });
    if (ranked.empty())
    {
        ShowInfoFmt("bots: walk data gaps: none");
        return;
    }
    std::string line;
    const auto  n = std::min<std::size_t>(ranked.size(), 10);
    for (std::size_t i = 0; i < n; ++i)
    {
        if (!line.empty())
        {
            line += ", ";
        }
        const auto from = static_cast<xi::ZoneId>(ranked[i].second.from);
        const auto to   = static_cast<xi::ZoneId>(ranked[i].second.to);
        line += fmt::format("{} -> {} {}", zoneLabel(from), zoneLabel(to), ranked[i].first);
    }
    ShowInfoFmt("bots: walk data gaps: {}", line);
    gGapCount.clear();
}

// The second stuck starter or solo walk out of this city. The first still fails closed.
// Zoning is travel() to the goal, the same call the starter yank uses when there is no zone line.
auto leaveAfterStuck(Walk& walk, CCharEntity* PChar, const std::string_view reason) -> std::optional<RouteMove>
{
    if (PChar == nullptr || (walk.tripWhat != "starter" && walk.tripWhat != "solo"))
    {
        return std::nullopt;
    }
    // "no progress" is the same stall seen by progressStalled; it must not reset the pair.
    if ((reason != "stuck" && reason != "no progress") || PChar->loc.zone == nullptr)
    {
        gCityStuck.erase(PChar->id);
        return std::nullopt;
    }
    // Owner, Dec 1: the instant move is for stranded low-level bots, not a shortcut for everyone.
    if (const auto band = soloBandLevel(); band == 0 || PChar->GetMLevel() >= band)
    {
        gCityStuck.erase(PChar->id);
        return std::nullopt;
    }
    const auto mask = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
    if ((mask & static_cast<uint16>(xi::ZoneType::City)) == 0)
    {
        gCityStuck.erase(PChar->id);
        return std::nullopt;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    auto&      row  = gCityStuck[PChar->id];
    const auto now  = timer::now();
    if (row.zone != zone || now - row.at > std::chrono::minutes(15))
    {
        row.zone  = zone;
        row.count = 0;
    }
    row.at = now;
    if (row.count < 1)
    {
        row.count = 1;
        return std::nullopt;
    }
    const auto to   = walk.goal;
    const auto at   = walk.goalAt;
    const auto from = PChar->getZone();
    if (to == xi::ZoneId::Unknown || !spotSet(at))
    {
        return std::nullopt;
    }
    const auto* why = tripLiteral(walk.tripWhat);
    if (moveSwapHeld(PChar, to, why))
    {
        return std::nullopt;
    }
    if (travel(PChar, to, at, why) != TravelResult::Moved)
    {
        return std::nullopt;
    }
    ShowInfoFmt("bots: {} leaves {} for {} (stuck)", PChar->getName(), zoneLabel(from), zoneLabel(to));
    noteWalkGap(from, to, reason);
    const auto id = PChar->id;
    gCityStuck.erase(id);
    eraseWalk(id);
    gFallback.erase(id);
    return RouteMove::Zoning;
}

// A citizen, party, or free-time trip never finishes by teleport. The walk fails and they try again later.
// A follow to a real player does: the zone-line walk already failed, and standing is the bug.
// doFallback also enters when the count reaches 3. This sets rest, after the closed-trip check.
// routeToZone calls it only once rest is already set, and its gap reason is "no path".
auto restOfTrip(Walk& walk, CCharEntity* PChar, Fallback& fb, const std::string_view reason) -> RouteMove
{
    if (closedTrip(walk.tripWhat) && !realFollow(walk))
    {
        return failRoute(PChar->id, PChar->getName(), "no path");
    }
    // S415 R52 (5): no instant move into a zone that has killed this bot on an errand twice in the last hour.
    if (questgroup::errandTrip(walk.tripWhat) && errandDeathZone(PChar->id, walk.goal, timer::now()))
    {
        return failRoute(PChar->id, PChar->getName(), "no path (died there)");
    }
    fb.rest = true;
    const auto from    = PChar->getZone();
    const auto elapsed = stallSeconds(walk);
    if (!spotSet(walk.goalAt))
    {
        if (!fb.restLogged)
        {
            fb.restLogged = true;
            noteWalkGap(from, walk.goal, reason);
        }
        return failRoute(PChar->id, PChar->getName(), "no path");
    }
    if (!fb.restLogged)
    {
        fb.restLogged = true;
        noteWalkGap(from, walk.goal, reason);
        ShowInfoFmt("bots: {} walk fallback instant {} -> {} (rest of trip, {}s)", PChar->getName(), zoneLabel(from), zoneLabel(walk.goal), elapsed);
    }
    walk.fallbackWarp = false;
    dropPaidPlan(walk, "walk fallback, rest of trip");
    return travelHop(walk, PChar, walk.goal, walk.goalAt);
}

// Where the bot stands, and how far that is from the hop it was walking. Empty when there is no character.
// The stand wins over the line origin: the stuck line's "at" is that stand, and this is the bot.
auto fallbackPlace(const Walk& walk, const CCharEntity* PChar) -> std::string
{
    if (PChar == nullptr)
    {
        return {};
    }
    const auto& at     = PChar->loc.p;
    const auto  target = [&]() -> std::optional<position_t>
    {
        if (walk.at < walk.hops.size())
        {
            const auto& hop = walk.hops[walk.at];
            if (hop.kind == HopKind::Line && hop.line < gEdges.size())
            {
                if (walk.meshOk && walk.meshLine == hop.line)
                {
                    return walk.meshAt;
                }
                return gEdges[hop.line].origin;
            }
            if (spotSet(hop.warp.stand))
            {
                return hop.warp.stand;
            }
        }
        if (walk.meshOk)
        {
            return walk.meshAt;
        }
        return std::nullopt;
    }();
    if (!target)
    {
        return fmt::format(" pos {:.1f},{:.1f},{:.1f} flat none dy none", at.x, at.y, at.z);
    }
    const auto flat = distance(at, *target, true);
    const auto dy   = at.y - target->y;
    return fmt::format(" pos {:.1f},{:.1f},{:.1f} flat {:.1f} dy {:.1f}", at.x, at.y, at.z, flat, dy);
}

auto doFallback(Walk& walk, CCharEntity* PChar, const std::string_view reason) -> RouteMove
{
    if (PChar == nullptr)
    {
        return RouteMove::Failed;
    }
    auto&      fb      = gFallback[PChar->id];
    const auto from    = PChar->getZone();
    const auto elapsed = stallSeconds(walk);
    const auto place   = [&]() -> std::string
    {
        if (reason != "stuck" && reason != "no progress")
        {
            return {};
        }
        return fallbackPlace(walk, PChar);
    }();
    // After the seconds are read. A new leg must not inherit this clock, including a plan that starts at hop 0 again.
    bumpStallLeg(walk);
    noteFreeRoad(PChar->id);
    if (fb.rest || fb.count >= 3)
    {
        return restOfTrip(walk, PChar, fb, reason);
    }

    if (auto link = nearerWarp(walk, PChar))
    {
        if (link->gil > 0)
        {
            if (const auto fund = fundOf(walk, PChar); fund.limits.saves && link->gil > fund.limits.spare)
            {
                noteFundPaid(PChar, travelplan::edgeName(edgeKindOf(link->kind)), link->gil, fund.trip, fund.goal, spellfund::Why::Stuck);
            }
        }
        ++fb.count;
        ShowInfoFmt("bots: {} walk fallback warp {} -> {} ({}, {}s){}", PChar->getName(), zoneLabel(from), zoneLabel(link->to), reason, elapsed, place);
        dropPaidPlan(walk, "walk fallback warp");
        Planned hop;
        hop.kind = link->kind;
        hop.warp = *link;
        walk.hops.push_back(hop);
        walk.fallbackWarp = true;
        walk.progressOn   = false;
        return RouteMove::Moving;
    }

    // Zone lines and a paid warp are the player way. A citizen, a party trip, or a free-time errand does not skip the rest.
    // Following a real player does, after the stall clock that called this. The log is the instant line below.
    // A starter or solo walk that has already stuck once in this city takes the starter yank's travel().
    if (closedTrip(walk.tripWhat) && !realFollow(walk))
    {
        if (const auto left = leaveAfterStuck(walk, PChar, reason))
        {
            return *left;
        }
        return failRoute(PChar->id, PChar->getName(), reason);
    }

    const auto [to, at] = instantTarget(walk, PChar);
    if (to == xi::ZoneId::Unknown || !spotSet(at))
    {
        return failRoute(PChar->id, PChar->getName(), "no path");
    }
    ++fb.count;
    noteWalkGap(from, to, reason);
    ShowInfoFmt("bots: {} walk fallback instant {} -> {} ({}, {}s){}", PChar->getName(), zoneLabel(from), zoneLabel(to), reason, elapsed, place);
    walk.fallbackWarp = false;
    dropPaidPlan(walk, "walk fallback instant");
    return travelHop(walk, PChar, to, at);
}

// Why a pair still has no player route once ships and exits are in the graph.
auto shipGapReason(const xi::ZoneId from, const xi::ZoneId to, const CCharEntity* PChar) -> std::string_view
{
    const auto a = static_cast<uint16>(from);
    const auto b = static_cast<uint16>(to);
    if (elshimoZone(a) != elshimoZone(b))
    {
        if (PChar == nullptr || !charutils::hasKeyItem(PChar, xi::KeyItem::AirshipPassForKazham))
        {
            return "needs kazham airship pass";
        }
        return "ship wait";
    }
    if (toauZone(a) != toauZone(b))
    {
        if (PChar == nullptr || !charutils::hasKeyItem(PChar, xi::KeyItem::BoardingPermit))
        {
            return "needs boarding permit";
        }
        const auto ticket = PChar != nullptr && charutils::hasKeyItem(PChar, xi::KeyItem::FerryTicket);
        if (!ticket && gilOf(PChar) < 100)
        {
            return "needs ferry ticket";
        }
        return "ship wait";
    }
    return "no zone line";
}

// No pass, permit, or fare. Empty when the missing item is not what blocks the pair, so a search can
// still take an outpost, a ferry, or a warp. Call this only after that search found no hop.
// The public shipDenied, below the anonymous namespace, forwards here.
auto shipGapBlock(const xi::ZoneId from, const xi::ZoneId to, const CCharEntity* PChar) -> std::string_view
{
    if (PChar == nullptr || from == to)
    {
        return {};
    }
    const auto why = shipGapReason(from, to, PChar);
    if (why == "needs kazham airship pass" || why == "needs boarding permit" || why == "needs ferry ticket")
    {
        return why;
    }
    // KAZHAM_RIDE: the pass is held, and still no instant move. The callers walk, and the planner offers the ship.
    if (seaRefused(PChar, from, to, "route"))
    {
        return "kazham ship only";
    }
    return {};
}

// Camp and follow travel() on Failed. A mission, citizen, hourglass, bag, or starter stops on Failed.
// The hold is not refreshed here: gClosedHold is per character, and refreshing it would freeze
// every other party walk for the whole three minutes.
auto shipStandTrip(const std::string_view what) -> bool
{
    return what == "camp" || what == "follow" || what == "pfollow" || what == "party";
}

auto finishShipDrop(Walk& walk, CCharEntity* PChar) -> RouteMove
{
    if (!shipStandTrip(walk.tripWhat))
    {
        eraseWalk(PChar->id);
        return RouteMove::Failed;
    }
    dropSearch(walk);
    walk.hops.clear();
    walk.at          = 0;
    walk.escaped     = false;
    walk.shipHold    = true;
    walk.progressOn  = false;
    walk.progressAt  = {};
    walk.progressHop = static_cast<std::size_t>(-1);
    stand(PChar);
    return RouteMove::Moving;
}

// The last search found nothing, and the pass is still missing. Nullopt when the row is gone, the
// three minutes are up, or the bot can board now, so the search runs again.
auto shipDropHeld(Walk& walk, CCharEntity* PChar) -> std::optional<RouteMove>
{
    const auto it = gShipDrop.find(PChar->id);
    if (it == gShipDrop.end())
    {
        // The row expired or was swept. The walk plans again, so it is not standing on a ship gap.
        walk.shipHold = false;
        return std::nullopt;
    }
    // A hop list is a route the search already accepted. Do not throw it out for an older miss.
    if (walk.search != nullptr || !walk.hops.empty())
    {
        walk.shipHold = false;
        gShipDrop.erase(it);
        return std::nullopt;
    }
    const auto now = timer::now();
    if (it->second.goal != walk.goal || it->second.at == timer::time_point{} || now - it->second.at >= std::chrono::minutes(3))
    {
        walk.shipHold = false;
        gShipDrop.erase(it);
        return std::nullopt;
    }
    if (shipGapBlock(PChar->getZone(), walk.goal, PChar).empty())
    {
        walk.shipHold = false;
        gShipDrop.erase(it);
        return std::nullopt;
    }
    return finishShipDrop(walk, PChar);
}

// One line per bot per goal. The search has already failed, so this does not walk out the nearest line.
auto dropShipGap(Walk& walk, CCharEntity* PChar, const std::string_view why) -> RouteMove
{
    const auto now  = timer::now();
    const auto it   = gShipDrop.find(PChar->id);
    const bool quiet = it != gShipDrop.end() && it->second.goal == walk.goal && it->second.at != timer::time_point{} &&
                       now - it->second.at < std::chrono::minutes(3);
    if (!quiet)
    {
        auto& row = gShipDrop[PChar->id];
        row.goal  = walk.goal;
        row.at    = now;
        noteWalkGap(PChar->getZone(), walk.goal, why);
        if (!shipStandTrip(walk.tripWhat))
        {
            return failRoute(PChar->id, PChar->getName(), why);
        }
        noteUnboardedRide(walk, PChar->getName(), why);
        const auto label = walk.tripWhat.empty() ? std::string_view("walk") : std::string_view(walk.tripWhat);
        if (partyClosed(walk.tripWhat))
        {
            gClosedHold[PChar->id] = now + kPartyRetry;
        }
        if (closedTrip(walk.tripWhat))
        {
            gFallback.erase(PChar->id);
        }
        ShowInfoFmt("bots: {} route failed ({}): {}", PChar->getName(), label, why);
        noteWalkTrouble(PChar->id, now);
        dropSearch(walk);
        walk.hops.clear();
        walk.at          = 0;
        walk.escaped     = false;
        walk.shipHold    = true;
        walk.progressOn  = false;
        walk.progressAt  = {};
        walk.progressHop = static_cast<std::size_t>(-1);
        stand(PChar);
        return RouteMove::Moving;
    }
    return finishShipDrop(walk, PChar);
}

auto giveUp(Walk& walk, CCharEntity* PChar, const std::string_view reason) -> RouteMove
{
    auto why = reason;
    if (why == "no zone line" && moveShipsOn() && PChar != nullptr)
    {
        why = shipGapReason(PChar->getZone(), walk.goal, PChar);
    }
    if (moveFallbackSeconds() > 0)
    {
        return doFallback(walk, PChar, why);
    }
    return failRoute(PChar != nullptr ? PChar->id : 0, PChar != nullptr ? PChar->getName() : "", why);
}

// A camp hop whose next zone is not on this map. The goal is the camp, not that gate.
auto campLeavesMap(const Walk& walk, const xi::ZoneId to) -> bool
{
    return walk.tripWhat == "camp" && splitMode() && !zoneLocal(to) && !zoneLocal(walk.goal);
}

// The cast finished. Power 0 makes the effect's lose hook a no-op, so warp() never runs.
void disarmTeleport(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->StatusEffectContainer == nullptr)
    {
        return;
    }
    if (auto* effect = PChar->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::Teleport))
    {
        effect->SetPower(0);
        PChar->StatusEffectContainer->DelStatusEffect(xi::StatusEffect::Teleport);
    }
    if (PChar->requestedWarp == WarpRequest::Warp)
    {
        PChar->requestedWarp = WarpRequest::None;
    }
}

// Camp on another map: publish a handoff, and do not set requestedZoneChange. The zone pass
// frees through that flag; handoff waits until zonePassHolds is clear. The same holds travel()
// runs first: an event, a harem gate, a priced bazaar, a swap, and a zone loop.
// Holding: try again shortly. Failed: no landing the chars row can store.
// Zoning with a bazaar still priced: the walk is done, and clearing prices calls travel().
auto handoffCampGoal(Walk& walk, CCharEntity* PChar, const position_t& prefer) -> RouteMove
{
    if (PChar == nullptr)
    {
        return RouteMove::Failed;
    }
    const auto dest = walk.goal;
    const auto port = zonePort(dest);
    if (port == 0 || port == mapPort() || zoneLocal(dest))
    {
        return RouteMove::Failed;
    }
    position_t at = prefer;
    if (!spotSet(at))
    {
        for (const auto& planned : walk.hops)
        {
            if (planned.kind == HopKind::Line && planned.line < gEdges.size() && gEdges[planned.line].to == dest && spotSet(gEdges[planned.line].destination))
            {
                at = gEdges[planned.line].destination;
                break;
            }
            if (planned.kind != HopKind::Line && planned.warp.to == dest && spotSet(planned.warp.land))
            {
                at = planned.warp.land;
                break;
            }
        }
    }
    if (!spotSet(at) || !charsPosOk(at))
    {
        return RouteMove::Failed;
    }
    // KAZHAM_RIDE: a handoff at the dock would skip the ship.
    if (seaJumpStopped(PChar, dest, "camp handoff"))
    {
        return RouteMove::Failed;
    }
    // "camp" is a literal. The zone-loop log and the bazaar hold both keep the pointer.
    if (travelRefused(PChar, dest, "camp"))
    {
        return RouteMove::Holding;
    }
    if (bazaarHoldZone(PChar, dest, at, "camp"))
    {
        return RouteMove::Zoning;
    }
    if (zonePassHolds(PChar->id))
    {
        return RouteMove::Holding;
    }
    if (moveSwapHeld(PChar, dest, "camp"))
    {
        return RouteMove::Holding;
    }
    if (walkZoneHeld(PChar, dest, "camp"))
    {
        return RouteMove::Holding;
    }
    noteMoveSwap(PChar, dest, "camp");
    queueHandoff(PChar->id, dest, at);
    return RouteMove::Zoning;
}

// Erase the walk once the row is queued, or once a priced bazaar owns the rest of the trip.
// Holding leaves it so the next tick can publish.
auto finishCampHandoff(Walk& walk, CCharEntity* PChar, const position_t& prefer) -> RouteMove
{
    const auto step = handoffCampGoal(walk, PChar, prefer);
    if (step == RouteMove::Zoning && PChar != nullptr)
    {
        eraseWalk(PChar->id);
    }
    return step;
}

auto runWarp(Walk& walk, CCharEntity* PChar, Bot* bot, PacketSystem* packets, const Planned& hop, const timer::time_point tick) -> RouteMove
{
    if (bot == nullptr || packets == nullptr)
    {
        if (moveFallbackSeconds() > 0)
        {
            return doFallback(walk, PChar, "no path");
        }
        return failRoute(PChar->id, PChar->getName(), "no path");
    }
    const WarpLink link = hop.warp;
    if (!moveWarpsOn())
    {
        if (PChar->isInEvent())
        {
            declineTouchMenu(*bot, *packets, PChar);
        }
        dropPaidPlan(walk);
        return RouteMove::Moving;
    }
    if (walk.warp.at != walk.at)
    {
        walk.warp    = WarpRun{};
        walk.warp.at = walk.at;
    }
    // The spell has been cast (MP spent, teleport effect up). Drop the effect, then hand off.
    // Sending the warp through would set requestedWarp and skip the zone-pass wait.
    const bool campSpell = campLeavesMap(walk, link.to) && link.kind == HopKind::Spell;
    const bool castLanded = PChar->requestedWarp == WarpRequest::Warp ||
                            (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Teleport));
    if (campSpell && (walk.warp.noted || PChar->requestedWarp == WarpRequest::Warp || (walk.warp.phase == WarpPhase::Casting && castLanded)))
    {
        disarmTeleport(PChar);
        if (!walk.warp.noted)
        {
            logWarpPaid(PChar, link, 0);
            walk.warp.noted = true;
        }
        const auto step = finishCampHandoff(walk, PChar, walk.goalAt);
        if (step == RouteMove::Holding)
        {
            stand(PChar);
            return RouteMove::Holding;
        }
        return step;
    }
    const bool committed = walk.warp.phase == WarpPhase::Menu || walk.warp.phase == WarpPhase::Casting;
    const bool leaving   = committed && (PChar->status == xi::Status::Disappear || (PChar->requestedZoneChange && !walk.warp.wasZoning) ||
                                       (link.kind == HopKind::Spell && PChar->requestedWarp == WarpRequest::Warp));
    if (leaving || walk.warp.noted)
    {
        noteWarp(PChar, walk, link);
        return RouteMove::Zoning;
    }
    if (walk.warp.phase == WarpPhase::Menu)
    {
        if (PChar->isInEvent())
        {
            stand(PChar);
            return RouteMove::Moving;
        }
        return replan(PChar->id, PChar->getName(), PChar->loc.p, link.kind);
    }
    if (walk.warp.phase == WarpPhase::Casting)
    {
        const auto wait = std::chrono::seconds(link.waitSec == 0 ? 20 : link.waitSec);
        if (walk.warp.sent != timer::time_point{} && tick - walk.warp.sent >= wait)
        {
            return replan(PChar->id, PChar->getName(), PChar->loc.p, HopKind::Spell);
        }
        stand(PChar);
        return RouteMove::Moving;
    }

    if (PChar->isInEvent())
    {
        stand(PChar);
        return RouteMove::Moving;
    }

    if (link.kind == HopKind::Spell)
    {
        if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            auto  packet = makePacket<GP_CLI_COMMAND_CAMP>();
            packet->as<GP_CLI_COMMAND_CAMP>()->Mode = static_cast<uint32_t>(GP_CLI_COMMAND_CAMP_MODE::Off);
            send(*bot, *packets, *packet);
            stand(PChar);
            return RouteMove::Moving;
        }
        if (!walk.warp.counted)
        {
            if (walkZoneHeld(PChar, link.to, walkCaller(PChar)))
            {
                stand(PChar);
                return RouteMove::Holding;
            }
            if (moveFreeLabel(walk.tripWhat))
            {
                noteMoveSwap(PChar, link.to, tripLiteral(walk.tripWhat));
            }
            walk.warp.counted = true;
        }
        walk.warp.home      = PChar->profile.home_point;
        walk.warp.gilBefore = gilOf(PChar);
        walk.warp.wasZoning = PChar->requestedZoneChange;
        walk.warp.sent      = tick;
        walk.warp.phase     = WarpPhase::Casting;
        castSpell(*bot, *packets, static_cast<xi::Spell>(link.spell), PChar);
        stand(PChar);
        return RouteMove::Moving;
    }

    const auto name = link.kind == HopKind::Home ? fmt::format("HomePoint#{}", link.local) : std::string("Survival_Guide");
    auto*      npc  = findNamedNpc(PChar, name);
    if (npc == nullptr)
    {
        return replan(PChar->id, PChar->getName(), link.stand, link.kind);
    }
    if (crowded(PChar, npc->loc.p))
    {
        stand(PChar);
        return RouteMove::Moving;
    }
    const bool atGuide = link.kind == HopKind::Guide && walk.warp.aimed && distance(PChar->loc.p, walk.warp.aim) <= kLineStand;
    if (!atGuide && distance(PChar->loc.p, npc->loc.p) > kCrowd)
    {
        const auto label = link.kind == HopKind::Home ? std::string_view("a home point") : std::string_view("a survival guide");
        position_t stand = npc->loc.p;
        if (link.kind == HopKind::Guide)
        {
            const auto zone = static_cast<uint16>(PChar->getZone());
            if (guideMissed(zone, PChar->id))
            {
                return replan(PChar->id, PChar->getName(), npc->loc.p, link.kind);
            }
            if (!walk.warp.aimed)
            {
                walk.warp.aimed = true;
                const auto mesh = guideStand(PChar->loc.zone, npc->loc.p);
                if (mesh.take == MeshTake::Later)
                {
                    walk.warp.aimed = false;
                    moveToward(PChar, npc->loc.p, kCrowd, tick);
                    return RouteMove::Moving;
                }
                if (mesh.take != MeshTake::Point)
                {
                    missGuide(PChar);
                    return replan(PChar->id, PChar->getName(), npc->loc.p, link.kind);
                }
                walk.warp.aim = mesh.point;
            }
            stand = walk.warp.aim;
        }
        if (progressStalled(walk, PChar, stand, tick))
        {
            return doFallback(walk, PChar, "no progress");
        }
        const auto goal = guardWalk(PChar, stand, kLineStand, tick, label);
        if (goal.take == WalkTake::Stop)
        {
            if (link.kind == HopKind::Guide)
            {
                missGuide(PChar);
            }
            if (moveFallbackSeconds() > 0)
            {
                return doFallback(walk, PChar, "stuck");
            }
            return replan(PChar->id, PChar->getName(), npc->loc.p, link.kind);
        }
        moveToward(PChar, goal.point, goal.stop, tick);
        return RouteMove::Moving;
    }
    if (link.kind == HopKind::Guide && distance(PChar->loc.p, npc->loc.p) > kCrowd)
    {
        missGuide(PChar);
        return replan(PChar->id, PChar->getName(), npc->loc.p, link.kind);
    }
    if (gilOf(PChar) < link.gil + (link.gil > 0 ? buyReserve(walk, PChar) : 0u))
    {
        return replan(PChar->id, PChar->getName(), npc->loc.p, link.kind);
    }
    // At the crystal, and the fee is in hand. Pay it, then hand off. The menu's setPos would zone
    // without waiting on the zone pass, and it would not land in the camp.
    if (campLeavesMap(walk, link.to))
    {
        const auto step = finishCampHandoff(walk, PChar, walk.goalAt);
        if (step == RouteMove::Zoning)
        {
            const auto before = gilOf(PChar);
            if (link.gil > 0 && !payMenuGil(PChar, link.gil))
            {
                ShowInfoFmt("bots: {} could not pay {} gil for the warp", PChar->getName(), link.gil);
            }
            else
            {
                logWarpPaid(PChar, link, before);
            }
        }
        if (step == RouteMove::Holding)
        {
            stand(PChar);
            return RouteMove::Holding;
        }
        return step;
    }
    if (!walk.warp.counted)
    {
        if (walkZoneHeld(PChar, link.to, walkCaller(PChar)))
        {
            stand(PChar);
            return RouteMove::Holding;
        }
        if (moveFreeLabel(walk.tripWhat))
        {
            noteMoveSwap(PChar, link.to, tripLiteral(walk.tripWhat));
        }
        walk.warp.counted = true;
    }
    walk.warp.home       = PChar->profile.home_point;
    walk.warp.gilBefore  = gilOf(PChar);
    walk.warp.wasZoning  = PChar->requestedZoneChange;
    sendTouchTalk(*bot, *packets, npc);
    if (!PChar->isInEvent())
    {
        // The first click on an unregistered guide only saves the bit. The menu is the next click.
        if (link.kind == HopKind::Guide && walk.warp.sent == timer::time_point{})
        {
            walk.warp.sent = tick;
            stand(PChar);
            return RouteMove::Moving;
        }
        return replan(PChar->id, PChar->getName(), npc->loc.p, link.kind);
    }
    walk.warp.phase = WarpPhase::Menu;
    sendWarpMenu(*bot, *packets, PChar, link.option);
    noteWarp(PChar, walk, link);
    if (PChar->requestedZoneChange || PChar->status == xi::Status::Disappear)
    {
        return RouteMove::Zoning;
    }
    stand(PChar);
    return RouteMove::Moving;
}

// A line origin that sits off the mesh. guardWalk only snaps 5 yalms, so passing the origin
// drops the point and the next plan is the same hop. The cross still uses the real origin
// and the 40-yalm check, so a mesh point farther than that can never be crossed.
constexpr float kMeshGap = 8.0f;
static_assert(fardeep::kStandFar > kMeshResnapFar, "FAR_DEEP_SEARCH: a stand put off is judged again near the line");
static_assert(kMeshGap == partylocal::kSameFloorGap, "FAR_ROUTE_FIX floor gap is the stand's floor gap");

auto lineMeshPoint(CZone* zone, const position_t& origin, const float maxY) -> MeshPick
{
    return asMeshPick(snapToMesh(zone, origin, MeshSnapOpt{
        .maxFlat = kLineRange,
        .maxY    = maxY,
        .flat    = true,
    }));
}

// The stand the walker aims at. A mesh point on another floor (a cliff the 1-yalm probe still calls
// valid) is not a place the bot can walk, so the stand stays on the bot's floor when that floor is
// still inside the 40-yalm cross. The cross itself keeps the real origin.
// wideFloor (z2w2, town-walk fix): the line's own floor counts too. A bot 23 yalms down in the ravine
// used to reject that floor (kMeshGap is 8) and log stand none.
auto lineStandPoint(CZone* zone, const position_t& origin, const position_t& bot, const bool wideFloor) -> MeshPick
{
    float gap = kMeshGap;
    if (wideFloor)
    {
        gap = kJugnerLineGap;
    }
    const auto mesh = lineMeshPoint(zone, origin, gap);
    if (mesh.take == MeshTake::Later)
    {
        return mesh;
    }
    if (mesh.take == MeshTake::Point && lineStandKept(wideFloor, mesh.point.y, bot.y, origin.y, kMeshGap, kJugnerLineGap))
    {
        return mesh;
    }
    auto* nav = zone != nullptr ? zone->navMesh() : nullptr;
    if (nav == nullptr)
    {
        return {};
    }
    position_t floor = origin;
    floor.y          = bot.y;
    std::optional<position_t> on;
    if (nav->validPosition(floor))
    {
        on = floor;
    }
    else
    {
        const auto near = navClosest(nav, floor);
        if (near.later)
        {
            return { MeshTake::Later, {} };
        }
        if (near.point && lineStandKept(wideFloor, near.point->y, bot.y, origin.y, kMeshGap, kJugnerLineGap))
        {
            on = *near.point;
        }
    }
    if (!on || !charsPosOk(*on) || distance(*on, origin, true) > kLineRange)
    {
        return {};
    }
    on->rotation = origin.rotation;
    return { MeshTake::Point, *on };
}

// Nearest unblocked exit. onlyTo set means another line to that same destination zone.
static_assert(partylocal::kNorthGustaberg == static_cast<uint16>(xi::ZoneId::NorthGustaberg), "S415 R28: North Gustaberg's id");
static_assert(partylocal::kOldtonMovalpolos == static_cast<uint16>(xi::ZoneId::OldtonMovalpolos), "S415 R31: Oldton Movalpolos's id");
static_assert(partylocal::kNewtonMovalpolos == static_cast<uint16>(xi::ZoneId::NewtonMovalpolos), "S415 R31: Newton Movalpolos's id");
static_assert(partylocal::kMineShaft2716 == static_cast<uint16>(xi::ZoneId::MineShaft2716), "S415 R31: Mine Shaft #2716's id");
static_assert(partylocal::kKonschtatHighlands == static_cast<uint16>(xi::ZoneId::KonschtatHighlands), "S415 R34: Konschtat Highlands's id");
static_assert(partylocal::kValkurmDunes == static_cast<uint16>(xi::ZoneId::ValkurmDunes), "S415 R34: Valkurm Dunes's id");
static_assert(partylocal::kNorthernSanDoria == static_cast<uint16>(xi::ZoneId::NorthernSanDoria), "FAR_ROUTE_FIX: Northern San d'Oria's id");
static_assert(kFarProbeMeriph == static_cast<uint16>(xi::ZoneId::MeriphataudMountains), "FAR_PROBE: Meriphataud Mountains");
static_assert(kFarProbeJugner == static_cast<uint16>(xi::ZoneId::JugnerForest), "FAR_PROBE: Jugner Forest");
static_assert(partylocal::kCarpentersLanding == static_cast<uint16>(xi::ZoneId::CarpentersLanding), "LINE_CROSS_FIX: Carpenters' Landing");
static_assert(partylocal::kJugnerForest == static_cast<uint16>(xi::ZoneId::JugnerForest), "LINE_CROSS_FIX: Jugner Forest");

// S415 R30 (2): sameLandY set (a failed line into North Gustaberg) also requires the alternative to land on that level.
auto nearestExit(const Walk& walk, const CCharEntity* PChar, const xi::ZoneId from, const std::optional<xi::ZoneId> onlyTo,
                 const std::optional<float> sameLandY = std::nullopt) -> std::optional<uint32>
{
    const auto zone = zoneIndex(from);
    if (PChar == nullptr || zone < 0 || static_cast<std::size_t>(zone) >= gExits.size())
    {
        return std::nullopt;
    }
    // S415 R12/R13: walk seconds plus the line's learned penalty (lineStallPick), so another line to the same zone
    // wins over one that keeps stalling walkers.
    std::vector<LineOption> open;
    std::vector<LineOption> paired;
    const auto              nowMs  = tickMs(timer::now());
    const bool              inFrom = PChar->loc.zone != nullptr && PChar->getZone() == from;
    const float             standY   = inFrom ? ngStandY(PChar) : 0.0f; // S415 R30 (1): the level the bot entered on
    const bool              nsdFloor = farRouteFixOn() && inFrom && static_cast<uint16>(from) == partylocal::kNorthernSanDoria;
    // Next-line pick: deadLine refuses the line with or without grants, so a dead closer gate is not a sibling.
    const auto floorKeep = [&](const uint32 ei) -> bool
    {
        return floorSibling(walk, ei, false);
    };
    for (const auto ei : gExits[static_cast<std::size_t>(zone)])
    {
        if (ei >= gEdges.size() || lineBlocked(walk, ei))
        {
            continue;
        }
        const auto& edge = gEdges[ei];
        if (blocksPast(edge.to, walk.goal, walk.tripWhat))
        {
            continue;
        }
        // LVL18_FIX: the escape and the next-best line must not re-enter a cooled road-hunt zone.
        if (skipRoadDeathZone(PChar, static_cast<uint16>(edge.to), static_cast<uint16>(walk.goal), walk.tripWhat))
        {
            continue;
        }
        if (onlyTo && edge.to != *onlyTo)
        {
            continue;
        }
        // S415 R28/R29: a North Gustaberg line on the other level from where the bot stands (terrace lines off the
        // terrace, lowland / plateau lines on it) is not a next-best line: it is cliffs away (the planner's node split).
        // S415 R30 (1): "where it stands" is the level it entered the zone on (ngStandY), not its y on the slope.
        if (inFrom && partylocal::ngLineOffStand(static_cast<uint16>(from), edge.tag, standY))
        {
            continue;
        }
        // S415 R31: nor is a line into Oldton Movalpolos unless the goal is Oldton or behind it (Newton, Mine Shaft #2716),
        // or the line leaves Newton / Mine Shaft (their only way out).
        if (partylocal::oldtonThrough(static_cast<uint16>(edge.to), static_cast<uint16>(walk.goal), static_cast<uint16>(edge.from)))
        {
            continue;
        }
        // S415 R34: nor a line known unwalkable this way (Konschtat z304 -> Valkurm).
        if (partylocal::deadLine(static_cast<uint16>(edge.from), edge.tag, edge.lineId))
        {
            continue;
        }
        // FAR_ROUTE_FIX. In Northern San d'Oria, a West Ronfaure gate on the other floor from where the bot stands
        // is not the next line (the street gate from Home Point #1; the lower gate stays when the bot is already down).
        // A blocked or dead closer gate does not count, so the remaining gate stays.
        if (nsdFloor && partylocal::fartherFloorLine(true, edge.origin.y, standY, closestFloorDy(gExits[static_cast<std::size_t>(zone)], edge.to, standY, floorKeep), partylocal::kSameFloorGap))
        {
            continue;
        }
        // S415 R30 (2): a line into North Gustaberg replacing one that lands on the other level is no alternative.
        if (sameLandY && !partylocal::ngSameLanding(static_cast<uint16>(edge.to), *sameLandY, edge.destination.y))
        {
            continue;
        }
        const LineOption option{ ei, walkSeconds(PChar, PChar->loc.p, edge.origin), linePenalty(ei, nowMs) };
        // The door the bot just came through is the last choice. Another exit actually goes somewhere.
        if (distance(PChar->loc.p, edge.origin, true) <= kLineRange && pairedArrival(PChar, edge))
        {
            paired.push_back(option);
            continue;
        }
        open.push_back(option);
    }
    const auto best = lineStallPick(open);
    return best ? best : lineStallPick(paired);
}

// Once per bot per kind per key. The snap, next-best, and route-out lines are one each, not one per tick.
auto routeNoted(const uint32 id, const char kind, const uint32 key) -> bool
{
    static std::set<std::tuple<uint32, char, uint32>> seen;
    return seen.emplace(id, kind, key).second;
}

// The first snap of a line, without the re-snap log. A later re-judge still runs from the walk when meshFar is set.
void noteLineMesh(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex, const MeshPick& at)
{
    walk.resnapOld.reset();
    walk.meshSet   = true;
    walk.meshLine  = lineIndex;
    walk.stepOn    = false;
    walk.meshFar   = distance(PChar->loc.p, hop.origin, true) > kMeshResnapFar;
    walk.rejudging = false;
    if (at.take == MeshTake::Point)
    {
        walk.meshOk           = true;
        walk.meshAt           = at.point;
        gLineSnaps[PChar->id] = { lineIndex, timer::now() };
        if (distance(at.point, hop.origin) > 0.05f && routeNoted(PChar->id, 's', lineIndex))
        {
            ShowInfoFmt("bots: {} snap zone line {} to the mesh at {:.1f},{:.1f},{:.1f}", PChar->getName(), hop.tag, at.point.x, at.point.y, at.point.z);
        }
        clearStuck(PChar->id);
        return;
    }
    walk.meshOk = false;
}

void adoptLine(Walk& walk, CCharEntity* PChar, const uint32 index)
{
    if (walk.at >= walk.hops.size() || index >= gEdges.size())
    {
        return;
    }
    // resetHop clears the log fields. A next-best line at hop 0 is still the plan made in this zone: keep the detour
    // when the new line is still the Valkurm <-> Konschtat pair, and keep the dead-line mark either way.
    uint16 keepDoor = 0;
    int32  keepAgo  = -1;
    bool   keepDead = false;
    if (walk.at == 0)
    {
        const auto hopTo   = static_cast<uint16>(gEdges[index].to);
        const auto hopFrom = static_cast<uint16>(gEdges[index].from);
        if (walk.detourDoor != 0 &&
            partylocal::landingDetour(partyLocalFirstOn(), partylocal::partyTypeTrip(walk.tripWhat), true, walk.detourDoor, hopTo, hopFrom))
        {
            keepDoor = walk.detourDoor;
            keepAgo  = walk.detourAgoSec;
        }
        keepDead = walk.valkurmLineDead;
    }
    walk.hops[walk.at].line = index;
    resetHop(walk, HopClear{ .mesh = true });
    walk.detourDoor      = keepDoor;
    walk.detourAgoSec    = keepAgo;
    walk.valkurmLineDead = keepDead;
    clearStuck(PChar->id);
    const auto& edge = gEdges[index];
    if (routeNoted(PChar->id, 'n', index))
    {
        ShowInfoFmt("bots: {} next-best zone line {} toward {}", PChar->getName(), edge.tag, zoneLabel(edge.to));
    }
}

// The next line to the same destination, or any other exit once this walk is already leaving a disconnected zone.
auto takeNextLine(Walk& walk, CCharEntity* PChar, const Edge& failed, const uint32 index) -> bool
{
    markBlocked(walk, index);
    // S415 R30 (2): a failed line into North Gustaberg is replaced only by one landing on the same level (the next hop
    // leaves from that level); none: false, and the walk replans.
    const auto sameLand = failed.to == xi::ZoneId::NorthGustaberg ? std::optional<float>(failed.destination.y) : std::nullopt;
    const auto next     = walk.escaped ? nearestExit(walk, PChar, failed.from, std::nullopt) : nearestExit(walk, PChar, failed.from, failed.to, sameLand);
    if (!next)
    {
        return false;
    }
    adoptLine(walk, PChar, *next);
    return true;
}

// One walk through an exit that exists, then the search runs again from the arrival. A second miss fails.
auto installEscape(Walk& walk, CCharEntity* PChar) -> bool
{
    if (walk.escaped || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const auto next = nearestExit(walk, PChar, PChar->getZone(), std::nullopt);
    if (!next)
    {
        return false;
    }
    const auto& edge = gEdges[*next];
    Planned     hop;
    hop.kind = HopKind::Line;
    hop.line = *next;
    walk.hops.clear();
    walk.hops.push_back(hop);
    resetHop(walk, HopClear{ .zeroAt = true, .mesh = true, .search = true });
    walk.escaped = true;
    if (routeNoted(PChar->id, 'o', static_cast<uint32>(edge.from)))
    {
        ShowInfoFmt("bots: {} route out of {} toward {} (no line to the goal)", PChar->getName(), zoneLabel(edge.from), zoneLabel(edge.to));
    }
    return true;
}

auto rideRow(const Planned& hop) -> const RideDef*
{
    if (hop.kind != HopKind::Ride || hop.warp.index >= std::size(kRides))
    {
        return nullptr;
    }
    return &kRides[hop.warp.index];
}

auto rideNameOf(const uint8 index) -> const char*
{
    return index < std::size(kRides) && kRides[index].name != nullptr ? kRides[index].name : "ship";
}

// The one line for a ride trip that ended before boarding (bot_travel_plan.h RideLedger): why its walk ended, the
// trip, how far it got, and what plan followed.
void logRideDrop(const travelplan::RideDrop& drop)
{
    ShowInfoFmt("bots: {} drops the {} ({})", drop.name, rideNameOf(drop.ride), drop.text);
}

// A walk whose plan may hold a ride ended, or its plan was dropped, before boarding. No line yet: the bot's next plan
// decides. The same ride again is the same trip (not a drop, not planned again); any other plan, or five minutes
// without one, logs the drop with this reason.
void noteUnboardedRide(const Walk& walk, const std::string_view name, const std::string_view why)
{
    static_cast<void>(name);
    if (walk.id == 0 || !gRideLedger.unboarded(walk.id))
    {
        return;
    }
    gRideLedger.walkEnded(walk.id, why, tickMs(timer::now()));
}

// A boarded trip that is already ashore lands. Still on the voyage, or a death, does not: the unloading zone-in
// lands a live arrival, and a death homepoint is not one. isDead reads PAI; getZone is only read with a zone.
void landRideAshore(const uint32 id, const bool ashore, const bool dead)
{
    if (!travelplan::rideShouldLand(gRideLedger.aboard(id), ashore))
    {
        return;
    }
    if (dead)
    {
        gRideLedger.discardAboard(id);
        return;
    }
    gRideLedger.land(id);
}

// eraseWalk: the caller ended the walk (dropRoute, endRoute, a handoff). Only bot_route.cpp's own reasons are known
// here, so the line says what the bot was doing: dead, or already in the goal zone, or neither.
void noteRideWalkGone(const uint32 id, const Walk& walk)
{
    if (id == 0)
    {
        return;
    }
    // Dropped while aboard. Still on the ship: leave the row for the unloading zone-in, so a deck wait does not
    // open a second boarded trip. Already ashore (the goal zone included): the landing counts now.
    if (gRideLedger.aboard(id))
    {
        const auto* who    = zoneutils::GetChar(id);
        const bool  onShip = who != nullptr && who->loc.zone != nullptr && onAnyVoyage(static_cast<uint16>(who->getZone()));
        if (onShip)
        {
            return;
        }
        const bool dead = who == nullptr || (who->PAI != nullptr && who->isDead());
        landRideAshore(id, true, dead);
        return;
    }
    if (!gRideLedger.unboarded(id))
    {
        return;
    }
    const auto* PChar = zoneutils::GetChar(id);
    // FERRY_RIDE_FIX: already on the voyage zone, the zone change was the boarding. Off, it stayed "waiting at the dock".
    const bool shipNow = PChar != nullptr && PChar->loc.zone != nullptr && onAnyVoyage(static_cast<uint16>(PChar->getZone()));
    if (travelplan::rideWalkGoneBoarded(ferryRideFixOn(), true, shipNow) && !(PChar->PAI != nullptr && PChar->isDead()))
    {
        if (gRideLedger.deck(id, PChar->getName(), tickMs(timer::now())))
        {
            ShowInfoFmt("bots: {} is aboard in {} as its walk ends (counted as boarded)", PChar->getName(), zoneLabel(PChar->getZone()));
        }
        return;
    }
    const char* why   = "walk ended by its caller";
    if (PChar == nullptr)
    {
        why = "walk ended by its caller (bot not on this map: logout or handoff)";
    }
    else if (PChar->PAI != nullptr && PChar->isDead())
    {
        why = "walk ended by its caller (bot dead)";
    }
    else if (PChar->loc.zone != nullptr && PChar->getZone() == walk.goal)
    {
        why = "walk ended in the goal zone without the ride";
    }
    gRideLedger.walkEnded(id, why, tickMs(timer::now()));
}

void noteRidePlan(const Walk& walk)
{
    if (walk.id == 0)
    {
        return;
    }
    bool  hasRide = false;
    uint8 ride    = travelplan::kNoRide;
    for (const auto& hop : walk.hops)
    {
        if (hop.kind == HopKind::Ride)
        {
            hasRide = true;
            ride    = hop.warp.index;
            break;
        }
    }
    // Nothing to open and nothing of this bot's to judge: the usual plan. No string is built for it.
    if (!hasRide && !gRideLedger.trips.contains(walk.id))
    {
        return;
    }
    const auto* PChar = zoneutils::GetChar(walk.id);
    // A boarded trip whose next plan is installed after the ship has unloaded must land first. Still aboard, the
    // row waits (plan() does not replace it).
    if (gRideLedger.aboard(walk.id))
    {
        const bool onShip = PChar != nullptr && PChar->loc.zone != nullptr && onAnyVoyage(static_cast<uint16>(PChar->getZone()));
        if (!onShip)
        {
            const bool dead = PChar == nullptr || (PChar->PAI != nullptr && PChar->isDead());
            landRideAshore(walk.id, true, dead);
        }
    }
    if (!hasRide && !gRideLedger.trips.contains(walk.id))
    {
        return;
    }
    // The character's own name. routeBot is optional on routeToZone and routeFree, and an empty name used to log "?".
    const auto name = [&]() -> std::string_view
    {
        if (PChar != nullptr && !PChar->getName().empty())
        {
            return PChar->getName();
        }
        if (walk.routeBot != nullptr)
        {
            return walk.routeBot->name;
        }
        return {};
    }();
    const auto trip = fmt::format("{} toward {}", walk.tripWhat.empty() ? std::string("walk") : walk.tripWhat, zoneLabel(walk.goal));
    if (const auto drop = gRideLedger.plan(walk.id, name, hasRide, ride, trip, tickMs(timer::now())))
    {
        logRideDrop(*drop);
    }
}

// The ride hop is current (runService).
void noteRideStage(const CCharEntity* PChar, const Planned& hop, const travelplan::RideStage stage, const bool boughtNow = false)
{
    gRideLedger.stage(PChar->id, PChar->getName(), hop.warp.index, stage, boughtNow, tickMs(timer::now()));
}

auto exitRow(const Planned& hop) -> const ExitDef*
{
    if (hop.kind != HopKind::Exit || hop.warp.index >= std::size(kExits))
    {
        return nullptr;
    }
    return &kExits[hop.warp.index];
}

auto onVoyage(const RideDef& ride, const uint16 zone) -> bool
{
    return zone == ride.voyage || (ride.voyageAlt != 0 && zone == ride.voyageAlt);
}

void missExit(Walk& walk, const uint16 index)
{
    if (std::ranges::find(walk.exitMiss, index) == walk.exitMiss.end())
    {
        walk.exitMiss.push_back(index);
    }
}

void missRide(Walk& walk, const uint16 index)
{
    if (std::ranges::find(walk.rideMiss, index) == walk.rideMiss.end())
    {
        walk.rideMiss.push_back(index);
    }
}

// Walk to a ticket seller, a dock, or a dungeon exit. The wait is a clock. The zone script does the setPos.
auto runService(Walk& walk, CCharEntity* PChar, Bot* bot, PacketSystem* packets, const Planned& hop, const timer::time_point tick) -> RouteMove
{
    if (PChar == nullptr)
    {
        return RouteMove::Failed;
    }
    if (bot == nullptr || packets == nullptr)
    {
        if (moveFallbackSeconds() > 0)
        {
            return doFallback(walk, PChar, "no path");
        }
        return failRoute(PChar->id, PChar->getName(), "no path");
    }
    if (!moveShipsOn())
    {
        dropPaidPlan(walk, "MOVE_SHIPS off");
        return RouteMove::Moving;
    }

    enum class Talk : uint8
    {
        Wait = 0,
        Send,
        Drop,
    };
    // No seller, no path, or a talk that never opens. Remember the hop and search again without it.
    const auto missHop = [&]() -> RouteMove
    {
        if (hop.kind == HopKind::Exit)
        {
            missExit(walk, hop.warp.index);
        }
        else
        {
            missRide(walk, hop.warp.index);
        }
        // An exit hop is not a dock. Naming the ship and the dock here skewed the ride tally.
        dropPaidPlan(walk, hop.kind == HopKind::Ride ? "could not reach the dock" : "could not reach the exit");
        return RouteMove::Moving;
    };
    const auto stepToward = [&](const position_t& at, const float within, const std::string_view what) -> std::optional<RouteMove>
    {
        if (progressStalled(walk, PChar, at, tick))
        {
            return doFallback(walk, PChar, "no progress");
        }
        const auto goal = guardWalk(PChar, at, within, tick, what);
        if (goal.take == WalkTake::Stop)
        {
            return std::nullopt;
        }
        moveToward(PChar, goal.point, goal.stop, tick);
        return RouteMove::Moving;
    };
    // Two waits, then the hop is dropped. A dock clock is not this: that wait is the ship's schedule.
    const auto talkTurn = [&]() -> Talk
    {
        const bool due = walk.ride.talked == timer::time_point{} || tick - walk.ride.talked >= kTouchWait;
        if (!due)
        {
            return Talk::Wait;
        }
        if (walk.ride.tries >= kServiceTries)
        {
            return Talk::Drop;
        }
        ++walk.ride.tries;
        walk.ride.talked = tick;
        return Talk::Send;
    };
    // The ferry or the exit would zone without the zone-pass wait. Hand off once the bot is there.
    const auto campService = [&](const xi::ZoneId to) -> std::optional<RouteMove>
    {
        if (!campLeavesMap(walk, to))
        {
            return std::nullopt;
        }
        const auto step = finishCampHandoff(walk, PChar, walk.goalAt);
        if (step == RouteMove::Holding)
        {
            stand(PChar);
            return RouteMove::Holding;
        }
        return step;
    };

    const auto zone = static_cast<uint16>(PChar->getZone());
    if (hop.kind == HopKind::Exit)
    {
        const auto* ex = exitRow(hop);
        if (ex == nullptr || zone != ex->from)
        {
            dropPaidPlan(walk);
            return RouteMove::Moving;
        }
        if (walk.ride.at != walk.at)
        {
            walk.ride          = RideRun{};
            walk.ride.at       = walk.at;
            walk.announced     = false;
        }
        const auto exitStand = placed(ex->x, ex->y, ex->z);
        if (!walk.announced)
        {
            ShowInfoFmt("bots: {} walks to the {} toward {}", PChar->getName(), ex->name, zoneLabel(static_cast<xi::ZoneId>(ex->to)));
            walk.announced = true;
            if (walk.started == timer::time_point{})
            {
                walk.started = tick;
            }
        }
        if (ex->npc[0] != '\0')
        {
            auto* npc = findNamedNpc(PChar, ex->npc);
            if (npc == nullptr)
            {
                missExit(walk, hop.warp.index);
                dropPaidPlan(walk);
                return RouteMove::Moving;
            }
            if (distance(PChar->loc.p, npc->loc.p) > kCrowd)
            {
                if (const auto stepped = stepToward(exitStand, kLineStand, ex->name))
                {
                    return *stepped;
                }
                return missHop();
            }
            if (const auto handed = campService(hop.warp.to))
            {
                return *handed;
            }
            if (!PChar->isInEvent())
            {
                const auto turn = talkTurn();
                if (turn == Talk::Drop)
                {
                    return missHop();
                }
                if (turn == Talk::Send)
                {
                    sendTouchTalk(*bot, *packets, npc);
                }
            }
            stand(PChar);
            walk.progressOn = false;
            return RouteMove::Moving;
        }
        // The Middle Delkfutt porter is a cuboid one yalm tall. Heaven's Tower exit is two yalms across.
        // guardWalk stops on its mesh point. A flat 0.4 against (0, -34) never saw that point, so the
        // tower stayed an instant hop. 0.9 covers the cuboid. The porter stays a flat 1 yalm check.
        const auto near = ex->from == 242 ? 0.9f : 1.0f;
        bool       atExit = distance(PChar->loc.p, exitStand, true) <= near;
        if (!atExit && ex->from == 242)
        {
            if (progressStalled(walk, PChar, exitStand, tick))
            {
                return doFallback(walk, PChar, "no progress");
            }
            const auto goal = guardWalk(PChar, exitStand, near, tick, ex->name);
            if (goal.take == WalkTake::Stop)
            {
                return missHop();
            }
            // Arrived when standing on the point the walk actually aimed at.
            if (goal.take == WalkTake::Goal && distance(PChar->loc.p, goal.point) <= near)
            {
                atExit = true;
            }
            else
            {
                const auto toward = goal.take == WalkTake::Goal ? goal.point : exitStand;
                moveToward(PChar, toward, goal.stop, tick);
                return RouteMove::Moving;
            }
        }
        if (!atExit)
        {
            if (const auto stepped = stepToward(exitStand, near, ex->name))
            {
                return *stepped;
            }
            return missHop();
        }
        if (const auto handed = campService(hop.warp.to))
        {
            return *handed;
        }
        if (ex->from == 157 || ex->from == 242)
        {
            const float yLo = ex->from == 157 ? -50.f : -1.f;
            const float yHi = ex->from == 157 ? -49.f : 1.f;
            if (PChar->loc.p.y < yLo || PChar->loc.p.y > yHi)
            {
                const float gap = PChar->loc.p.y < yLo ? yLo - PChar->loc.p.y : PChar->loc.p.y - yHi;
                // Same x/z on another floor. Pulling Y would skip the tower.
                if (gap > 2.f)
                {
                    return missHop();
                }
                PChar->loc.p.y = (yLo + yHi) * 0.5f;
                PChar->updatemask |= UPDATE_POS;
            }
            // The mesh point can sit just outside the 2x2 cuboid. x/z only; Y was walked.
            if (ex->from == 242 && (std::fabs(PChar->loc.p.x) > 1.f || PChar->loc.p.z < -35.f || PChar->loc.p.z > -33.f))
            {
                PChar->loc.p.x = exitStand.x;
                PChar->loc.p.z = exitStand.z;
                PChar->updatemask |= UPDATE_POS;
            }
            if (PChar->GetLocalVar("ZoningIn") > 0)
            {
                PChar->SetLocalVar("ZoningIn", 0);
            }
        }
        // Already inside the cuboid: onTriggerAreaEnter does not fire again. Leave after two waits.
        if (walk.ride.talked == timer::time_point{})
        {
            walk.ride.talked = tick;
        }
        else if (tick - walk.ride.talked >= kTouchWait * static_cast<int>(kServiceTries))
        {
            return missHop();
        }
        stand(PChar);
        walk.progressOn = false;
        return RouteMove::Moving;
    }

    const auto* ride = rideRow(hop);
    if (ride == nullptr)
    {
        dropPaidPlan(walk);
        return RouteMove::Moving;
    }
    if (onVoyage(*ride, zone))
    {
        if (const auto handed = campService(hop.warp.to))
        {
            return *handed;
        }
        if (!walk.ride.boarded)
        {
            walk.ride.boarded = true;
            gRideLedger.board(PChar->id, PChar->getName(), hop.warp.index, tickMs(tick));
            ShowInfoFmt("bots: {} boards the {} toward {}", PChar->getName(), ride->name, zoneLabel(static_cast<xi::ZoneId>(ride->to)));
            // The walk to the dock is over. The cap clock starts again when the ship lands.
            walk.started      = tick;
            walk.dockApproach = {};
        }
        walk.ride.phase = RidePhase::Aboard;
        walk.progressOn = false;
        stand(PChar);
        return RouteMove::Moving;
    }
    if (zone != ride->from)
    {
        dropPaidPlan(walk, "not at the dock");
        return RouteMove::Moving;
    }
    if (walk.ride.at != walk.at)
    {
        walk.ride      = RideRun{};
        walk.ride.at   = walk.at;
        walk.announced = false;
    }

    const bool needTicket = ride->gil > 0 && !hasTicket(PChar, *ride);
    // The seller's script takes the gil. The ticket is in hand on the first tick after it.
    if (!needTicket && walk.ride.phase == RidePhase::ToTicket && !std::exchange(walk.ride.fareNoted, true))
    {
        noteHopGil(PChar, sellloot::Hop::Ferry, ride->gil);
    }
    // Log only: the hourly ride funnel. In the departure zone; then the ticket in hand (bought on this visit when the
    // seller talk was sent), or a ride that needs none.
    noteRideStage(PChar, hop, needTicket ? travelplan::RideStage::Departure : travelplan::RideStage::Ticket,
                  !needTicket && walk.ride.phase == RidePhase::ToTicket);
    if (needTicket)
    {
        if (gilOf(PChar) < ride->gil + buyReserve(walk, PChar))
        {
            return giveUp(walk, PChar, "needs ferry ticket");
        }
        if (ride->npc[0] == '\0')
        {
            return missHop();
        }
        auto* npc = findNamedNpc(PChar, ride->npc);
        if (npc == nullptr)
        {
            return missHop();
        }
        const auto talkAt = placed(ride->sx, ride->sy, ride->sz);
        if (!walk.announced)
        {
            ShowInfoFmt("bots: {} walks to buy a ticket for the {} toward {}", PChar->getName(), ride->name, zoneLabel(hop.warp.to));
            walk.announced = true;
            if (walk.started == timer::time_point{})
            {
                walk.started = tick;
            }
        }
        // Lucia starts the sale only from outside the dock line. Standing on her, inside it, opens a different event.
        const bool atSeller = ride->stepIn ? distance(PChar->loc.p, talkAt, true) <= kLineStand
                                           : distance(PChar->loc.p, talkAt, true) <= kLineStand || distance(PChar->loc.p, npc->loc.p) <= kCrowd;
        if (!atSeller)
        {
            if (const auto stepped = stepToward(talkAt, kLineStand, "a ticket"))
            {
                return *stepped;
            }
            return missHop();
        }
        if (!PChar->isInEvent())
        {
            const auto turn = talkTurn();
            if (turn == Talk::Drop)
            {
                return missHop();
            }
            if (turn == Talk::Send)
            {
                walk.ride.phase = RidePhase::ToTicket;
                sendTouchTalk(*bot, *packets, npc);
            }
        }
        stand(PChar);
        walk.progressOn = false;
        return RouteMove::Moving;
    }

    // Mhaura's two boats share one boundary. Stand off it until this boat's docked window.
    // KAZHAM_RIDE: the Kazham ship's rider waits on the pier, and walks onto the deck in that window.
    const bool onDeck      = ride->need == RideNeed::Kazham && kazhamBerths(PChar);
    const bool waitOutside = onDeck ? !onDeckNow(*ride) : ride->from == 249 && !inBoardWindow(*ride);
    const auto dock        = boardPoint(*ride, PChar);
    const auto pier        = kazhamride::berthOf(ride->from).wait;
    const auto outside     = onDeck ? placed(pier.x, pier.y, pier.z) : placed(ride->sx, ride->sy, ride->sz);
    const auto hold        = waitOutside ? outside : dock;
    uint32     into        = 0;
    uint32     cycle       = 0;
    if (ride->every != 0)
    {
        const auto now = earth_time::vanadiel_timestamp();
        into           = (now - ride->offset) % ride->every;
        cycle          = now - into;
        if (walk.ride.waitCycle != cycle)
        {
            walk.ride.waitCycle    = cycle;
            walk.ride.waitedBefore = false;
            walk.ride.wasInBerth   = false;
        }
    }
    // Mhaura's waitOutside is true for the whole miss window, and the bot then walks off the berth.
    // The log still has to run, once, and only for a bot that was already waiting before departAt.
    const auto logMiss = [&]()
    {
        if (ride->every == 0 || !walk.ride.waitedBefore || PChar->requestedZoneChange)
        {
            return;
        }
        if (into < ride->departAt + 5 || into >= ride->departAt + 25 || walk.ride.missCycle == cycle)
        {
            return;
        }
        const bool boarding = PChar->isInEvent() && PChar->currentEvent != nullptr && PChar->currentEvent->eventId == ride->boardEvent;
        if (boarding)
        {
            return;
        }
        walk.ride.missCycle = cycle;
        const char* why     = "boarding did not start";
        if (PChar->isInEvent())
        {
            why = "in an event";
        }
        else if (!walk.ride.wasInBerth)
        {
            why = "not in the boarding area";
        }
        ShowInfoFmt("bots: {} missed the {} ({})", PChar->getName(), ride->name, why);
    };
    if (walk.ride.phase != RidePhase::Waiting)
    {
        if (!walk.announced || walk.ride.phase == RidePhase::ToTicket)
        {
            ShowInfoFmt("bots: {} walks to the {} toward {}", PChar->getName(), ride->name, zoneLabel(hop.warp.to));
            walk.announced = true;
            if (walk.started == timer::time_point{})
            {
                walk.started = tick;
            }
        }
        walk.ride.phase = RidePhase::ToDock;
    }
    if (distance(PChar->loc.p, hold, true) > kLineStand)
    {
        walk.ride.phase = RidePhase::ToDock;
        logMiss();
        if (const auto stepped = stepToward(hold, kLineStand, ride->name))
        {
            return *stepped;
        }
        return missHop();
    }
    if (!walk.ride.noted)
    {
        walk.ride.noted = true;
        noteRideStage(PChar, hop, travelplan::RideStage::Waiting);
        ShowInfoFmt("bots: {} waits for the {} toward {}", PChar->getName(), ride->name, zoneLabel(hop.warp.to));
    }
    walk.ride.phase = RidePhase::Waiting;
    walk.progressOn = false;
    stand(PChar);
    if (ride->every != 0 && into < ride->departAt)
    {
        walk.ride.waitedBefore = true;
    }
    // Mhaura stands off the shared berth until this boat's window. The other boat must not take them.
    bool inBerth = false;
    if (!waitOutside)
    {
        if (const auto handed = campService(hop.warp.to))
        {
            return *handed;
        }
        // CheckTriggerAreas ignores the berth for the whole wait if zone-in never cleared.
        if (PChar->GetLocalVar("ZoningIn") > 0)
        {
            PChar->SetLocalVar("ZoningIn", 0);
        }
        if (const auto box = dockBox(*ride))
        {
            inBerth = claimDock(PChar, *box);
        }
    }
    if (inBerth && ride->every != 0 && into < ride->departAt + 5)
    {
        walk.ride.wasInBerth = true;
    }
    logMiss();
    return RouteMove::Moving;
}

void rideCensus(const timer::time_point tick)
{
    // Once a minute: ride trips whose walk ended and that no plan took up again in five minutes (one line each).
    static timer::time_point nextSweep{};
    if (tick >= nextSweep)
    {
        nextSweep = tick + std::chrono::minutes(1);
        if (!gRideLedger.trips.empty())
        {
            for (const auto& drop : gRideLedger.sweep(tickMs(timer::now())))
            {
                logRideDrop(drop);
            }
        }
    }
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + std::chrono::hours(1);
    // The old prefix is kept ("rides: N planned, M boarded"). planned: trips started (the same ride in a bot's next plan
    // is the same trip). boarded: by the ride hop or on the deck. The funnel counts each trip once per stage it passed.
    const auto hour = gRideLedger.takeHour();
    ShowInfoFmt("bots: rides: {} planned, {} boarded ({} by deck); funnel: reached the departure zone {}, ticket in hand {} (bought {}), "
                "waiting at the dock {}, boarded {}, landed {}; dropped before boarding {}, plans that kept their ride {}, trips open {}",
                hour.planned, hour.boarded, hour.deck, hour.departure, hour.ticket, hour.bought, hour.waiting, hour.boarded, hour.landed, hour.dropped,
                hour.kept, gRideLedger.trips.size());
    ShowInfoFmt("bots: travel edges: {}", gEdgeCensus.take());
}

// --- chocobo rental and outpost teleporters. Prices and gates are the server scripts. ---

// One renter. raceDay 255 never starts A Chocobo Riding Game. A matching day is skipped so option 0 is a rental.
struct Stable
{
    uint16      zone{};
    uint16      to{};
    float       x{};
    float       y{};
    float       z{};
    float       lx{};
    float       ly{};
    float       lz{};
    uint16      event{};
    const char* npc{};
    uint8       level{};
    bool        premium{};
    bool        past{};
    bool        stay{};
    uint8       raceDay{255};
};

// rental_chocobo.lua chocoboInfo, and one renter script per row. Field rows stay in the zone.
constexpr Stable kStables[] = {
    { 230, 100, -8.595f, 1.548f, -101.450f, -134.940f, -62.500f, 270.874f, 599, "Camereine", 15, false, false, false, 0 },
    { 230, 100, -12.591f, 1.548f, -101.450f, -134.940f, -62.500f, 270.874f, 600, "Emoussine", 15, false, false, false, 1 },
    { 230, 100, -16.233f, 1.548f, -101.450f, -134.940f, -62.500f, 270.874f, 601, "Meuneille", 15, false, false, false, 2 },
    { 234, 107, 43.882f, 0.750f, -108.629f, 580.0f, 0.0f, -305.0f, 61, "Azette", 15, false, false, false, 0 },
    { 234, 107, 38.975f, 0.750f, -108.629f, 580.0f, 0.0f, -305.0f, 62, "Eulaphe", 15, false, false, false, 1 },
    { 234, 107, 33.998f, 0.750f, -108.625f, 580.0f, 0.0f, -305.0f, 63, "Quelle", 15, false, false, false, 2 },
    { 241, 116, 133.24f, -5.250f, -126.76f, -122.0f, -4.0f, -520.0f, 10002, "Orlaine", 15, false, false, false, 0 },
    { 241, 116, 133.24f, -5.250f, -126.76f, -122.0f, -4.0f, -520.0f, 10003, "Sariale", 15, false, false, false, 1 },
    { 241, 116, 133.24f, -5.250f, -126.76f, -122.0f, -4.0f, -520.0f, 10004, "Amimi", 15, false, false, false, 2 },
    { 244, 105, -56.308f, 7.999f, 109.080f, 486.0f, 8.0f, -160.0f, 10002, "Mairee", 20, true, false, false, 255 },
    { 245, 110, -89.6f, -0.100f, -197.4f, 340.0f, 24.0f, 608.0f, 10002, "Audee", 20, true, false, false, 255 },
    { 246, 120, -2.51f, 8.0f, -1.0f, -574.0f, 2.0f, 400.0f, 10002, "Caffie", 20, true, false, false, 255 },
    { 247, 125, 6.666f, -0.515f, -77.944f, 420.0f, 8.0f, 360.0f, 79, "Guinavie", 20, false, false, false, 255 },
    { 250, 123, -55.339f, -9.999f, -94.936f, -240.0f, 0.0f, 528.0f, 10016, "Tielleque", 20, false, false, false, 0 },
    { 252, 123, -11.309f, -0.749f, -51.162f, -456.0f, 17.0f, -348.0f, 131, "Marilleune", 20, false, false, false, 255 },
    { 48, 51, -65.309f, -1.0f, -39.585f, 610.0f, -24.0f, 356.0f, 270, "Dahaaba", 20, false, false, false, 255 },
    { 102, 102, 441.782f, 24.231f, 20.254f, 441.782f, 24.231f, 20.254f, 120, "Coumaine", 20, true, false, true, 255 },
    { 108, 108, 244.705f, 24.034f, 296.973f, 244.705f, 24.034f, 296.973f, 910, "Plaiaude", 20, true, false, true, 255 },
    { 114, 114, -55.715f, 3.949f, 232.524f, -55.715f, 3.949f, 232.524f, 6, "Eulaclaire", 20, true, false, true, 255 },
    { 117, 117, 101.591f, 39.999f, 360.898f, 101.591f, 39.999f, 360.898f, 910, "Pucotte", 20, true, false, true, 255 },
    { 124, 124, -273.301f, 0.300f, -149.800f, -273.301f, 0.300f, -149.800f, 12, "Paurelde", 20, true, false, true, 255 },
    { 51, 51, -201.0f, -11.0f, 93.0f, -201.0f, -11.0f, 93.0f, 9, "Watisa", 20, true, false, true, 255 },
    { 80, 81, 85.0f, 1.0f, -51.0f, 94.0f, -62.0f, 266.0f, 106, "Chauxnatte", 15, false, true, false, 255 },
    { 87, 88, -210.667f, 0.0f, 75.819f, 380.0f, 0.0f, 147.0f, 6, "Melina", 15, false, true, false, 255 },
    { 94, 95, -34.972f, -5.815f, 221.845f, 320.0f, -4.0f, -46.0f, 6, "Yasmina", 15, false, true, false, 255 },
    { 82, 82, -120.853f, 0.0f, -152.582f, -120.853f, 0.0f, -152.582f, 208, "Helmyre", 20, true, true, true, 255 },
    { 90, 90, 336.765f, 24.416f, -124.592f, 336.765f, 24.416f, -124.592f, 103, "Milloure", 20, true, true, true, 255 },
    { 97, 97, 312.021f, -10.921f, 28.494f, 312.021f, -10.921f, 28.494f, 106, "Lidaise", 20, true, true, true, 255 },
};

// conquest.lua outposts, and teleports.lua outpostDestinations. The names are the log line.
struct Outpost
{
    uint8       region{};
    uint8       level{};
    uint16      fee{};
    uint16      zone{};
    float       x{};
    float       y{};
    float       z{};
    const char* name{};
    const char* sandy{};
    const char* bastok{};
    const char* windy{};
    xi::KeyItem ki{xi::KeyItem::None};
};

constexpr Outpost kOutposts[] = {
    { 0, 10, 100, 100, -448.0f, -19.0f, -214.0f, "Ronfaure", "Doladepaiton_RK", "Yoshihiro_IM", "Kyanta-Pakyanta_WW", xi::KeyItem::RonfaureSupplies },
    { 1, 10, 100, 103, 144.0f, -7.0f, 104.0f, "Zulkheim", "Quanteilleron_RK", "Tsunashige_IM", "Nyata-Mobuta_WW", xi::KeyItem::ZulkheimSupplies },
    { 2, 15, 150, 104, 54.0f, 0.0f, -11.0f, "Norvallen", "Chaplion_RK", "Takamoto_IM", "Bubchu-Bibinchu_WW", xi::KeyItem::NorvallenSupplies },
    { 3, 10, 100, 106, -584.687f, 39.107f, 54.281f, "Gustaberg", "Ennigreaud_RK", "Shigezane_IM", "Kuuwari-Aori_WW", xi::KeyItem::GustabergSupplies },
    { 4, 15, 150, 109, 470.843f, 23.465f, 415.520f, "Derfland", "Mesachedeau_RK", "Souun_IM", "Mokto-Lankto_WW", xi::KeyItem::DerflandSupplies },
    { 5, 10, 100, 115, -11.322f, -13.459f, 317.696f, "Sarutabaruta", "Naguipeillont_RK", "Ryokei_IM", "Roshina-Kuleshuna_WW", xi::KeyItem::SarutabarutaSupplies },
    { 6, 10, 100, 118, -481.164f, -32.858f, 49.188f, "Kolshushu", "Bonbavour_RK", "Ishin_IM", "Ganemu-Punnemu_WW", xi::KeyItem::KolshushuSupplies },
    { 7, 15, 150, 119, -295.0f, 16.0f, 418.0f, "Aragoneu", "Chegourt_RK", "Akane_IM", "Donmo-Boronmo_WW", xi::KeyItem::AragoneuSupplies },
    { 8, 35, 350, 111, -24.351f, -60.421f, -114.215f, "Fauregandi", "Parledaire_RK", "Akane_IM", "Ryunchi-Pauchi_WW", xi::KeyItem::FauregandiSupplies },
    { 9, 40, 400, 112, 207.548f, -24.795f, -203.694f, "Valdeaunia", "Jeantelas_RK", "Kaya_IM", "Magumo-Yagimo_WW", xi::KeyItem::ValdeauniaSupplies },
    { 10, 15, 150, 126, -245.366f, -20.344f, 299.502f, "Qufim", "Pitoire_RK", "Sasa_IM", "Tsonga-Hoponga_WW", xi::KeyItem::QufimSupplies },
    { 11, 25, 250, 121, -40.079f, -0.642f, -148.785f, "Li'Telor", "Credaurion_RK", "Calliope_IM", "Ajimo-Majimo_WW", xi::KeyItem::LitelorSupplies },
    { 12, 30, 300, 114, -257.0f, 8.0f, -249.0f, "Kuzotz", "Eaulevisat_RK", "Lindgard_IM", "Variko-Njariko_WW", xi::KeyItem::KuzotzSupplies },
    { 13, 50, 500, 113, -185.0f, 7.0f, -63.0f, "Vollbow", "Salimardi_RK", "Sarmistha_IM", "Voranbo-Natanbo_WW", xi::KeyItem::VollbowSupplies },
    { 14, 25, 250, 123, -242.487f, -1.0f, -402.772f, "Elshimo Lowlands", "Zorchorevi_RK", "Mahol_IM", "Uphra-Kophra_WW", xi::KeyItem::ElshimoLowlandsSupplies },
    { 15, 35, 350, 124, 200.254f, -1.0f, -80.324f, "Elshimo Uplands", "Ilieumort_RK", "Mintoo_IM", "Etaj-Pohtaj_WW", xi::KeyItem::ElshimoUplandsSupplies },
    { 16, 70, 500, 130, 4.0f, -54.0f, -600.0f, "Tu'Lia", "", "", "", xi::KeyItem::None },
    { 18, 30, 300, 24, -542.418f, -7.124f, -53.521f, "Tavnazia", "Jemmoquel_RK", "Yoram_IM", "Teldo-Moroldo_WW", xi::KeyItem::TavnazianArchipelagoSupplies },
};

// teleports.lua outpostDestinations. The warp lands here. The guard stand above is only the supply visit.
struct OutLand
{
    uint8  region{};
    uint16 zone{};
    float  x{};
    float  y{};
    float  z{};
};

constexpr OutLand kOutLands[] = {
    { 0, 100, -437.688f, -20.255f, -219.227f }, { 1, 103, 148.231f, -7.975f, 93.479f },
    { 2, 104, 62.030f, 0.463f, -2.025f },       { 3, 106, -580.161f, 39.578f, 62.680f },
    { 4, 109, 465.820f, 23.625f, 423.164f },    { 5, 115, -17.921f, -13.335f, 318.156f },
    { 6, 118, -480.237f, -30.943f, 58.079f },   { 7, 119, -297.047f, 16.988f, 418.026f },
    { 8, 111, -18.690f, -60.048f, -109.243f },  { 9, 112, 211.210f, -24.016f, -207.338f },
    { 10, 126, -243.049f, -19.983f, 306.712f }, { 11, 121, -37.669f, 0.419f, -141.216f },
    { 12, 114, -249.983f, 7.965f, -252.976f },  { 13, 113, -176.360f, 7.624f, -63.580f },
    { 14, 123, -240.860f, -0.031f, -388.434f }, { 15, 124, 207.821f, -0.128f, -86.623f },
    { 16, 130, 4.0f, -54.0f, -600.0f },         { 18, 24, -535.861f, -7.149f, -53.628f },
};

struct Porter
{
    uint8       nation{};
    uint16      zone{};
    float       x{};
    float       y{};
    float       z{};
    uint16      event{};
    const char* npc{};
};

constexpr Porter kPorters[] = {
    { 0, 231, 111.0f, -0.199f, -6.0f, 716, "Jeanvirgaud" },
    { 1, 234, 94.457f, -0.375f, -66.161f, 581, "Conrad" },
    { 2, 240, 193.111f, -12.999f, 215.638f, 552, "Rottata" },
};

struct CityGuard
{
    uint8       nation{};
    uint16      zone{};
    float       x{};
    float       y{};
    float       z{};
    uint16      event{};
    const char* npc{};
};

constexpr CityGuard kCityGuards[] = {
    { 0, 230, -104.935f, 0.0f, -53.120f, 32762, "Aravoge_TK" },
    { 1, 234, -3.127f, -1.0f, -123.878f, 32761, "Crying_Wind_IM" },
    { 2, 241, 106.974f, -5.0f, -49.121f, 32759, "Harara_WW" },
};

std::map<uint32, uint8> gChocoWant;
std::map<uint32, uint8> gOutpostWant;

struct SupplyRun
{
    uint8             tries{};
    timer::time_point talked{};
    uint16            event{};
    uint32            option{};
    bool              armed{};
    const char*       npc{};
    timer::time_point progressAt{};
    timer::time_point progressCheck{};
    float             progressDist{};
    position_t        progressPos{};
    position_t        progressPrev{};
    bool              progressHasPrev{};
    bool              progressOn{};
};

std::map<uint32, SupplyRun>            gSupply;
std::map<uint32, timer::time_point> gDismountSent;

// A ignored Dismount is sent again after this. The walk still gives up if the bot stays mounted.
constexpr auto kDismountRetry = std::chrono::seconds(5);

auto mountYalms(const CCharEntity* PChar) -> float
{
    float speed = settings::get<uint8>("map.MOUNT_SPEED");
    if (PChar != nullptr)
    {
        speed *= 1.0f + static_cast<float>(PChar->getMod(xi::Mod::MOUNT_MOVE)) / 100.0f;
    }
    return speed * kYalmsPerSpeed;
}

auto secondsAt(const CCharEntity* PChar, const position_t& from, const position_t& to, const bool mounted) -> float
{
    const float speed = mounted ? mountYalms(PChar) : yalmsPerSecond(PChar);
    if (speed <= 0.0f)
    {
        return kZoneSeconds;
    }
    return distance(from, to, true) / speed;
}

auto raceDay() -> uint8
{
    // chocobo_riding_game.lua: floor(VanadielTime() / 3456) % 3. VanadielTime is earth seconds since the epoch.
    return static_cast<uint8>((earth_time::vanadiel_timestamp() / 3456u) % 3u);
}

auto pastReady(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && PChar->m_missionLog[5].complete[1];
}

auto chocoPrice(const uint8 level, const bool premium) -> uint32
{
    // rental_chocobo.lua getPrice with sales at 0, which is where initZone leaves the counter.
    const uint32 base = premium ? 100u : 50u;
    const uint32 mult = premium ? 2u : 1u;
    return base + static_cast<uint32>(level) * mult;
}

void noteChoco(const uint32 id)
{
    gChocoWant[id] = 1;
}

std::map<uint32, timer::time_point> gChocoHold;
std::map<uint32, timer::time_point> gOutpostHold;

auto serviceHeld(const std::map<uint32, timer::time_point>& rows, const uint32 id) -> bool
{
    const auto it = rows.find(id);
    return it != rows.end() && timer::now() < it->second;
}

void noteOutpost(const uint32 id, const uint8 region)
{
    if (serviceHeld(gOutpostHold, id) || gOutpostWant.contains(id))
    {
        return;
    }
    gOutpostWant[id] = region;
}

auto hasOutpostBit(const CCharEntity* PChar, const uint8 region) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto unlock = settings::get<uint8>("main.UNLOCK_OUTPOST_WARPS");
    if (unlock == 2)
    {
        return true;
    }
    if (unlock == 1 && region <= static_cast<uint8>(xi::Region::ElshimoUplands))
    {
        return true;
    }
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    const auto bit    = 1u << (region + 5);
    if (nation == static_cast<uint8>(xi::Nation::Sandoria))
    {
        return (PChar->teleport.outpostSandy & bit) != 0;
    }
    if (nation == static_cast<uint8>(xi::Nation::Bastok))
    {
        return (PChar->teleport.outpostBastok & bit) != 0;
    }
    if (nation == static_cast<uint8>(xi::Nation::Windurst))
    {
        return (PChar->teleport.outpostWindy & bit) != 0;
    }
    return false;
}

auto outpostFeeOf(const CCharEntity* PChar, const Outpost& row) -> uint32
{
    if (!hasOutpostBit(PChar, row.region))
    {
        return 0;
    }
    const auto nation = static_cast<xi::Nation>(PChar->profile.nation);
    if (conquest::GetRegionOwner(static_cast<xi::Region>(row.region)) == nation)
    {
        return row.fee;
    }
    return static_cast<uint32>(row.fee) * 3u;
}

auto chainHasKind(const Search& search, uint16 node, const HopKind kind) -> bool
{
    return forEachLink(search, node, [kind](const WarpLink& link) { return link.kind == kind; });
}

// OUTPOST_AFTER_HOME off: false, and the chain is not walked (the old chocobo and ferry offers stay).
auto thirdPaidHop(const Search& search, const uint16 node) -> bool
{
    if (!outpostAfterHomeOn())
    {
        return false;
    }
    return travelplan::blocksThirdPaid(true, nodeLayer1(search, node), chainHasKind(search, node, HopKind::Home),
                                        chainHasKind(search, node, HopKind::Outpost));
}

// A stay rental is a mounted child, not a link. Either one means this chain already rented.
// The second walk looks at the parent: the rental flag sits on the node the mounted line leaves.
auto chainRode(const Search& search, const uint16 node) -> bool
{
    if (chainHasKind(search, node, HopKind::Chocobo) || nodeMounted(search, node))
    {
        return true;
    }
    return walkChain(search, node, [&](const uint16 at) { return nodeMounted(search, search.prev[at]); });
}

// OUTPOST_AFTER_HOME: what the chain into this node used. home: the hop that entered the node is a Home Point warp
// (so it landed in this node's zone). other: anything else on the way that is not a zone line on foot (another warp,
// a ride, an exit, a teleporter, or a rental chocobo, link or stay).
struct ChainPaid
{
    bool home{};
    bool other{};
};

auto chainPaid(const Search& search, const uint16 node) -> ChainPaid
{
    ChainPaid out;
    if (node >= search.width)
    {
        return out;
    }
    const auto* last = linkOn(search, node);
    out.home         = last != nullptr && last->kind == HopKind::Home;
    int links        = 0;
    static_cast<void>(walkChain(search, node, [&](const uint16 at) {
        if (linkOn(search, at) != nullptr)
        {
            ++links;
        }
        return false;
    }));
    out.other = links > (out.home ? 1 : 0) || chainRode(search, node);
    return out;
}

auto pickStable(const CCharEntity* PChar, const uint16 zone) -> const Stable*
{
    const auto day   = raceDay();
    // S415 R9: relaxLine asks this for every zone line it prices. getCharVar builds a std::string key and looks it up
    // (a DB read when not cached), so inside a slice the answer is read once per char.
    bool raced = false;
    if (PChar != nullptr)
    {
        if (gSliceMemo.open && gSliceMemo.racedChar == PChar->id && gSliceMemo.raced >= 0)
        {
            raced = gSliceMemo.raced != 0;
        }
        else
        {
            raced = PChar->getCharVar("[ChocoGame]NextEntryTime") != 0;
            if (gSliceMemo.open)
            {
                gSliceMemo.racedChar = PChar->id;
                gSliceMemo.raced     = raced ? 1 : 0;
            }
        }
    }
    for (const auto& row : kStables)
    {
        if (row.zone != zone || (npcReachFixOn() && npcreach::stableCutOff(row.zone)))
        {
            continue;
        }
        if (row.raceDay == 255 || raced || row.raceDay != day)
        {
            return &row;
        }
    }
    return nullptr;
}

auto canAffordChoco(CCharEntity* PChar, const Stable& row, const uint32 already, const int32 notes) -> bool
{
    const auto price = chocoPrice(PChar->GetMLevel(), row.premium);
    if (row.past)
    {
        // Allied notes are not gil. A warp paid earlier in the chain does not spend them.
        return notes >= static_cast<int32>(price);
    }
    return gilOf(PChar) >= already + price;
}

auto chocoLegal(CCharEntity* PChar, const Stable& row) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (!charutils::hasKeyItem(PChar, xi::KeyItem::ChocoboLicense))
    {
        return false;
    }
    if (charutils::hasKeyItem(PChar, xi::KeyItem::GladiatorialWritOfSummons))
    {
        return false;
    }
    if (PChar->GetMLevel() < row.level)
    {
        return false;
    }
    if (row.past && !pastReady(PChar))
    {
        return false;
    }
    if (!zoneMountOk(static_cast<xi::ZoneId>(row.to)))
    {
        return false;
    }
    return true;
}

auto stayRentHop(const Search& search, const uint16 zone) -> std::optional<Planned>
{
    const Stable* row = nullptr;
    for (const auto& stable : kStables)
    {
        if (stable.zone == zone && stable.stay && (stable.raceDay == 255 || stable.raceDay != raceDay()))
        {
            row = &stable;
            break;
        }
    }
    if (row == nullptr)
    {
        return std::nullopt;
    }
    Planned hop;
    hop.kind         = HopKind::Chocobo;
    hop.warp.kind    = HopKind::Chocobo;
    hop.warp.spell   = row->event;
    hop.warp.gil     = chocoPrice(search.level, row->premium);
    hop.warp.option  = 0;
    hop.warp.from    = static_cast<xi::ZoneId>(row->zone);
    hop.warp.to      = static_cast<xi::ZoneId>(row->zone);
    hop.warp.stand   = placed(row->x, row->y, row->z);
    hop.warp.land    = hop.warp.stand;
    return hop;
}

void offerMount(Search& search, const uint16 fromNode, WarpLink link, const float seconds, const float cap, const float tie, const float epoch, const float rideCap)
{
    const auto before = search.links.size();
    const auto dest   = zoneIndex(link.to);
    if (dest < 0)
    {
        return;
    }
    const auto v      = search.nodes.nodeOf(static_cast<uint16>(dest), nodeLayer1(search, fromNode), link.land.y, search.nodes.tier(fromNode));
    const auto expect = search.dist[fromNode] + seconds;
    const auto spent  = search.gil[fromNode] + link.gil;
    offerSame(search, fromNode, std::move(link), seconds, cap, tie);
    if (search.links.size() == before + 1)
    {
        markMount(search, v, expect, true, epoch, rideCap, static_cast<int32>(-2 - static_cast<int32>(before)), fromNode, spent);
    }
}

// One zone line on foot. The second search counts real time.
auto footLine(const Search& search, const float planned) -> float
{
    return search.second ? spellfund::realSeconds(true, planned) : planned;
}

void relaxLine(Search& search, CCharEntity* PChar, const uint16 u, const uint16 v, const Edge& held, const uint32 ei, const bool rental, const float cap, const float tie)
{
    // zoneReach loads zones and push_backs into gEdges. held may be an element of that vector.
    const Edge edge = held;
    const bool fromMount = nodeMounted(search, u) || (rental && u == search.start);
    const bool mountDest = zoneMountOk(edge.to);
    const auto here      = u < search.entry.size() ? search.entry[u] : position_t{};
    if (!planServicesOn())
    {
        // The switch off keeps the old foot price, and a rental still cannot enter a no-mount zone.
        if (rental && !mountDest)
        {
            return;
        }
        const float foot = search.dist[u] + footLine(search, secondsAt(PChar, here, edge.origin, false) + kZoneSeconds);
        relaxNode(search, v, foot, search.gil[u], static_cast<int32>(ei), u, edge.destination, cap, tie);
        markMount(search, v, foot, false, 0.0f, 0.0f, static_cast<int32>(ei), u, search.gil[u]);
        return;
    }
    if (fromMount && !mountDest)
    {
        // A rental is not ridden across this line. Dismount, then walk it.
        const float foot = search.dist[u] + footLine(search, 2.0f + secondsAt(PChar, here, edge.origin, false) + kZoneSeconds);
        relaxNode(search, v, foot, search.gil[u], static_cast<int32>(ei), u, edge.destination, cap, tie);
        markMount(search, v, foot, false, 0.0f, 0.0f, static_cast<int32>(ei), u, search.gil[u]);
        return;
    }
    if (fromMount && mountDest)
    {
        const float epoch = u < search.mountEpoch.size() ? search.mountEpoch[u] : 0.0f;
        const float allow = u < search.mountCap.size() ? search.mountCap[u] : 0.0f;
        const float next  = search.dist[u] + secondsAt(PChar, here, edge.origin, true) + kZoneSeconds;
        if (next <= epoch + allow)
        {
            relaxNode(search, v, next, search.gil[u], static_cast<int32>(ei), u, edge.destination, cap, tie);
            markMount(search, v, next, true, epoch, allow, static_cast<int32>(ei), u, search.gil[u]);
            return;
        }
        const float foot = search.dist[u] + footLine(search, 2.0f + secondsAt(PChar, here, edge.origin, false) + kZoneSeconds);
        relaxNode(search, v, foot, search.gil[u], static_cast<int32>(ei), u, edge.destination, cap, tie);
        markMount(search, v, foot, false, 0.0f, 0.0f, static_cast<int32>(ei), u, search.gil[u]);
        return;
    }

    const float foot = search.dist[u] + footLine(search, secondsAt(PChar, here, edge.origin, false) + kZoneSeconds);
    relaxNode(search, v, foot, search.gil[u], static_cast<int32>(ei), u, edge.destination, cap, tie);
    markMount(search, v, foot, false, 0.0f, 0.0f, static_cast<int32>(ei), u, search.gil[u]);

    // The foot line above stays. A stay rental after Home Point and the outpost would be a third paid hop.
    if (thirdPaidHop(search, u))
    {
        return;
    }

    const auto* stable = pickStable(PChar, nodeZone(search, u));
    if (PChar == nullptr || stable == nullptr || !stable->stay || !mountDest || !planServicesOn() || chainRode(search, u) ||
        !offerMenuService(MenuService::Chocobo, serviceHeld(gChocoHold, PChar->id), false))
    {
        return;
    }
    if (!chocoLegal(PChar, *stable) || !canAffordChoco(PChar, *stable, search.gil[u] + search.fund.reserve, search.notes))
    {
        if (!search.chocoboNoted && PChar->GetMLevel() >= 20 && !charutils::hasKeyItem(PChar, xi::KeyItem::ChocoboLicense) &&
            !charutils::hasKeyItem(PChar, xi::KeyItem::GladiatorialWritOfSummons) &&
            charutils::getQuestStatus(PChar, 3, 4) != 2)
        {
            const auto from = static_cast<xi::ZoneId>(nodeZone(search, u));
            const auto goal = static_cast<xi::ZoneId>(search.goal);
            const auto hereHops = zoneReach(from, goal);
            const auto rideHops = zoneReach(static_cast<xi::ZoneId>(stable->to), goal);
            if (stable->to == search.goal || (rideHops && (!hereHops || rideHops->hops < hereHops->hops)))
            {
                search.chocoboNoted = true;
                noteChoco(PChar->id);
            }
        }
        return;
    }
    const auto stand = placed(stable->x, stable->y, stable->z);
    const auto rent  = secondsAt(PChar, here, stand, false) + kZoneSeconds;
    const auto ride  = secondsAt(PChar, stand, edge.origin, true);
    const auto next  = search.dist[u] + rent + ride + kZoneSeconds;
    const auto price = stable->past ? 0u : chocoPrice(PChar->GetMLevel(), stable->premium);
    const auto spent = search.gil[u] + price;
    if (leavesOut(search, HopKind::Chocobo, price, u))
    {
        return;
    }
    noteEdgeOffer(search, HopKind::Chocobo); // a stay rental is priced into the line, not offered as a link
    relaxNode(search, v, next, spent, static_cast<int32>(ei), u, edge.destination, cap, tie);
    markMount(search, v, next, true, search.dist[u] + rent, rideSeconds(PChar), static_cast<int32>(ei), u, spent);
}

void considerServices(Search& search, CCharEntity* PChar, const uint16 node, const bool rental, const float cap, const float tie, const std::string_view what)
{
    if (!planServicesOn() || PChar == nullptr || node >= search.width)
    {
        return;
    }
    const auto zone        = nodeZone(search, node);
    const bool chocoboHeld = serviceHeld(gChocoHold, PChar->id);
    const bool outpostHeld = serviceHeld(gOutpostHold, PChar->id);
    if (zone >= MAX_ZONEID || nodeMounted(search, node) || rental)
    {
        // Already up. A second rental is not a player path.
    }
    else if (!chainRode(search, node) && offerMenuService(MenuService::Chocobo, chocoboHeld, outpostHeld) && !thirdPaidHop(search, node))
    {
        if (const auto* stable = pickStable(PChar, zone); stable != nullptr && !stable->stay)
        {
            const bool wanted = PChar->GetMLevel() >= 20 && !charutils::hasKeyItem(PChar, xi::KeyItem::ChocoboLicense) &&
                                !charutils::hasKeyItem(PChar, xi::KeyItem::GladiatorialWritOfSummons) &&
                                charutils::getQuestStatus(PChar, 3, 4) != 2;
            // A stable skipped because the ride lands in the past, or in a cooled road-hunt zone, is not a license refusal.
            if (!blocksPast(static_cast<xi::ZoneId>(stable->to), static_cast<xi::ZoneId>(search.goal), what) &&
                !skipRoadDeathZone(PChar, static_cast<uint16>(stable->to), search.goal, what))
            {
                if (chocoLegal(PChar, *stable) && canAffordChoco(PChar, *stable, search.gil[node] + search.fund.reserve, search.notes))
                {
                    const auto stand = placed(stable->x, stable->y, stable->z);
                    const auto walk  = secondsAt(PChar, search.entry[node], stand, false);
                    const auto epoch = search.dist[node] + walk + kZoneSeconds;
                    WarpLink   link;
                    link.kind   = HopKind::Chocobo;
                    link.spell  = stable->event;
                    link.gil    = stable->past ? 0u : chocoPrice(PChar->GetMLevel(), stable->premium);
                    link.option = 0;
                    link.from   = static_cast<xi::ZoneId>(stable->zone);
                    link.to     = static_cast<xi::ZoneId>(stable->to);
                    link.stand  = stand;
                    link.land   = placed(stable->lx, stable->ly, stable->lz);
                    if (!leavesOut(search, HopKind::Chocobo, link.gil, node))
                    {
                        offerMount(search, node, std::move(link), walk + kZoneSeconds, cap, tie, epoch, rideSeconds(PChar));
                    }
                }
                else if (wanted && !search.chocoboNoted)
                {
                    const auto from     = static_cast<xi::ZoneId>(zone);
                    const auto goal     = static_cast<xi::ZoneId>(search.goal);
                    const auto hereHops = zoneReach(from, goal);
                    const auto rideHops = zoneReach(static_cast<xi::ZoneId>(stable->to), goal);
                    if (stable->to == search.goal || (rideHops && (!hereHops || rideHops->hops < hereHops->hops)))
                    {
                        search.chocoboNoted = true;
                        noteChoco(PChar->id);
                    }
                }
            }
        }
    }

    const bool layer1 = nodeLayer1(search, node);
    // OUTPOST_AFTER_HOME off: a node after a paid warp never offers the teleporter (the old rule, decided first).
    const bool afterHome = layer1 && outpostAfterHomeOn();
    if ((layer1 && !afterHome) || chainHasKind(search, node, HopKind::Outpost))
    {
        return;
    }
    // Held after guardWalk gives up. The plan drop bumps the stall leg, so offering this
    // teleporter again would install it at hop 0 and start the walk over every tick.
    if (!offerMenuService(MenuService::Outpost, chocoboHeld, outpostHeld))
    {
        return;
    }
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    const Porter* porter = nullptr;
    for (const auto& row : kPorters)
    {
        if (row.nation == nation && row.zone == zone)
        {
            porter = &row;
            break;
        }
    }
    if (porter == nullptr)
    {
        return;
    }
    // OUTPOST_AFTER_HOME (bot_travel_plan.h outpostFromNode): this node is the porter zone after a paid warp. The
    // teleporter is offered only when that warp is a Home Point warp into this zone and it is the chain's only paid
    // hop. The fee check below adds the teleporter's fee to what the chain already spent, so both are paid.
    if (layer1)
    {
        const auto paid = chainPaid(search, node);
        if (!travelplan::outpostFromNode(1, paid.home, paid.other, afterHome))
        {
            return;
        }
    }
    const auto stand = placed(porter->x, porter->y, porter->z);
    const auto walk  = secondsAt(PChar, search.entry[node], stand, false);
    for (const auto& row : kOutposts)
    {
        const OutLand* land = nullptr;
        for (const auto& at : kOutLands)
        {
            if (at.region == row.region)
            {
                land = &at;
                break;
            }
        }
        if (land == nullptr || land->zone == zone)
        {
            continue;
        }
        if (blocksPast(static_cast<xi::ZoneId>(land->zone), static_cast<xi::ZoneId>(search.goal), what))
        {
            continue;
        }
        if (PChar->GetMLevel() < row.level)
        {
            continue;
        }
        if (!hasOutpostBit(PChar, row.region))
        {
            const auto owner = conquest::GetRegionOwner(static_cast<xi::Region>(row.region));
            const bool owns  = owner == static_cast<xi::Nation>(nation);
            const bool cop   = row.region != 18 || PChar->m_missionLog[6].current > 358;
            // The supply-quest want stays a layer-0 note, as before: OUTPOST_AFTER_HOME only adds the hop.
            if (!layer1 && !search.outpostNoted && owns && cop && row.ki != xi::KeyItem::None && gilOf(PChar) >= row.fee)
            {
                const auto from = static_cast<xi::ZoneId>(zone);
                const auto goal = static_cast<xi::ZoneId>(search.goal);
                const auto hereHops = zoneReach(from, goal);
                const auto warpHops = zoneReach(static_cast<xi::ZoneId>(land->zone), goal);
                if (land->zone == search.goal || (warpHops && (!hereHops || warpHops->hops < hereHops->hops)))
                {
                    search.outpostNoted = true;
                    noteOutpost(PChar->id, row.region);
                }
            }
            continue;
        }
        const auto fee = outpostFeeOf(PChar, row);
        if (gilOf(PChar) < search.gil[node] + fee + search.fund.reserve)
        {
            continue;
        }
        if (rental && !zoneMountOk(static_cast<xi::ZoneId>(land->zone)))
        {
            continue;
        }
        if (skipRoadDeathZone(PChar, static_cast<uint16>(land->zone), search.goal, what))
        {
            continue;
        }
        if (leavesOut(search, HopKind::Outpost, fee, node))
        {
            continue;
        }
        WarpLink link;
        link.kind   = HopKind::Outpost;
        link.spell  = porter->event;
        link.gil    = fee;
        link.option = static_cast<uint32>(row.region) + 5u;
        link.index  = row.region;
        link.from   = static_cast<xi::ZoneId>(zone);
        link.to     = static_cast<xi::ZoneId>(land->zone);
        link.stand  = stand;
        link.land   = placed(land->x, land->y, land->z);
        if (search.warps)
        {
            offerWarp(search, node, std::move(link), walk + kZoneSeconds, cap, tie);
        }
        else
        {
            offerSame(search, node, std::move(link), walk + kZoneSeconds, cap, tie);
        }
    }
}

void sendDismount(Bot& bot, PacketSystem& packets)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Dismount;
    send(bot, packets, *packet);
}

void dismountOnce(CCharEntity* PChar, Bot* bot, PacketSystem* packets, const char* why, const timer::time_point tick)
{
    if (!moveServicesOn() || PChar == nullptr || bot == nullptr || packets == nullptr || why == nullptr || !rentalChocobo(PChar) || !PChar->isMounted())
    {
        return;
    }
    const auto it = gDismountSent.find(PChar->id);
    if (it != gDismountSent.end() && tick - it->second < kDismountRetry)
    {
        return;
    }
    const bool first = it == gDismountSent.end();
    gDismountSent[PChar->id] = tick;
    sendDismount(*bot, *packets);
    if (first)
    {
        ShowInfoFmt("bots: {} dismounts ({})", PChar->getName(), why);
    }
}

const Outpost* outpostRow(const uint8 region)
{
    for (const auto& row : kOutposts)
    {
        if (row.region == region)
        {
            return &row;
        }
    }
    return nullptr;
}

const char* guardName(const Outpost& row, const uint8 nation)
{
    if (nation == static_cast<uint8>(xi::Nation::Bastok))
    {
        return row.bastok;
    }
    if (nation == static_cast<uint8>(xi::Nation::Windurst))
    {
        return row.windy;
    }
    return row.sandy;
}

uint16 guardEvent(const uint8 nation)
{
    if (nation == static_cast<uint8>(xi::Nation::Bastok))
    {
        return 32761;
    }
    if (nation == static_cast<uint8>(xi::Nation::Windurst))
    {
        return 32759;
    }
    return 32763;
}

void holdService(uint32 id, HopKind kind, timer::time_point tick);

auto runMenuHop(Walk& walk, CCharEntity* PChar, Bot* bot, PacketSystem* packets, const Planned& hop, const timer::time_point tick, const char* what) -> RouteMove
{
    if (bot == nullptr || packets == nullptr)
    {
        return failRoute(PChar->id, PChar->getName(), "no path");
    }
    const char* npcName = nullptr;
    if (hop.kind == HopKind::Chocobo)
    {
        if (const auto* stable = pickStable(PChar, static_cast<uint16>(hop.warp.from)))
        {
            npcName = stable->npc;
        }
    }
    else if (hop.kind == HopKind::Outpost)
    {
        const auto nation = static_cast<uint8>(PChar->profile.nation);
        for (const auto& porter : kPorters)
        {
            if (porter.nation == nation)
            {
                npcName = porter.npc;
                break;
            }
        }
    }
    if (walk.ride.at != walk.at)
    {
        walk.ride       = RideRun{};
        walk.ride.at    = walk.at;
        walk.warp.phase = WarpPhase::Idle;
        walk.warp.sent  = {};
    }
    if (npcName == nullptr || npcName[0] == '\0')
    {
        holdService(PChar->id, hop.kind, tick);
        dropPaidPlan(walk);
        return RouteMove::Moving;
    }
    auto* npc = findNamedNpc(PChar, npcName);
    if (npc == nullptr)
    {
        // The stall leg bumps when the plan drops. Hold first, or the next search installs this hop at 0.
        holdService(PChar->id, hop.kind, tick);
        dropPaidPlan(walk);
        return RouteMove::Moving;
    }
    const auto stand = npc->loc.p;
    if (distance(PChar->loc.p, stand) > kCrowd)
    {
        if (progressStalled(walk, PChar, stand, tick))
        {
            return doFallback(walk, PChar, "no progress");
        }
        const auto goal = guardWalk(PChar, stand, kLineStand, tick, what);
        if (goal.take == WalkTake::Stop)
        {
            holdService(PChar->id, hop.kind, tick);
            dropPaidPlan(walk);
            return RouteMove::Moving;
        }
        moveToward(PChar, goal.point, goal.stop, tick);
        return RouteMove::Moving;
    }
    if (!PChar->isInEvent())
    {
        const bool due = walk.warp.sent == timer::time_point{} || tick - walk.warp.sent >= kTouchWait;
        if (!due)
        {
            bots::stand(PChar);
            walk.progressOn = false;
            return RouteMove::Moving;
        }
        const auto reserve = buyReserve(walk, PChar);
        if (walk.ride.tries >= kServiceTries || (reserve != 0 && gilOf(PChar) < reserve + hop.warp.gil))
        {
            holdService(PChar->id, hop.kind, tick);
            dropPaidPlan(walk);
            return RouteMove::Moving;
        }
        ++walk.ride.tries;
        walk.warp.sent   = tick;
        walk.warp.phase  = WarpPhase::Menu;
        walk.warp.at     = walk.at;
        sendTouchTalk(*bot, *packets, npc);
    }
    bots::stand(PChar);
    walk.progressOn = false;
    return RouteMove::Moving;
}

void holdService(const uint32 id, const HopKind kind, const timer::time_point tick)
{
    auto& rows = kind == HopKind::Chocobo ? gChocoHold : gOutpostHold;
    rows[id]   = tick + std::chrono::minutes(10);
}

void noteServiceLand(CCharEntity* PChar, const Planned& hop)
{
    if (PChar == nullptr)
    {
        return;
    }
    noteHopGil(PChar, hop.kind == HopKind::Chocobo ? sellloot::Hop::Chocobo : sellloot::Hop::Outpost, hop.warp.gil);
    if (hop.kind == HopKind::Chocobo)
    {
        ShowInfoFmt("bots: {} rents a chocobo at {}", PChar->getName(), zoneLabel(hop.warp.from));
        return;
    }
    if (hop.kind == HopKind::Outpost)
    {
        const auto* row = outpostRow(static_cast<uint8>(hop.warp.index));
        ShowInfoFmt("bots: {} takes the {} teleporter", PChar->getName(), row != nullptr ? row->name : "outpost");
    }
}

auto failSupply(const uint32 id) -> RouteMove
{
    gSupply.erase(id);
    gOutpostWant.erase(id);
    gOutpostHold[id] = timer::now() + std::chrono::minutes(10);
    return RouteMove::Failed;
}

auto serviceGiveUp() -> std::chrono::seconds
{
    const auto seconds = moveFallbackSeconds();
    return std::chrono::seconds(seconds > 0 ? seconds : 60);
}

// The same clock as progressStalled. MOVE_FALLBACK_SECONDS 0 still gives up, so this walk cannot own the tick forever.
auto supplyStalled(SupplyRun& run, CCharEntity* PChar, const position_t& target, const timer::time_point tick) -> bool
{
    if (PChar == nullptr)
    {
        return true;
    }
    if (!run.progressOn)
    {
        run.progressOn    = true;
        run.progressAt    = tick;
        run.progressCheck = tick;
        run.progressDist  = distance(PChar->loc.p, target, true);
        run.progressPos   = PChar->loc.p;
        run.progressHasPrev = false;
        return false;
    }
    if (tick - run.progressCheck < std::chrono::seconds(1))
    {
        return false;
    }
    run.progressCheck = tick;
    const auto dist   = distance(PChar->loc.p, target, true);
    if (dist <= 5.0f || run.progressDist - dist >= 5.0f || walkedOn(PChar->loc.p, run.progressPos, run.progressPrev, run.progressHasPrev))
    {
        run.progressAt      = tick;
        run.progressDist    = std::min(run.progressDist, dist);
        run.progressPrev    = run.progressPos;
        run.progressHasPrev = true;
        run.progressPos     = PChar->loc.p;
        return false;
    }
    return tick - run.progressAt >= serviceGiveUp();
}

auto walkSupplyNpc(CCharEntity* PChar, Bot* bot, PacketSystem* packets, const timer::time_point tick, const uint16 zone, const char* npcName, const uint16 event, const uint32 option) -> RouteMove
{
    if (PChar->getZone() != static_cast<xi::ZoneId>(zone))
    {
        const auto step = routeToZone(PChar, static_cast<xi::ZoneId>(zone), tick, "mission", bot, packets);
        if (step == RouteMove::Failed)
        {
            return failSupply(PChar->id);
        }
        if (step != RouteMove::Arrived)
        {
            return RouteMove::Moving;
        }
    }
    if (npcName == nullptr || npcName[0] == '\0')
    {
        return failSupply(PChar->id);
    }
    auto* npc = findNamedNpc(PChar, npcName);
    if (npc == nullptr)
    {
        return failSupply(PChar->id);
    }
    auto& run = gSupply[PChar->id];
    if (run.npc != npcName)
    {
        run.npc        = npcName;
        run.progressOn = false;
    }
    if (distance(PChar->loc.p, npc->loc.p) > kCrowd)
    {
        const auto standAt = npc->loc.p;
        if (supplyStalled(run, PChar, standAt, tick))
        {
            return failSupply(PChar->id);
        }
        const auto goal = guardWalk(PChar, standAt, kLineStand, tick, "mission");
        if (goal.take == WalkTake::Stop)
        {
            return failSupply(PChar->id);
        }
        moveToward(PChar, goal.point, goal.stop, tick);
        return RouteMove::Moving;
    }
    run.progressOn = false;
    if (run.armed && (run.event != event || run.option != option))
    {
        run.tries  = 0;
        run.talked = {};
        run.armed  = false;
    }
    if (PChar->isInEvent())
    {
        run.armed  = true;
        run.event  = event;
        run.option = option;
        stand(PChar);
        return RouteMove::Moving;
    }
    if (run.talked != timer::time_point{} && tick - run.talked < kTouchWait)
    {
        stand(PChar);
        return RouteMove::Moving;
    }
    if (run.tries >= kServiceTries)
    {
        return failSupply(PChar->id);
    }
    ++run.tries;
    run.talked = tick;
    run.armed  = true;
    run.event  = event;
    run.option = option;
    sendTouchTalk(*bot, *packets, npc);
    stand(PChar);
    return RouteMove::Moving;
}

// One line per stand: the clock's start (progressAt) names the stand. A later stall at the
// same line, after the bot moved again, logs again.
// S415 R1: the line also names what the test server needs to judge the line from the log alone: the line id, the zone pair,
// where the bot stands, the trigger box (origin, scale), the flat distance and height to the origin (the bot cross
// needs flat <= 40), the snapped stand and its own flat distance to the origin, which branch was walking (mode:
// "stand" = guardWalk to the stand, "step-on" = past the stand toward the line, "no stand" = the mesh gave no stand
// and the bot walks the origin), and the last path result (pathDebug).
void logPartyStall(Walk& walk, CCharEntity* PChar, const Edge& hop, const std::string_view mode)
{
    if (PChar == nullptr || !partyWalkLabel(walk.tripWhat))
    {
        return;
    }
    if (stallLog(true, walk.stallNotedAt == walk.progressAt))
    {
        walk.stallNotedAt = walk.progressAt;
        const auto& at    = PChar->loc.p;
        const auto  flat  = distance(at, hop.origin, true);
        const auto  dy    = at.y - hop.origin.y;
        std::string stand = "none";
        // S415 R2: a None judged from far, and what the far walk planned (bot_stall.h FarRoute).
        if (walk.meshSet && !walk.meshOk && walk.meshFar)
        {
            const bool planned = walk.farLine == walk.meshLine && walk.farHop == walk.at && walk.farPlanAt != timer::time_point{};
            // S415 R4: a chained partial names its link ("partial link 2"); a partial that ended the chain "partial final".
            std::string chain;
            if (planned && walk.farKind == FarRoute::Partial)
            {
                chain = walk.farChainOn ? fmt::format(" link {}", walk.farChain) : std::string(" final");
            }
            stand = fmt::format("none (judged far, route {}{})", planned ? farRouteLabel(walk.farKind) : "unplanned", chain);
        }
        if (walk.meshSet && walk.meshOk)
        {
            stand = fmt::format("{:.1f},{:.1f},{:.1f} (flat {:.1f}{})", walk.meshAt.x, walk.meshAt.y, walk.meshAt.z, distance(walk.meshAt, hop.origin, true),
                                walk.meshFar ? ", snapped far" : "");
        }
        ShowInfoFmt("bots: {} stalled at {} ({}, {}s) line {} {}->{} pos {:.1f},{:.1f},{:.1f} origin {:.1f},{:.1f},{:.1f} rect {:.1f}x{:.1f} flat {:.1f} dy {:.1f} "
                    "stand {} mode {} path {}",
                    PChar->getName(), hop.tag, walk.tripWhat, stallSeconds(walk), hop.lineId, static_cast<uint16>(hop.from), static_cast<uint16>(hop.to), at.x, at.y,
                    at.z, hop.origin.x, hop.origin.y, hop.origin.z, hop.scaleX, hop.scaleZ, flat, dy, stand, mode, pathDebug(PChar->id));
        noteWalkTrouble(PChar->id, timer::now());
    }
}

// WALKS2 C (UNBLOCK_GRANTS): the walk to a dead line gave up (Konschtat z304 -> Valkurm: the mesh ends 1100 yalms short
// of it, most of the time). Called at every give-up exit of the line walk: the two no-progress stalls, guardWalk's Stop
// and the "no path" exit. A bot that walked to the end of what the mesh allows (bot_stall.h deadEndReached) is moved to
// the line's landing by travel(), and the next call plans on from Valkurm.
// - Zoning: crossed (TravelResult::Moved, a queued handoff to another map process included), logged.
// - Moving: travel() refused (a zone-loop hold, a priced bazaar): the 5 s fallback hold runs and the next give-up tick
//   tries again, for kDeadRefusedMs. No line penalty and no fallback meanwhile.
// - nullopt: not that line, grants off, the bot has not walked there, or the refusals ran out: handled as before.
// The plan is dropped only after travel() has moved the bot (doFallback and the R52 warp drop theirs before travelHop):
// a refused crossing must leave the hop as it is for the retry.
auto deadLineCross(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex, const timer::time_point tick, const bool standReached,
                   const bool guardStuck) -> std::optional<RouteMove>
{
    if (PChar == nullptr || !partylocal::deadLineWarps(unblockGrantsOn(), static_cast<uint16>(hop.from), hop.tag, hop.lineId) || !spotSet(hop.destination))
    {
        return std::nullopt;
    }
    const float  flat = distance(PChar->loc.p, hop.origin, true);
    DeadEndFacts facts;
    facts.nearLine     = flat <= kMeshResnapFar;
    facts.standReached = standReached;
    facts.farFinal     = walk.farLine == lineIndex && walk.farHop == walk.at && walk.farPlanAt != timer::time_point{} && walk.farKind == FarRoute::Partial &&
                         !walk.farChainOn && !walk.farRoute.empty();
    facts.toFarEnd     = facts.farFinal ? distance(PChar->loc.p, walk.farRoute.back(), true) : -1.0f;
    facts.guardStuck   = guardStuck;
    facts.gained       = walk.hopFromFlat >= 0.0f ? walk.hopFromFlat - flat : 0.0f;
    if (!deadEndReached(facts))
    {
        return std::nullopt;
    }
    const auto to     = hop.to;
    const auto land   = hop.destination;
    const auto result = [&]
    {
        const DeadLineCrossScope crossing;
        return travel(PChar, to, land, tripLiteral(walk.tripWhat));
    }();
    if (result != TravelResult::Moved && walk.deadRefusedMs == 0)
    {
        // fix65: the first refusal of a dead-line crossing per wait, with travel()'s reason (bots.h TravelResult).
        // 41.5.63/.64: every farm walk at z304 waited ~2 min after a refusal, then farmstalled; subjob walks crossed.
        ShowInfoFmt("bots: {} dead line {} refused ({}, trip {})", PChar->getName(), hop.tag, static_cast<int>(result), walk.tripWhat);
    }
    if (result == TravelResult::Moved)
    {
        gCityStuck.erase(PChar->id);
        walk.deadRefusedMs = 0;
        dropPaidPlan(walk);
        ShowInfoFmt("bots: {} warped to {} (unblock: {})", PChar->getName(), zoneLabel(to),
                    partylocal::deadLineWhy(static_cast<uint16>(hop.from), hop.tag, hop.lineId));
        return RouteMove::Zoning;
    }
    if (deadRefusedStep(walk.deadRefusedMs, std::max<std::int64_t>(1, tickMs(tick))) == DeadRefused::Wait)
    {
        walk.holdFallback = tick + std::chrono::seconds(5);
        walk.holdZone     = PChar->getZone();
        return RouteMove::Moving;
    }
    return std::nullopt;
}

// S415 R12: one stall (the 60 s clock on a line hop, any trip) toward the line's learned planner penalty
// (bot_stall.h LineStall). Counted once per stall window, like the "stalled at" line.
// Line: "bots: zone line <tag> <id> <from>-><to> penalised (<k> stalls, +<s>s; <n> counted, last <bot> (<trip>))".
void noteLineStall(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex, const timer::time_point tick)
{
    if (PChar == nullptr || walk.lineStallAt == walk.progressAt)
    {
        return;
    }
    walk.lineStallAt = walk.progressAt;
    const auto nowMs = tickMs(tick);
    auto&      row   = gLineStalls[lineIndex];
    const auto score = lineStallAdd(row, nowMs);
    const auto pen   = lineStallPenalty(score);
    if (roadpen::feedsPartyRow(partyCampRoadFixOn(), walk.tripWhat))
    {
        lineStallAdd(gPartyLineStalls[lineIndex], nowMs); // PARTY_CAMP_ROAD_FIX: the camp pick's row
    }
    if (lineStallLogDue(row, pen, nowMs))
    {
        row.loggedPen = pen;
        row.loggedMs  = nowMs;
        ShowInfoFmt("bots: zone line {} {} {}->{} penalised ({:.1f} stalls, +{:.0f}s; {} counted, last {} ({}))", hop.tag, hop.lineId,
                    static_cast<uint16>(hop.from), static_cast<uint16>(hop.to), score, pen, row.stalls, PChar->getName(), walk.tripWhat);
    }
}

// S415 R12: a walk that crossed a line pays back part of its stall score.
void noteLineCross(const std::string_view tripWhat, const uint32 lineIndex, const timer::time_point tick)
{
    // PARTY_CAMP_ROAD_FIX: only a party-type walk that crossed pays the party row back. Without one the row decays.
    if (roadpen::paysPartyRow(partyCampRoadFixOn(), tripWhat))
    {
        if (const auto party = gPartyLineStalls.find(lineIndex); party != gPartyLineStalls.end() && lineStallCross(party->second, tickMs(tick)) <= kLineStallForget)
        {
            gPartyLineStalls.erase(party);
        }
    }
    const auto it = gLineStalls.find(lineIndex);
    if (it == gLineStalls.end())
    {
        return;
    }
    if (lineStallCross(it->second, tickMs(tick)) <= kLineStallForget)
    {
        gLineStalls.erase(it);
    }
}

// S415 R1: a party walk that stalled at a line takes another line to the same zone once per trip before the
// walk fails (a shop or citizen already did, through anotherExit). The stalled line is blocked for this walk.
auto partyStallRetry(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex) -> bool
{
    // An escape walk's next line may lead into any zone, not the same one: no retry there.
    // FARM_WALK_FIX: a farm walk gets this same one retry.
    const bool stalls = walkStallArms(farmWalkFixOn(), walk.tripWhat, 1);
    if (PChar == nullptr || walk.escaped || !stallRetryOk(stalls, walk.stallRetried, true))
    {
        return false;
    }
    if (!stallRetryOk(true, false, takeNextLine(walk, PChar, hop, lineIndex)))
    {
        return false;
    }
    walk.stallRetried = true;
    walk.progressOn   = false;
    const auto& next  = walk.at < walk.hops.size() && walk.hops[walk.at].line < gEdges.size() ? gEdges[walk.hops[walk.at].line] : hop;
    ShowInfoFmt("bots: {} stalled at {} ({}): tries zone line {} toward {}", PChar->getName(), hop.tag, walk.tripWhat, next.tag, zoneLabel(next.to));
    return true;
}

// Joined far route, and the bot is still where that plan started. Empty route: not a pocket.
auto farmRoutePocket(const Walk& walk, const CCharEntity* PChar, const uint32 lineIndex) -> bool
{
    if (PChar == nullptr || walk.farRoute.empty())
    {
        return false;
    }
    const bool joined = walk.farKind == FarRoute::Joined && walk.farLine == lineIndex && walk.farHop == walk.at;
    return farmJoinPocket(farmWalkFixOn(), walk.tripWhat == "farm", joined, distance(PChar->loc.p, walk.farRoute.front(), true));
}

// FARM_WALK_FIX. A farm walk whose no-progress clock fired on a dead line that warps (UNBLOCK_GRANTS, incl. FRESH_START)
// is crossed, as a party walk is. 41.5.62: every farm walk to Konschtat z304 stood in the -6,-25.7,-206 pocket about 3 min,
// then farmstall failed and banned it (27/h), because deadEndReached never saw a far-final route for those walks.
// Passed as deadLineCross's standReached, so there is one call (one refused-travel wait) per stall tick. Only in the
// line's recorded pocket (partylocal::atDeadPocket): a bot stuck on a rock just inside the zone is not crossed.
// 41.5.63: the first form (kDeadEndGain since the hop was announced) never held for farm walks: 18 still farmstalled
// in the pocket with no crossing line, while a subjob walk from the same spot crossed 61 s later.
auto farmDeadEnd(const Walk& walk, const CCharEntity* PChar, const Edge& hop) -> bool
{
    if (!farmWalkFixOn() || walk.tripWhat != "farm" || PChar == nullptr)
    {
        return false;
    }
    return partylocal::atDeadPocket(static_cast<uint16>(hop.from), hop.tag, hop.lineId, PChar->loc.p.x, PChar->loc.p.z);
}

// FARM_WALK_FIX. One other line, then fail "no progress" and log the census line. None: not this walk.
// Fail erases the walk. The caller returns Failed and does not take the party fallback.
auto applyFarmStall(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex) -> FarmStallDone
{
    if (PChar == nullptr)
    {
        return FarmStallDone::None;
    }
    const auto act = farmStallDone(farmWalkFixOn(), walk.tripWhat == "farm", true, walk.stallRetried, true);
    if (act == FarmStallDone::None)
    {
        return FarmStallDone::None;
    }
    if (act == FarmStallDone::Retry && partyStallRetry(walk, PChar, hop, lineIndex))
    {
        return FarmStallDone::Retry;
    }
    ShowInfoFmt("bots: {} {}", PChar->getName(), farmStallLine(hop.tag, zoneLabel(PChar->getZone())));
    // routeBot is valid here (inside routeToZone, set this call). The farm runner stops with "no path" after this
    // fail; stopActivity bans this stalled line so the next pick does not walk back into the same pocket.
    if (walk.routeBot != nullptr)
    {
        // The server's line id (hop.lineId), as the ban and tagOf read it. lineIndex is gEdges' slot: 41.5.62 logged it as "via B".
        walk.routeBot->farmStallLine = hop.lineId;
    }
    failRoute(PChar->id, PChar->getName(), "no progress");
    return FarmStallDone::Fail;
}

// S415 R2 (routing fix, no switch). The far no-stand walk (see bot_stall.h FarRoute). The old walk was
// moveToward(origin): a far PathAround that the navmesh search answers with a partial path into a dead end,
// re-asked every second, so many bots stood at the same spot until the 60 s clock failed the walk.
constexpr auto        kFarReplan = std::chrono::seconds(10);
constexpr auto        kFarRetry  = std::chrono::seconds(1);  // a plan that waited on the path budget goes on after this
constexpr float       kFarResume = 30.0f; // farther than this (flat) from every route segment left: plan again
constexpr float       kFarResumeDy = 5.0f; // ...or than this above / below it (another floor of a switchback)
constexpr int         kFarMaxPlans = 6;    // far plans per hop; the 60 s clock fails a walk that makes no progress
constexpr std::size_t kFarLeg    = 48;    // CPathFind::AddPoints keeps 50 points
constexpr int         kFarChainMax  = 4;     // S415 R4: chained partial links per hop
constexpr float       kFarChainGain = 20.0f; // ...each must end this much closer (flat, to the aim) than its bar
constexpr float       kFarChainEndAt = 5.0f; // ...and counts as reached within this (flat) of its end
// S415 R10: with PATH_BUDGET_MS off, extra far searches (above one a tick) stop once this tick's far time reaches this.
constexpr int64       kFarOffTickNs  = 4'000'000;
constexpr float       kFarCacheReach = 1.0f;  // a cached route's start must be reached along the mesh to within this (flat)
constexpr float       kFarCacheReachDy = 4.0f; // bot vs cached start height (one 5-yalm cell; stacked floors are further apart)

enum class FarPath : uint8
{
    Ok,
    Miss,
    Later, // the far slice did not grant a search this tick: ask again next tick (the paid searches are kept)
};

fardeep::Hour gFarDeepHour;
int64         gFarDeepHourAt = 0;

// FAR_DEEP_SEARCH. out / partial / ok hold the server's result and are replaced only by a better one. Runs inside farPath's
// clock, so its time counts as far time.
void deepenFar(NavMesh* mesh, const position_t& from, const position_t& to, std::vector<position_t>& out, bool& partial, bool& ok)
{
    ++gFarDeepHour.searches;
    if (fardeep::enough(ok, partial, ok ? distance(out.back(), to) : 0.0f))
    {
        return;
    }
    ++gFarDeepHour.short_;
    const auto began = std::chrono::steady_clock::now();
    auto       deep  = deepFarPath(mesh, from, to);
    if (!deep)
    {
        ++gFarDeepHour.noMesh;
        return;
    }
    gFarDeepHour.noteDeep(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - began).count());
    const bool found = !deep->points.empty();
    if (!fardeep::takeDeep({ found, deep->partial, found ? distance(deep->points.back(), to, true) : 0.0f }, deep->outOfNodes,
                           { ok, partial, ok ? distance(out.back(), to, true) : 0.0f }))
    {
        return;
    }
    ++(deep->partial ? gFarDeepHour.nearer : gFarDeepHour.whole);
    out     = std::move(deep->points);
    partial = deep->partial;
    ok      = true;
}

// The hourly line. Once a tick; nothing while the switch is off.
void stepFarDeep(const timer::time_point tick)
{
    if (!farDeepOn())
    {
        gFarDeepHour   = {};
        gFarDeepHourAt = 0;
        return;
    }
    const auto now = tickMs(tick);
    if (gFarDeepHourAt == 0)
    {
        gFarDeepHourAt = now;
    }
    if (now - gFarDeepHourAt < 3'600'000)
    {
        return;
    }
    gFarDeepHourAt = now;
    ShowInfoFmt("{}", fardeep::hourLine(gFarDeepHour));
    gFarDeepHour = {};
}

// S415 R5: every far search asks the far slice (bot_path_share.h FarSlice: 1 per tick, 2 per second, round robin by
// bot, lowest priority). A granted search runs under pathbudget::FarScope, so its time stays out of the shared
// budget and the planner's window. continuing: the plan already paid a search (forward), so it goes first in line.
// mayDeepen: a plan's forward search, which FAR_DEEP_SEARCH may ask again with more nodes.
auto farPath(NavMesh* mesh, const position_t& from, const position_t& to, std::vector<position_t>& out, bool& partial, const uint32 id,
             const timer::time_point tick, const bool continuing, const bool mayDeepen = false) -> FarPath
{
    out.clear();
    partial = false;
    if (mesh == nullptr)
    {
        return FarPath::Miss;
    }
    // S415 R10: above one search a tick, a search runs only while the tick's shared path time has room.
    const bool extraRoom = pathshare::farExtraRoom(pathbudget::on, pathbudget::spentNs + pathbudget::openElapsed(), pathbudget::farTickNs, pathbudget::limitNs,
                                                   kFarOffTickNs);
    if (gFarSlice.ask(id, tickKey(tick), tickMs(tick), continuing, !pathbudget::over(), extraRoom) != pathshare::FarAsk::Run)
    {
        return FarPath::Later;
    }
    pathbudget::FarScope farScope;
    pathbudget::Charge   charge;
    tickprof::Span     span(tickprof::Part::Path);
    const auto         found = mesh->findPath(from, to, 0.0f, AvoidLinks{ false });
    bool               ok = found && !found->points.empty();
    if (ok)
    {
        out.reserve(found->points.size());
        for (const auto& point : found->points)
        {
            out.push_back(point.position);
        }
        partial = found->isPartial;
    }
    if (mayDeepen && farDeepOn())
    {
        deepenFar(mesh, from, to, out, partial, ok);
    }
    return ok ? FarPath::Ok : FarPath::Miss;
}

// The far aim: the mesh point nearest the origin within the 40-yalm cross (flat), at ANY height (S415 R3: no floor
// limit; lineMeshPoint keeps kMeshGap for the stand, but a far plan only needs a poly findPath can end on). The
// cross still uses the real origin. None: the origin itself.
auto farAimPoint(CZone* zone, const position_t& origin) -> MeshPick
{
    return asMeshPick(snapToMesh(zone, origin, MeshSnapOpt{
        .maxFlat = kLineRange,
        .flat    = true,
        .limitY  = false,
    }));
}

enum class FarPlan : uint8
{
    Done,
    Wait, // a search or a snap waited on the path budget: the plan goes on next time, nothing is paid twice
    Fail, // no navmesh
};

// FAR_PROBE. A slice id no character uses. The probe asks the far slice under it and leaves when the hour's
// searches are done, or when the switch goes off.
constexpr uint32 kFarProbeSliceId = 0xF00DF00Du;

struct FarProbeState
{
    bool       touched{};
    bool       active{};
    bool       hourSet{};
    int64      hour{};
    int        set{};
    int        step{};
    bool       aimSet{};
    bool       aimOk{};
    position_t aim{};
    bool              sawMesh{}; // this hour reached a zone that has a navmesh
    FarProbeMeshNotes meshNotes{}; // "no mesh" already logged, per row, for meshNotes.hour
    uint64            tick{};
};

FarProbeState                gFarProbe;
std::vector<FarProbeDedupe> gFarProbeSeen;

// One "partial final", once per zone, line and end (10 yalms) per hour. Reads the searches the plan already made.
void noteFarProbeFinal(const CCharEntity* PChar, const Edge& hop, const Walk::FarPending& pend, const timer::time_point tick)
{
    if (PChar == nullptr || pend.fwd.empty())
    {
        return;
    }
    const auto& end = pend.fwd.back();
    const auto  key = farProbeDedupe(static_cast<uint16>(PChar->getZone()), hop.lineId, end.x, end.y, end.z, tickMs(tick));
    std::erase_if(gFarProbeSeen, [&](const FarProbeDedupe& old) { return old.hour != key.hour; });
    if (std::find(gFarProbeSeen.begin(), gFarProbeSeen.end(), key) != gFarProbeSeen.end())
    {
        return;
    }
    gFarProbeSeen.push_back(key);
    FarProbeVec rev{};
    if (pend.revOk && !pend.rev.empty())
    {
        const auto& at = pend.rev.back();
        rev            = FarProbeVec{ at.x, at.y, at.z, true };
    }
    const auto line = farProbeFinalLine(zoneLabel(PChar->getZone()), hop.tag, FarProbeVec{ end.x, end.y, end.z, true }, rev, pend.revPartial,
                                         FarProbeVec{ pend.aim.x, pend.aim.y, pend.aim.z, true }, FarProbeVec{ hop.origin.x, hop.origin.y, hop.origin.z, true });
    ShowInfoFmt("{}", line);
}

auto roadPos(const RoadVec& at) -> position_t
{
    position_t out;
    out.x = at.x;
    out.y = at.y;
    out.z = at.z;
    return out;
}

auto roadVecOf(const position_t& at) -> RoadVec
{
    return RoadVec{ at.x, at.y, at.z };
}

// One verdict per row for this map process. A missing collision mesh is not cached: the zone may still be loading.
struct RoadGroundSlot
{
    bool              known{};
    bool              refuseLogged{};
    bool              hourSet{};
    std::int64_t      hour{};
    RoadGroundVerdict verdict{};
};

auto roadGroundSlots() -> std::vector<RoadGroundSlot>&
{
    static std::vector<RoadGroundSlot> slots(roadBridgeCount());
    return slots;
}

auto roadMeshFloor(const XiMesh* mesh, const float x, const float y, const float z) -> std::optional<float>
{
    if (mesh == nullptr)
    {
        return std::nullopt;
    }
    if (const auto hit = mesh->query(x, y, z))
    {
        return hit->y;
    }
    return std::nullopt;
}

auto ensureRoadGround(const int index) -> const RoadGroundVerdict*
{
    const auto* row = roadBridgeAt(index);
    if (row == nullptr)
    {
        return nullptr;
    }
    auto& slots = roadGroundSlots();
    if (static_cast<std::size_t>(index) >= slots.size())
    {
        return nullptr;
    }
    auto& slot = slots[static_cast<std::size_t>(index)];
    if (slot.known)
    {
        return &slot.verdict;
    }
    auto* area = zoneutils::GetZone(static_cast<xi::ZoneId>(row->zone));
    if (area == nullptr || area->xiMesh() == nullptr)
    {
        return nullptr;
    }
    const auto* mesh = area->xiMesh();
    slot.verdict     = roadGroundCheck(row->from, row->to, [&](const float x, const float y, const float z) { return roadMeshFloor(mesh, x, y, z); });
    slot.known       = true;
    return &slot.verdict;
}

// Refuse once per process. The dry-run line is once per row per hour, from the cached verdict.
void logRoadGround(const int index, const timer::time_point tick, const bool dry)
{
    const auto* row     = roadBridgeAt(index);
    const auto* verdict = ensureRoadGround(index);
    if (row == nullptr || verdict == nullptr || row->zoneName == nullptr || row->line == nullptr)
    {
        return;
    }
    auto& slot = roadGroundSlots()[static_cast<std::size_t>(index)];
    if (!verdict->ok && !slot.refuseLogged)
    {
        slot.refuseLogged = true;
        if (verdict->why == RoadGroundWhy::Step)
        {
            ShowInfoFmt("{}", roadBridgeRefusedStepLine(row->zoneName, row->line, verdict->failDy));
        }
        else
        {
            ShowInfoFmt("{}", roadBridgeRefusedFloorLine(row->zoneName, row->line, verdict->failX, verdict->failZ));
        }
    }
    if (!dry)
    {
        return;
    }
    const auto now = tickMs(tick);
    if (!roadGroundHourDue(slot.hour, slot.hourSet, now))
    {
        return;
    }
    slot.hourSet = true;
    slot.hour    = roadGroundHour(now);
    ShowInfoFmt("{}", roadBridgeDryLine(row->zoneName, row->line, verdict->haveFloor, verdict->minFloor, verdict->maxFloor, verdict->worstStep, verdict->ok));
}

void stepRoadGround(const timer::time_point tick)
{
    if (!farRoadBridgesOn())
    {
        return;
    }
    if (!zoneLocal(static_cast<xi::ZoneId>(kRoadBridgeMeriph)))
    {
        return;
    }
    const bool dry = farRoadBridgesDryRun();
    for (std::size_t i = 0; i < roadBridgeCount(); ++i)
    {
        const auto* row = roadBridgeAt(static_cast<int>(i));
        if (row == nullptr || !roadBridgeDryRun(row->zone, farViasOn()))
        {
            continue;
        }
        logRoadGround(static_cast<int>(i), tick, dry);
    }
}

auto farViaLive(const uint16 zone) -> bool
{
    return farViaZoneOn(zone, farViasOn(), farViasRolanberryOn(), farViasJugnerOn(), farViasCarpentersOn());
}

void syncFarVias(Walk& walk, const uint32 lineIndex)
{
    if (walk.viasLine == lineIndex && walk.viasHop == walk.at)
    {
        return;
    }
    walk.vias       = {};
    walk.viasLogged = -1;
    walk.viasLine   = lineIndex;
    walk.viasHop    = walk.at;
}

// One step of the latched cursor. The look below does not move it again.
auto farViaAdvanceHere(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex) -> FarViaAdvance
{
    syncFarVias(walk, lineIndex);
    if (PChar->loc.zone == nullptr || !farViaLive(static_cast<uint16>(PChar->getZone())))
    {
        return {};
    }
    const auto  zone = static_cast<uint16>(PChar->getZone());
    const auto* row  = walk.vias.joined ? farViaRowOf(walk.vias, zone, hop.tag) : farViaChooseRow(zone, hop.tag, PChar->loc.p.x, PChar->loc.p.z);
    if (row == nullptr)
    {
        return {};
    }
    return farViaAdvance(walk.vias, *row, PChar->loc.p.x, PChar->loc.p.z);
}

// The aim for the cursor this hop already latched. Switch off, no row, or not joined: the zone line.
auto farViaLookHere(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex) -> FarViaChoice
{
    syncFarVias(walk, lineIndex);
    FarViaChoice today;
    today.x    = hop.origin.x;
    today.y    = hop.origin.y;
    today.z    = hop.origin.z;
    today.seen = walk.vias.seen;
    if (PChar->loc.zone == nullptr || !farViaLive(static_cast<uint16>(PChar->getZone())))
    {
        return today;
    }
    const auto* row = farViaRowOf(walk.vias, static_cast<uint16>(PChar->getZone()), hop.tag);
    return farViaLook(row, walk.vias, hop.origin.x, hop.origin.y, hop.origin.z);
}

void logFarViaMove(CCharEntity* PChar, const Edge& hop, const FarViaAdvance& adv)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto zone = zoneLabel(PChar->getZone());
    if (adv.joined && adv.joinIndex >= 0 && adv.count > 0)
    {
        ShowInfoFmt("{}", farViaJoinLine(PChar->getName(), adv.joinIndex, adv.count));
    }
    if (adv.passed && adv.passIndex >= 0 && adv.count > 0)
    {
        if (adv.reached)
        {
            ShowInfoFmt("{}", farViaReachedLine(PChar->getName(), adv.passIndex, adv.count, zone, hop.tag));
        }
        else if (adv.byCross)
        {
            ShowInfoFmt("{}", farViaPassedLine(PChar->getName(), adv.passIndex, adv.count, zone, hop.tag));
        }
    }
    if (adv.off && adv.why != nullptr)
    {
        ShowInfoFmt("{}", farViaOffLine(PChar->getName(), adv.why));
    }
}

// Drops the route and the pending search. restart zeros the chain and the plan cap.
// A skip keeps them, and the next bar is the link's end rather than the previous aim.
void dropFarAim(Walk& walk, const bool restart)
{
    walk.farRoute.clear();
    walk.farKind     = FarRoute::None;
    walk.farLegOn    = false;
    walk.farPlanAt   = {};
    walk.farStarted  = false;
    walk.farChainOn  = false;
    walk.farPend     = {};
    walk.farPlainOn  = false;
    walk.farPlainVia = -1;
    walk.vias.aim    = -1;
    int   plans = walk.farPlans;
    int   links = walk.farChain;
    farHopDrop(plans, links, walk.farChainEnd, walk.farChainBarAt, restart);
    if (!restart)
    {
        return;
    }
    walk.farPlans = static_cast<uint8>(plans);
    walk.farChain = static_cast<uint8>(links);
}

void logFarViaAim(Walk& walk, CCharEntity* PChar, const Edge& hop, const FarViaChoice& choice)
{
    if (choice.index < 0 || walk.viasLogged == choice.index)
    {
        return;
    }
    walk.viasLogged = choice.index;
    ShowInfoFmt("{}", farViaAimLine(PChar->getName(), choice.index, choice.count, zoneLabel(PChar->getZone()), hop.tag, choice.x, choice.y, choice.z));
}

void skipFarVia(Walk& walk, CCharEntity* PChar, const Edge& hop, const int index, const int count)
{
    const auto noted = farViaNotePlan(walk.vias, index, count, true, false);
    if (noted.skip && noted.why != nullptr)
    {
        ShowInfoFmt("{}", farViaSkippedLine(PChar->getName(), index, count, zoneLabel(PChar->getZone()), hop.tag, noted.why));
    }
    if (noted.fallen && noted.offWhy != nullptr)
    {
        ShowInfoFmt("{}", farViaOffLine(PChar->getName(), noted.offWhy));
    }
    dropFarAim(walk, false);
    if (PChar != nullptr)
    {
        leaveFarSlice(PChar->id);
    }
}

// The forward search, then (partial) the search from the line back to the bot, then (both partial) one joining
// their ends. Aimed at farAimPoint, else the origin. A via row aims at the latched via. The chain and the plan
// cap restart only when that via is passed. S415 R3: the searches already made are kept on the Walk (farPend) while a later
// one waits on the budget, and the plan goes on from there after kFarRetry.
auto planFarRoute(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex, const timer::time_point tick) -> FarPlan
{
    auto* mesh = PChar->loc.zone != nullptr ? PChar->loc.zone->navMesh() : nullptr;
    if (mesh == nullptr)
    {
        walk.farPend = {};
        leaveFarSlice(PChar->id);
        return FarPlan::Fail;
    }
    auto&      pend = walk.farPend;
    const auto wait = [&]() -> FarPlan
    {
        walk.farRetryAt = tick + kFarRetry;
        return FarPlan::Wait;
    };
    // S415 R5: the far slice said not yet. Ask again next tick to keep the place in its queue (an ask is free).
    const auto queued = [&]() -> FarPlan
    {
        return FarPlan::Wait;
    };
    const uint32 id = PChar->id;
    gFarSlice.setThinkMs(thinkCadenceMs()); // S415 R6: a slow-thinking head is never dropped as stale between its asks
    gFarSlice.setWindow(pathshare::farWindow(gFarSlice.caps().maxTick, thinkCadenceMs())); // S415 R10
    // S415 R6: the plan's age runs from its last granted search (re-stamped below), and never while the bot holds an
    // ask in the far queue: queue and starve waits can not throw away a paid search or the kept aim / start snaps.
    // The age limit is also above the slice's stale time, so a slow-thinking bot's next ask still finds its plan.
    const auto replanMs = std::max<int64>(std::chrono::duration_cast<std::chrono::milliseconds>(kFarReplan).count(), gFarSlice.staleAfter());
    if ((pend.on || pend.begun) && (pend.line != lineIndex || pend.hop != walk.at ||
                                    pathshare::farPendExpired(gFarSlice.holds(id), tickMs(pend.since), tickMs(tick), replanMs)))
    {
        pend = {};
        leaveFarSlice(id);
    }
    // S415 R11: the plan starts here. The raw cell is taken now, so a plan that waits on a snap or the budget still
    // stores its route where it began (and where the next walker from here looks).
    if (!pend.on && !pend.begun)
    {
        pend.begun  = true;
        pend.line   = lineIndex;
        pend.hop    = walk.at;
        pend.since  = tick;
        pend.rawKey = pathshare::farCellKey(lineIndex, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z);
        // S415 R10: the hop's first plan takes a cached Full route for this line from this start cell, when the bot
        // can reach its start along the mesh. A replan on the same hop (the cached or searched route did not get it
        // there) always searches, as before.
        pend.firstPlan = !(walk.farLine == lineIndex && walk.farHop == walk.at && walk.farPlans > 0);
    }
    // A cached route, taken when the bot reaches its start along the mesh from start (the bot itself, or its snapped
    // start). Detour returns the end point's own y when it reaches it in x/z, so the bot's height is compared too
    // (stacked floors). looked: this cell's lookup is settled for the plan (missed, refused or taken).
    enum class CacheTake : uint8
    {
        None,
        Hit,
        Later, // the reach check waits on the path budget
    };
    const auto takeCached = [&](const std::uint64_t key, const position_t& start, bool& looked) -> CacheTake
    {
        if (looked)
        {
            return CacheTake::None;
        }
        const auto* hit = gFarCache.find(key, tickMs(tick));
        if (hit == nullptr)
        {
            looked = true;
            return CacheTake::None;
        }
        if (!pathbudget::allow())
        {
            return CacheTake::Later;
        }
        Maybe<position_t> reached;
        {
            pathbudget::Charge charge;
            reached = mesh->findFurthestValidPoint(start, hit->from);
        }
        looked = true;
        if (!(reached && distance(*reached, hit->from, true) <= kFarCacheReach && std::fabs(PChar->loc.p.y - hit->from.y) <= kFarCacheReachDy))
        {
            pend.refusedOne = true;
            return CacheTake::None;
        }
        pend.on         = true;
        pend.since      = tick;
        pend.aim        = hit->aim;
        pend.from       = hit->from;
        pend.fwd        = hit->fwd;
        pend.fwdDone    = true;
        pend.fwdOk      = true;
        pend.fwdPartial = false;
        pend.cached     = true;
        ++gFarCacheMinute.hits; // one forward far search (and its aim / start snaps) saved
        return CacheTake::Hit;
    };
    // A via leg must not take a cached route to the zone line. The line's own plan still does.
    FarViaChoice viaChoice;
    const bool   pickingVia = !pend.on;
    if (pickingVia)
    {
        viaChoice = farViaLookHere(walk, PChar, hop, lineIndex);
    }
    const bool viaLeg = pickingVia && viaChoice.aim == FarViaAim::Via;
    if (!viaLeg && !pend.on && pend.firstPlan && takeCached(pend.rawKey, PChar->loc.p, pend.rawLooked) == CacheTake::Later)
    {
        return wait();
    }
    if (!pend.on)
    {
        // findPath wants both ends on a poly (2.5 yalms). A bot standing just off the mesh (a zone-in spot) starts
        // from the nearest mesh point, the same fallback CPathFind's builder uses.
        // S415 R11: the start snap runs before the aim snap, so a hit on the snapped start's cell saves the aim snap.
        position_t from = PChar->loc.p;
        if (!mesh->validPosition(from))
        {
            const auto near = navClosest(mesh, from);
            if (near.later)
            {
                return wait();
            }
            if (near.point)
            {
                from = *near.point;
            }
        }
        // S415 R11: also the snapped start's cell, when it is another cell than the bot's own (an on-mesh walker
        // there stored its route under it).
        if (const auto snapKey = pathshare::farCellKey(lineIndex, from.x, from.y, from.z);
            !viaLeg && pend.firstPlan && snapKey != pend.rawKey && takeCached(snapKey, from, pend.snapLooked) == CacheTake::Later)
        {
            return wait();
        }
        if (!pend.on)
        {
            if (viaLeg)
            {
                position_t aim = hop.origin;
                aim.x          = viaChoice.x;
                aim.y          = viaChoice.y;
                aim.z          = viaChoice.z;
                const auto snap = farAimPoint(PChar->loc.zone, aim);
                if (snap.take == MeshTake::Later)
                {
                    return wait();
                }
                // The table point has to be the poly we search. A snap onto some other poly is no path.
                const bool onMesh = snap.take == MeshTake::Point && distance(snap.point, aim, true) <= kFarViaOnMesh;
                if (!onMesh)
                {
                    logFarViaAim(walk, PChar, hop, viaChoice);
                    skipFarVia(walk, PChar, hop, viaChoice.index, viaChoice.count);
                    return FarPlan::Done;
                }
                logFarViaAim(walk, PChar, hop, viaChoice);
                pend.on       = true;
                pend.since    = tick;
                pend.aim      = snap.point;
                pend.from     = from;
                pend.via      = true;
                pend.viaIndex = viaChoice.index;
                pend.viaSteer = true;
            }
            else
            {
                position_t aim  = hop.origin;
                const auto snap = farAimPoint(PChar->loc.zone, hop.origin);
                if (snap.take == MeshTake::Later)
                {
                    return wait();
                }
                if (snap.take == MeshTake::Point)
                {
                    aim = snap.point;
                }
                // The first plan searches: one miss (or refusal) for the plan, whatever the waits before this point.
                if (pend.firstPlan)
                {
                    ++(pend.refusedOne ? gFarCacheMinute.refused : gFarCacheMinute.misses);
                }
                pend.on       = true;
                pend.since    = tick;
                pend.aim      = aim;
                pend.from     = from;
                pend.via      = false;
                pend.viaIndex = -1;
                pend.viaSteer = pickingVia && viaChoice.steering;
            }
        }
    }
    if (!pend.fwdDone)
    {
        const auto fwdTry = farPath(mesh, pend.from, pend.aim, pend.fwd, pend.fwdPartial, id, tick, false, true);
        if (fwdTry == FarPath::Later)
        {
            return queued();
        }
        pend.fwdDone = true;
        pend.fwdOk   = fwdTry == FarPath::Ok;
        pend.since   = tick; // S415 R6: granted, so the plan's age starts again
    }
    std::vector<position_t> mid;
    bool                    midOk      = false;
    bool                    midPartial = false;
    if (!pend.fwdOk || pend.fwdPartial)
    {
        if (!pend.revDone)
        {
            const auto revTry = farPath(mesh, pend.aim, pend.from, pend.rev, pend.revPartial, id, tick, true);
            if (revTry == FarPath::Later)
            {
                return queued();
            }
            pend.revDone = true;
            pend.revOk   = revTry == FarPath::Ok;
            pend.since   = tick;
        }
        if (pend.fwdOk && pend.revOk && pend.revPartial)
        {
            const auto midTry = farPath(mesh, pend.fwd.back(), pend.rev.back(), mid, midPartial, id, tick, true);
            if (midTry == FarPath::Later)
            {
                return queued();
            }
            midOk = midTry == FarPath::Ok;
        }
    }
    const auto viaKind = farRouteKind(pend.fwdOk, pend.fwdPartial, pend.revOk, pend.revPartial, midOk, midPartial);
    // The chain and the plan cap stay for the hop. A forward pass already zeroed them. A skip does not.
    const bool sameHop   = walk.farLine == lineIndex && walk.farHop == walk.at;
    const bool samePlace = sameHop;
    // S415 R4: the chain state of the plan this one replaces (same line and hop only).
    const bool  wasLink    = samePlace && walk.farPlanAt != timer::time_point{} && walk.farKind == FarRoute::Partial && walk.farChainOn;
    const bool  linkEnded  = wasLink && !walk.farRoute.empty() && distance(PChar->loc.p, walk.farRoute.back(), true) <= kFarChainEndAt;
    const int   links      = samePlace ? walk.farChain : 0;
    const float startFlat  = distance(pend.from, pend.aim, true);
    const float bar        = farChainBar(links > 0, linkEnded, walk.farChainEnd, walk.farChainBarAt, startFlat);
    walk.farPlans   = static_cast<uint8>((samePlace ? walk.farPlans : 0) + 1);
    walk.farLine    = lineIndex;
    walk.farHop     = walk.at;
    walk.farPlanAt  = tick;
    walk.farNext    = 0;
    walk.farLegOn   = false;
    walk.farKind    = viaKind;
    walk.farRoute   = farRoutePoints(walk.farKind, pend.fwd, mid, pend.rev, pend.aim);
    // The plan's start is route point 0, so the first stretch (start -> first corner) is a real segment to resume on.
    // A plan that waited on the budget finishes after the bot has moved on: then resume on the nearest segment
    // instead of the fresh start, which would run it in a straight line from where it is now.
    if (!walk.farRoute.empty())
    {
        walk.farRoute.insert(walk.farRoute.begin(), pend.from);
    }
    // S415 R10: a cached route starts at its own first point, which the bot was checked to reach along the mesh.
    walk.farStarted = !pend.cached && distance(PChar->loc.p, pend.from, true) > 3.0f;
    walk.farChain   = static_cast<uint8>(links);
    walk.farChainOn = false;
    const auto* viaRow   = farViaRowOf(walk.vias, static_cast<uint16>(PChar->getZone()), hop.tag);
    const int   viaCount = viaRow != nullptr ? viaRow->count : 0;
    const auto  where    = farViaRouteWhere(pend.via, pend.viaIndex, viaCount, hop.tag);
    if (walk.farKind == FarRoute::Partial && !walk.farRoute.empty())
    {
        const float endFlat = distance(walk.farRoute.back(), pend.aim, true);
        if (farChainLink(links, kFarChainMax, endFlat, bar, kFarChainGain))
        {
            walk.farChainOn    = true;
            walk.farChain      = static_cast<uint8>(links + 1);
            walk.farChainEnd   = endFlat;
            walk.farChainBarAt = bar;
            ShowInfoFmt("bots: {} far route to {} ({}): partial link {} ends flat {:.1f} (bar {:.1f}) from {:.1f},{:.1f},{:.1f}", PChar->getName(), where,
                        walk.tripWhat, walk.farChain, endFlat, bar, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z);
        }
        else
        {
            ShowInfoFmt("bots: {} far route to {} ({}): partial final after {} links (ends flat {:.1f}, bar {:.1f}) at {:.1f},{:.1f},{:.1f}", PChar->getName(),
                        where, walk.tripWhat, links, endFlat, bar, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z);
            // FAR_PROBE: the plan above is unchanged. One extra line per zone, line and rounded end per hour.
            if (farProbeRuns(farProbeOn()))
            {
                noteFarProbeFinal(PChar, hop, pend, tick);
            }
        }
    }
    bool discardVia = false;
    if (pend.via && pend.viaIndex == walk.vias.cursor)
    {
        const bool none         = walk.farKind == FarRoute::None;
        const bool partialFinal = walk.farKind == FarRoute::Partial && !walk.farChainOn;
        const auto noted        = farViaNotePlan(walk.vias, pend.viaIndex, viaCount, none, partialFinal);
        if (noted.skip && noted.why != nullptr)
        {
            ShowInfoFmt("{}", farViaSkippedLine(PChar->getName(), pend.viaIndex, viaCount, zoneLabel(PChar->getZone()), hop.tag, noted.why));
        }
        if (noted.fallen && noted.offWhy != nullptr)
        {
            ShowInfoFmt("{}", farViaOffLine(PChar->getName(), noted.offWhy));
        }
        if (noted.again || noted.skip)
        {
            discardVia = true;
        }
        else
        {
            walk.vias.aim = pend.viaIndex;
        }
    }
    else if (pend.via)
    {
        discardVia = true;
    }
    if (!discardVia && !pend.via && walk.farKind == FarRoute::Partial && !walk.farChainOn && viaRow != nullptr &&
        farViaLive(viaRow->zone))
    {
        // The bot has moved since the first pick, so another road of the same line may be nearer.
        const auto* lateRow = farViaChooseRow(viaRow->zone, hop.tag, PChar->loc.p.x, PChar->loc.p.z);
        const auto  late    = farViaLateJoin(walk.vias, lateRow != nullptr ? *lateRow : *viaRow, PChar->loc.p.x, PChar->loc.p.z);
        if (late.joined || late.off)
        {
            logFarViaMove(PChar, hop, late);
            // The line plan's chain and plan count do not carry onto the via.
            dropFarAim(walk, true);
            leaveFarSlice(id);
            return FarPlan::Done;
        }
    }
    if (discardVia)
    {
        dropFarAim(walk, false);
        leaveFarSlice(id);
        return FarPlan::Done;
    }
    // S415 R10: a searched Full route is kept for later walkers on this line from the same start cell.
    // A via route is not that line. S415 R11: under the bot's own cell at the plan's start.
    if (walk.farKind == FarRoute::Full && !pend.cached && !pend.fwd.empty() && !pend.via)
    {
        if (gFarCache.store(pend.rawKey, FarCached{ pend.from, pend.aim, pend.fwd }, tickMs(tick)))
        {
            ++gFarCacheMinute.stores;
        }
    }
    // FAR_ROAD_BRIDGES. A partial final within 40 yalms and 3 y of a known gap. The ground check can refuse it.
    // Dry-run logs the samples and does not walk. The partial-final line and FAR_PROBE above are unchanged.
    if (walk.farKind == FarRoute::Partial && !walk.farChainOn && !walk.farRoute.empty() && !walk.bridge.on && !walk.bridge.failed &&
        !walk.bridge.done && farRoadBridgesOn() && !pend.viaSteer)
    {
        const auto& end  = walk.farRoute.back();
        const auto  pick = roadBridgePick(static_cast<uint16>(PChar->getZone()), hop.tag, end.x, end.y, end.z, true);
        if (pick.way != RoadBridgeWay::None && pick.row != nullptr)
        {
            const auto* ground = ensureRoadGround(pick.index);
            if (ground != nullptr)
            {
                const bool dry = farRoadBridgesDryRun();
                logRoadGround(pick.index, tick, dry);
                if (roadBridgePlan(pick, ground->ok, dry) == RoadArm::Walk)
                {
                    RoadVec mouth = pick.row->from;
                    RoadVec land  = pick.row->to;
                    if (pick.way == RoadBridgeWay::Reverse)
                    {
                        mouth = pick.row->to;
                        land  = pick.row->from;
                    }
                    walk.bridge.on            = true;
                    walk.bridge.rev           = pick.way == RoadBridgeWay::Reverse;
                    walk.bridge.phase         = RoadBridgePhase::Mouth;
                    walk.bridge.index         = pick.index;
                    walk.bridge.zone          = static_cast<uint16>(PChar->getZone());
                    walk.bridge.hop           = walk.at;
                    walk.bridge.line          = lineIndex;
                    walk.bridge.mouth         = roadPos(mouth);
                    walk.bridge.land          = roadPos(land);
                    walk.bridge.at            = {};
                    walk.bridge.noted         = false;
                    walk.bridge.approach      = false;
                    walk.bridge.pts.clear();
                    walk.bridge.next          = 0;
                    walk.bridge.legOn         = false;
                    walk.bridge.startedMs     = 0;
                    walk.bridge.accountedMs   = 0;
                    walk.bridge.pausedMs      = 0;
                    walk.bridge.retreatLogged = false;
                    walk.progressOn           = true;
                    walk.progressHop          = walk.at;
                    walk.progressPlan         = walk.stallLeg;
                    walk.progressAt           = tick;
                    walk.progressCheck        = tick;
                    walk.progressPos          = PChar->loc.p;
                    walk.progressHasPrev      = false;
                    walk.progressDist         = distance(PChar->loc.p, hop.origin, true);
                }
            }
        }
    }
    pend            = {};
    // One line per bot, line and kind. A full forward route is the normal case and stays quiet.
    if (walk.farKind != FarRoute::Full && routeNoted(PChar->id, 'f', lineIndex * 8u + static_cast<uint32>(walk.farKind)))
    {
        ShowInfoFmt("bots: {} far route to {} ({}): {} ({} points) from {:.1f},{:.1f},{:.1f} flat {:.1f}", PChar->getName(), where, walk.tripWhat,
                    farRouteLabel(walk.farKind), walk.farRoute.size(), PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z, distance(PChar->loc.p, hop.origin, true));
    }
    return FarPlan::Done;
}

// Drops the crossing in progress. failed and done stay, so a failed hop does not try again.
void dropBridgeRun(Walk::RoadCross& bridge)
{
    bridge.on            = false;
    bridge.noted         = false;
    bridge.approach      = false;
    bridge.phase         = RoadBridgePhase::Mouth;
    bridge.at            = {};
    bridge.pts.clear();
    bridge.next          = 0;
    bridge.legOn         = false;
    bridge.startedMs     = 0;
    bridge.accountedMs   = 0;
    bridge.pausedMs      = 0;
    bridge.retreatLogged = false;
}

auto bridgeLineTag(const Walk::RoadCross& bridge) -> const char*
{
    const auto* row = roadBridgeAt(bridge.index);
    if (row == nullptr)
    {
        return "";
    }
    if (bridge.rev && row->back != nullptr)
    {
        return row->back;
    }
    if (row->line != nullptr)
    {
        return row->line;
    }
    return "";
}

// Fights, and a gap where routeToZone was not driven, do not spend the 60 s.
auto foldBridgeClock(Walk& walk, const timer::time_point tick, const bool pause) -> std::int64_t
{
    if (!walk.bridge.on || walk.bridge.startedMs <= 0)
    {
        return 0;
    }
    RoadClock clock;
    clock.startedMs   = walk.bridge.startedMs;
    clock.accountedMs = walk.bridge.accountedMs;
    clock.pausedMs    = walk.bridge.pausedMs;
    const auto elapsed      = roadBridgeFoldClock(clock, tickMs(tick), pause);
    walk.bridge.accountedMs = clock.accountedMs;
    walk.bridge.pausedMs    = clock.pausedMs;
    return elapsed;
}

// roadBridgeAfterCross: the chain and the plan go, and this tick plans again from the landing.
void applyBridgeCross(Walk& walk, CCharEntity* PChar, const Edge& hop, const timer::time_point tick)
{
    const auto after = roadBridgeAfterCross();
    if (after.clearFarChain)
    {
        walk.farChain   = 0;
        walk.farChainOn = false;
    }
    if (after.clearFarChainBar)
    {
        walk.farChainBarAt = 0.0f;
    }
    if (after.clearFarChainEnd)
    {
        walk.farChainEnd = 0.0f;
    }
    if (after.clearFarHop)
    {
        walk.farHop = static_cast<std::size_t>(-1);
    }
    if (after.clearFarPlan)
    {
        walk.farRoute.clear();
        walk.farKind    = FarRoute::None;
        walk.farPlanAt  = {};
        walk.farPlans   = 0;
        walk.farPlainOn  = false;
        walk.farPlainVia = -1;
        walk.farRetryAt  = {};
        walk.farStarted = false;
        walk.farPend    = {};
        walk.farLegOn   = false;
        walk.farNext    = 0;
    }
    if (after.resetProgress)
    {
        walk.progressOn      = true;
        walk.progressHop     = walk.at;
        walk.progressPlan    = walk.stallLeg;
        walk.progressAt      = tick;
        walk.progressCheck   = tick;
        walk.progressPos     = PChar->loc.p;
        walk.progressHasPrev = false;
        walk.progressDist    = distance(PChar->loc.p, hop.origin, true);
    }
}

void resetBridgeProgress(Walk& walk, CCharEntity* PChar, const Edge& hop, const timer::time_point tick)
{
    walk.progressOn      = true;
    walk.progressHop     = walk.at;
    walk.progressPlan    = walk.stallLeg;
    walk.progressAt      = tick;
    walk.progressCheck   = tick;
    walk.progressPos     = PChar->loc.p;
    walk.progressHasPrev = false;
    walk.progressDist    = distance(PChar->loc.p, hop.origin, true);
}

// The cached floors, mouth to land. False when the mesh has no samples: the bot is still on the mouth.
auto beginBridgeCross(Walk& walk, CCharEntity* PChar, const Edge& hop, const timer::time_point tick) -> bool
{
    auto&       bridge = walk.bridge;
    const auto* ground = ensureRoadGround(bridge.index);
    bridge.pts.clear();
    if (ground != nullptr)
    {
        bridge.pts.reserve(ground->floors.size());
        for (const auto& pt : ground->floors)
        {
            bridge.pts.push_back(roadPos(pt));
        }
    }
    bridge.next  = 0;
    bridge.legOn = false;
    if (bridge.pts.empty())
    {
        const char* tag = bridgeLineTag(bridge);
        ShowInfoFmt("{}", roadBridgeFailedLine(PChar->getName(), zoneLabel(PChar->getZone()), tag));
        bridge.failed = true;
        dropBridgeRun(bridge);
        walk.farLegOn = false;
        return false;
    }
    bridge.noted       = true;
    bridge.startedMs   = tickMs(tick);
    bridge.accountedMs = bridge.startedMs;
    bridge.pausedMs    = 0;
    resetBridgeProgress(walk, PChar, hop, tick);
    const char* tag = bridgeLineTag(bridge);
    ShowInfoFmt("{}", roadBridgeTakesLine(PChar->getName(), zoneLabel(PChar->getZone()), tag));
    return true;
}

// The samples already checked, from here to the nearer end. The path in hand is the crossing, so it is cleared.
void beginBridgeRetreat(Walk& walk, CCharEntity* PChar)
{
    auto&                bridge = walk.bridge;
    std::vector<RoadVec> samples;
    samples.reserve(bridge.pts.size());
    for (const auto& pt : bridge.pts)
    {
        samples.push_back(roadVecOf(pt));
    }
    if (samples.empty())
    {
        const auto* ground = ensureRoadGround(bridge.index);
        if (ground != nullptr)
        {
            samples = ground->floors;
        }
    }
    const auto back = roadBridgeRetreatPts(samples, roadVecOf(PChar->loc.p));
    bridge.pts.clear();
    bridge.pts.reserve(back.size());
    for (const auto& pt : back)
    {
        bridge.pts.push_back(roadPos(pt));
    }
    bridge.next  = 0;
    bridge.legOn = false;
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
    if (!bridge.retreatLogged)
    {
        bridge.retreatLogged = true;
        const char* tag = bridgeLineTag(bridge);
        ShowInfoFmt("{}", roadBridgeFailedLine(PChar->getName(), zoneLabel(PChar->getZone()), tag));
    }
}

// Follow the samples. next stays on the first point not yet reached, including after the path is cleared.
auto followBridgePts(Walk& walk, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    auto& bridge = walk.bridge;
    auto& path   = *PChar->PAI->PathFind;
    std::vector<RoadVec> pts;
    pts.reserve(bridge.pts.size());
    for (const auto& pt : bridge.pts)
    {
        pts.push_back(roadVecOf(pt));
    }
    bridge.next = roadBridgeNextAfterClear(pts, bridge.next, pts.size(), roadVecOf(PChar->loc.p));
    if (bridge.legOn && path.IsFollowingPath() && distance(path.GetDestination(), bridge.leg) < 1.0f)
    {
        followStep(PChar, tick);
        return true;
    }
    if (bridge.next >= bridge.pts.size())
    {
        return false;
    }
    const auto               begin = bridge.next;
    std::vector<pathpoint_t> leg;
    for (auto i = begin; i < bridge.pts.size() && leg.size() < kFarLeg; ++i)
    {
        leg.push_back(pathpoint_t{ bridge.pts[i], {}, false });
    }
    if (leg.empty())
    {
        return false;
    }
    bridge.leg   = leg.back().position;
    bridge.legOn = true;
    path.PathThrough(std::move(leg), PATHFLAG_RUN);
    followStep(PChar, tick);
    return true;
}

// The partial final is not a chain link, so the normal resume refuses it. The bridge still walks it to the mouth.
auto followBridgeRoute(Walk& walk, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (walk.farRoute.empty() || distance(PChar->loc.p, walk.farRoute.back(), true) <= 2.0f)
    {
        return false;
    }
    auto& path = *PChar->PAI->PathFind;
    if (walk.farLegOn && path.IsFollowingPath() && distance(path.GetDestination(), walk.farLeg) < 1.0f)
    {
        followStep(PChar, tick);
        return true;
    }
    const auto at = farRouteResume(walk.farRoute, walk.farNext, PChar->loc.p, kFarResume, kFarResumeDy, !walk.farStarted);
    if (at < 0)
    {
        return false;
    }
    std::vector<pathpoint_t> leg;
    for (auto i = static_cast<std::size_t>(at); i < walk.farRoute.size() && leg.size() < kFarLeg; ++i)
    {
        leg.push_back(pathpoint_t{ walk.farRoute[i], {}, false });
    }
    if (leg.empty())
    {
        return false;
    }
    walk.farNext    = static_cast<std::size_t>(at);
    walk.farLeg     = leg.back().position;
    walk.farLegOn   = true;
    walk.farStarted = true;
    path.PathThrough(std::move(leg), PATHFLAG_RUN);
    followStep(PChar, tick);
    return true;
}

enum class BridgeTick : uint8
{
    Walking = 0,
    Crossed,
    Old, // the switch is off, the route was lost, or the walk back has reached the mesh
};

// To the mouth on the navmesh, then the sampled floors. A stop walks back along those floors.
auto stepRoadBridge(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex, const timer::time_point tick) -> BridgeTick
{
    auto&       bridge  = walk.bridge;
    const auto* row     = roadBridgeAt(bridge.index);
    const bool  engaged = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
    const auto  elapsed = foldBridgeClock(walk, tick, engaged);
    const auto  pos     = roadVecOf(PChar->loc.p);
    const auto  mouth   = roadVecOf(bridge.mouth);
    const auto  land    = roadVecOf(bridge.land);
    const auto  was     = bridge.phase;

    RoadBridgeView view;
    view.phase      = bridge.phase;
    view.engaged    = engaged;
    view.bridgesOn  = farRoadBridgesOn();
    view.dryRun     = farRoadBridgesDryRun();
    view.zoneOk     = row != nullptr && bridge.zone == static_cast<uint16>(PChar->getZone()) && row->zone == bridge.zone;
    view.hopOk      = bridge.hop == walk.at;
    view.lineOk     = bridge.line == lineIndex;
    view.routeLeft  = !bridge.approach && !walk.farRoute.empty() && distance(PChar->loc.p, walk.farRoute.back(), true) > 2.0f;
    view.offLine    = roadBridgeOffLine(mouth, land, pos);
    view.elapsedMs  = elapsed;
    view.atMouth    = roadBridgeArrived(pos, mouth);
    view.atLand     = roadBridgeArrived(pos, land);
    if (bridge.phase == RoadBridgePhase::Retreat && !bridge.pts.empty())
    {
        view.atRetreatEnd = roadBridgeArrived(pos, roadVecOf(bridge.pts.back()));
    }
    const auto decided = roadBridgeTick(view);
    auto&      path    = *PChar->PAI->PathFind;

    const auto dropOld = [&](const bool failed)
    {
        if (failed)
        {
            bridge.failed = true;
        }
        path.Clear();
        dropBridgeRun(bridge);
        walk.farLegOn = false;
    };
    const auto tooFar = [&]() -> bool
    {
        return distance(PChar->loc.p, bridge.mouth, true) > kRoadBridgeNear + 2.0f;
    };

    if (decided.act == RoadBridgeAct::Drop)
    {
        dropOld(!view.zoneOk || roadBridgeInGap(was));
        return BridgeTick::Old;
    }
    if (decided.act == RoadBridgeAct::FollowRoute)
    {
        if (followBridgeRoute(walk, PChar, tick))
        {
            return BridgeTick::Walking;
        }
        bridge.approach = true;
        if (tooFar())
        {
            dropOld(false);
            return BridgeTick::Old;
        }
        moveToward(PChar, bridge.mouth, kRoadBridgeAt, tick);
        return BridgeTick::Walking;
    }
    if (decided.act == RoadBridgeAct::PathMouth)
    {
        bridge.approach = true;
        bridge.phase    = RoadBridgePhase::Mouth;
        if (tooFar())
        {
            dropOld(false);
            return BridgeTick::Old;
        }
        moveToward(PChar, bridge.mouth, kRoadBridgeAt, tick);
        return BridgeTick::Walking;
    }
    if (decided.act == RoadBridgeAct::Fight)
    {
        bridge.phase = decided.phase;
        if (bridge.legOn)
        {
            path.Clear();
            bridge.legOn = false;
        }
        return BridgeTick::Walking;
    }
    if (decided.act == RoadBridgeAct::Hold)
    {
        if (was != RoadBridgePhase::Retreat)
        {
            beginBridgeRetreat(walk, PChar);
        }
        bridge.phase = RoadBridgePhase::Retreat;
        if (bridge.legOn)
        {
            path.Clear();
            bridge.legOn = false;
        }
        return BridgeTick::Walking;
    }
    if (decided.act == RoadBridgeAct::Cross)
    {
        bridge.phase = RoadBridgePhase::Crossing;
        if (!bridge.noted && !beginBridgeCross(walk, PChar, hop, tick))
        {
            return BridgeTick::Old;
        }
        followBridgePts(walk, PChar, tick);
        return BridgeTick::Walking;
    }
    if (decided.act == RoadBridgeAct::WalkBack)
    {
        if (was != RoadBridgePhase::Retreat)
        {
            beginBridgeRetreat(walk, PChar);
        }
        bridge.phase = RoadBridgePhase::Retreat;
        followBridgePts(walk, PChar, tick);
        return BridgeTick::Walking;
    }
    if (decided.act == RoadBridgeAct::Crossed)
    {
        const auto  seconds = elapsed / 1000;
        const char* tag     = bridgeLineTag(bridge);
        ShowInfoFmt("{}", roadBridgeCrossedLine(PChar->getName(), zoneLabel(PChar->getZone()), tag, seconds));
        bridge.done = true;
        path.Clear();
        dropBridgeRun(bridge);
        walk.farLegOn = false;
        applyBridgeCross(walk, PChar, hop, tick);
        return BridgeTick::Crossed;
    }
    if (decided.act == RoadBridgeAct::BackOnMesh)
    {
        bridge.failed = true;
        path.Clear();
        dropBridgeRun(bridge);
        walk.farLegOn = false;
        resetBridgeProgress(walk, PChar, hop, tick);
        return BridgeTick::Old;
    }
    return BridgeTick::Walking;
}


// Walk the planned route in legs of up to kFarLeg points (PathThrough). A fresh route starts at its first point
// (findPath drops the start, so that point can be far off); a fight, a pause or the end of a leg picks up on the
// route segment nearest the bot (bot_stall.h farRouteResume: kFarResume flat, kFarResumeDy height). Planned again
// (farPlanAgain) at most every kFarReplan and kFarMaxPlans times per hop, never after a None plan or a Partial that is
// not a chain link: then, and between plans or while a plan waits on the budget, the old walk at the origin runs with
// no far search. S415 R4: a Partial that ends closer by kFarChainGain is walked as a chain link (up to kFarChainMax
// per hop) and planned again from its end as soon as the bot is within kFarChainEndAt of it.
void farLineWalk(Walk& walk, CCharEntity* PChar, const Edge& hop, const uint32 lineIndex, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return;
    }
    auto& path = *PChar->PAI->PathFind;
    // A bridge owns this tick. Crossed clears the chain first, so the plan below is the new one.
    if (walk.bridge.on)
    {
        const auto stepped = stepRoadBridge(walk, PChar, hop, lineIndex, tick);
        if (stepped == BridgeTick::Walking)
        {
            return;
        }
    }
    // A forward pass starts a fresh plan. Any other aim change drops a queued plan and keeps the cap.
    const auto moved = farViaAdvanceHere(walk, PChar, hop, lineIndex);
    logFarViaMove(PChar, hop, moved);
    if (moved.restart || moved.off)
    {
        dropFarAim(walk, moved.restart);
        leaveFarSlice(PChar->id);
    }
    auto       viaChoice   = farViaLookHere(walk, PChar, hop, lineIndex);
    const bool choiceVia   = viaChoice.aim == FarViaAim::Via;
    int        choiceIndex = -1;
    if (choiceVia)
    {
        choiceIndex = viaChoice.index;
    }
    const bool inFlight    = walk.farPend.on || walk.farPend.begun || gFarSlice.holds(PChar->id);
    if (farViaDropPending(inFlight, walk.farPend.via, walk.farPend.viaIndex, choiceVia, choiceIndex))
    {
        const bool staleRoute = walk.vias.aim >= 0 && (!choiceVia || walk.vias.aim != choiceIndex);
        walk.farPend          = {};
        leaveFarSlice(PChar->id);
        if (staleRoute)
        {
            dropFarAim(walk, false);
        }
    }
    const bool here    = walk.farLine == lineIndex && walk.farHop == walk.at;
    const bool planned = here && walk.farPlanAt != timer::time_point{};
    if (planned && !walk.bridge.on && walk.farLegOn && path.IsFollowingPath() && distance(path.GetDestination(), walk.farLeg) < 1.0f)
    {
        followStep(PChar, tick);
        return;
    }
    // S415 R4: a chain link (a walked Partial) is done within kFarChainEndAt of its end: plan the next link now.
    const auto linkEnd = [&]() -> bool
    {
        return walk.farKind == FarRoute::Partial && walk.farChainOn && !walk.farRoute.empty() &&
               distance(PChar->loc.p, walk.farRoute.back(), true) <= kFarChainEndAt;
    };
    const auto resume = [&]() -> bool
    {
        if (!farRouteFollowed(walk.farKind, walk.farChainOn) || walk.farRoute.empty() || linkEnd() || distance(PChar->loc.p, walk.farRoute.back(), true) <= 2.0f)
        {
            return false;
        }
        const auto at = farRouteResume(walk.farRoute, walk.farNext, PChar->loc.p, kFarResume, kFarResumeDy, !walk.farStarted);
        if (at < 0)
        {
            return false;
        }
        std::vector<pathpoint_t> leg;
        for (auto i = static_cast<std::size_t>(at); i < walk.farRoute.size() && leg.size() < kFarLeg; ++i)
        {
            leg.push_back(pathpoint_t{ walk.farRoute[i], {}, false });
        }
        walk.farNext    = static_cast<std::size_t>(at);
        walk.farLeg     = leg.back().position;
        walk.farLegOn   = true;
        walk.farStarted = true;
        path.PathThrough(std::move(leg), PATHFLAG_RUN);
        followStep(PChar, tick);
        return true;
    };
    if (planned && resume())
    {
        return;
    }
    const bool pending = walk.farPend.on && walk.farPend.line == lineIndex && walk.farPend.hop == walk.at;
    const bool due     = !planned || tick - walk.farPlanAt >= kFarReplan || linkEnd();
    if (!walk.bridge.on && tick >= walk.farRetryAt && (pending || farPlanAgain(planned, walk.farKind, walk.farChainOn, here ? walk.farPlans : 0, kFarMaxPlans, due)))
    {
        if (planFarRoute(walk, PChar, hop, lineIndex, tick) == FarPlan::Done)
        {
            // The plan just armed a bridge. Walk it this tick instead of the old move toward the line.
            if (walk.bridge.on && stepRoadBridge(walk, PChar, hop, lineIndex, tick) == BridgeTick::Walking)
            {
                return;
            }
            if (resume())
            {
                return;
            }
        }
    }
    walk.farLegOn = false;
    // S415 R5: the plain walk follows the path its last query gave to that path's end. moveToward re-asked the far
    // search every second (its destination, a partial end, is never within reach of the line), on top of the plans.
    // A path queried for a different aim (the zone line, or the previous via) is not that path.
    viaChoice          = farViaLookHere(walk, PChar, hop, lineIndex);
    const int plainVia = viaChoice.aim == FarViaAim::Via ? viaChoice.index : -1;
    if (walk.farPlainOn && walk.farPlainVia == plainVia && path.IsFollowingPath() && distance(path.GetDestination(), walk.farPlainDest) < 1.0f)
    {
        followStep(PChar, tick);
        return;
    }
    walk.farPlainOn = false;
    position_t toward = hop.origin;
    auto       within = kLineRange;
    if (viaChoice.aim == FarViaAim::Via)
    {
        toward.x = viaChoice.x;
        toward.y = viaChoice.y;
        toward.z = viaChoice.z;
        within   = kFarViaPass;
    }
    if (moveToward(PChar, toward, within, tick).queried && path.IsFollowingPath())
    {
        walk.farPlainOn   = true;
        walk.farPlainVia  = plainVia;
        walk.farPlainDest = path.GetDestination();
    }
}

auto farProbeZoneLocal(const int index) -> bool
{
    if (index < 0 || static_cast<std::size_t>(index) >= farProbeZoneCount())
    {
        return false;
    }
    return zoneLocal(static_cast<xi::ZoneId>(kFarProbeSets[static_cast<std::size_t>(index)].zone));
}

auto farProbeNextLocal(const int from) -> int
{
    if (from < 0)
    {
        return -1;
    }
    for (int i = from; static_cast<std::size_t>(i) < farProbeZoneCount(); ++i)
    {
        if (farProbeZoneLocal(i))
        {
            return i;
        }
    }
    return -1;
}

void farProbeBeginSet(const int index)
{
    gFarProbe.set    = index;
    gFarProbe.step   = 0;
    gFarProbe.aimSet = false;
    gFarProbe.aimOk  = false;
}

void farProbeEndHour(const int64 nowMs)
{
    gFarProbe.active = false;
    gFarSlice.leave(kFarProbeSliceId, nowMs);
}

// FAR_PROBE. Once an hour, one findPath a tick, for each probe row whose zone this map runs.
// Through farPath (the far slice and the far budget). Called after the tick's walks have asked, so a probe
// does not take a walk's turn. The switch off returns before any of that. A zone with no mesh is logged
// once per row per hour and skipped. Those notes survive the restart when no local row had a mesh, so two
// empty zones do not alternate the line. If none of the local rows have a mesh, the hour is not consumed.
void stepFarProbe(const timer::time_point tick)
{
    if (!farProbeRuns(farProbeOn()))
    {
        if (gFarProbe.touched)
        {
            gFarProbe = {};
            gFarSlice.leave(kFarProbeSliceId, tickMs(tick));
        }
        return;
    }
    if (gWalks.find(kFarProbeSliceId) != gWalks.end())
    {
        return;
    }
    const auto nowMs = tickMs(tick);
    if (farProbeNextLocal(0) < 0)
    {
        if (gFarProbe.active)
        {
            farProbeEndHour(nowMs);
        }
        return;
    }
    if (!gFarProbe.active)
    {
        if (gFarProbe.hourSet && !farProbeHourDue(gFarProbe.hour, true, nowMs))
        {
            return;
        }
        farProbeBeginSet(farProbeNextLocal(0));
        gFarProbe.touched = true;
        gFarProbe.active  = true;
        gFarProbe.sawMesh = false;
        gFarProbe.hour    = farProbeHour(nowMs);
        gFarProbe.hourSet = true;
        gFarProbe.tick    = 0;
    }
    if (!farProbeZoneLocal(gFarProbe.set))
    {
        const auto next = farProbeNextLocal(gFarProbe.set + 1);
        if (next < 0)
        {
            farProbeEndHour(nowMs);
            return;
        }
        farProbeBeginSet(next);
    }
    const auto* set = &kFarProbeSets[static_cast<std::size_t>(gFarProbe.set)];
    const auto key = tickKey(tick);
    if (gFarProbe.tick == key)
    {
        return;
    }
    gFarProbe.tick = key;

    auto* area = zoneutils::GetZone(static_cast<xi::ZoneId>(set->zone));
    auto* mesh = area != nullptr ? area->navMesh() : nullptr;
    if (area == nullptr || mesh == nullptr)
    {
        gFarProbe.meshNotes = farProbeMeshCurrent(gFarProbe.meshNotes, nowMs);
        if (!farProbeMeshNoted(gFarProbe.meshNotes.mask, gFarProbe.set))
        {
            gFarProbe.meshNotes.mask = farProbeMeshNote(gFarProbe.meshNotes.mask, gFarProbe.set);
            gFarProbe.touched        = true;
            ShowInfoFmt("{}", farProbeNoMeshLine(set->zoneName));
        }
        const auto next = farProbeNextLocal(gFarProbe.set + 1);
        if (next < 0)
        {
            if (!gFarProbe.sawMesh)
            {
                gFarProbe.active  = false;
                gFarProbe.hourSet = false;
            }
            else
            {
                farProbeEndHour(nowMs);
            }
            return;
        }
        farProbeBeginSet(next);
        return;
    }
    gFarProbe.sawMesh = true;
    if (!gFarProbe.aimSet)
    {
        bool needsAim = false;
        for (std::uint8_t i = 0; i < set->pointCount && i < kFarProbePointMax; ++i)
        {
            if (set->points[i].lineAim)
            {
                needsAim = true;
                break;
            }
        }
        if (!needsAim)
        {
            gFarProbe.aimSet = true;
            gFarProbe.aimOk  = false;
            return;
        }
        position_t origin{};
        bool       haveLine = false;
        loadZone(set->zone, true);
        const auto zi = zoneIndex(static_cast<xi::ZoneId>(set->zone));
        if (zi >= 0 && static_cast<std::size_t>(zi) < gExits.size())
        {
            for (const auto ei : gExits[static_cast<std::size_t>(zi)])
            {
                if (ei < gEdges.size() && gEdges[ei].tag == set->lineTag)
                {
                    origin   = gEdges[ei].origin;
                    haveLine = true;
                    break;
                }
            }
        }
        if (!haveLine)
        {
            gFarProbe.aimSet = true;
            gFarProbe.aimOk  = false;
            return;
        }
        const auto snap = farAimPoint(area, origin);
        if (snap.take == MeshTake::Later)
        {
            return;
        }
        // The planner aims at the origin itself when the snap finds no poly. Same aim here.
        gFarProbe.aim   = origin;
        gFarProbe.aimOk = true;
        if (snap.take == MeshTake::Point)
        {
            gFarProbe.aim = snap.point;
        }
        gFarProbe.aimSet = true;
        return;
    }
    if (gFarProbe.step < 0 || gFarProbe.step >= static_cast<int>(set->hopCount))
    {
        const auto next = farProbeNextLocal(gFarProbe.set + 1);
        if (next < 0)
        {
            farProbeEndHour(nowMs);
            return;
        }
        farProbeBeginSet(next);
        return;
    }
    const auto  hop    = set->hops[gFarProbe.step];
    const auto* fromPt = hop.from < set->pointCount ? &set->points[hop.from] : nullptr;
    const auto* toPt   = hop.to < set->pointCount ? &set->points[hop.to] : nullptr;
    const auto  finish = [&]()
    {
        ++gFarProbe.step;
        if (gFarProbe.step < static_cast<int>(set->hopCount))
        {
            return;
        }
        const auto next = farProbeNextLocal(gFarProbe.set + 1);
        if (next < 0)
        {
            farProbeEndHour(nowMs);
            return;
        }
        farProbeBeginSet(next);
    };
    if (fromPt == nullptr || toPt == nullptr)
    {
        finish();
        return;
    }
    const auto place = [&](const FarProbePoint& point, bool& ok) -> position_t
    {
        if (point.lineAim)
        {
            ok = gFarProbe.aimOk;
            return gFarProbe.aim;
        }
        ok = true;
        position_t at{};
        at.x = point.x;
        at.y = point.y;
        at.z = point.z;
        return at;
    };
    bool       fromOk = false;
    bool       toOk   = false;
    const auto from   = place(*fromPt, fromOk);
    const auto to     = place(*toPt, toOk);
    if (!fromOk || !toOk)
    {
        ShowInfoFmt("{}", farProbePathLine(set->zoneName, set->lineTag, fromPt->name, toPt->name, farProbeKind(false, false), false, 0.0f, 0.0f, 0.0f, 0, 0.0f));
        finish();
        return;
    }
    std::vector<position_t> points;
    bool                    partial = false;
    // continuing false: the probe waits behind a walk that already paid a search.
    const auto got = farPath(mesh, from, to, points, partial, kFarProbeSliceId, tick, false);
    if (got == FarPath::Later)
    {
        return;
    }
    const bool found = got == FarPath::Ok && !points.empty();
    if (!found)
    {
        ShowInfoFmt("{}", farProbePathLine(set->zoneName, set->lineTag, fromPt->name, toPt->name, farProbeKind(false, false), false, 0.0f, 0.0f, 0.0f, 0, 0.0f));
    }
    else
    {
        const auto& end = points.back();
        ShowInfoFmt("{}", farProbePathLine(set->zoneName, set->lineTag, fromPt->name, toPt->name, farProbeKind(true, partial), true, end.x, end.y, end.z,
                                            static_cast<int>(points.size()), farProbePathYalms(points)));
    }
    finish();
}

auto meetHeld(const CCharEntity* PChar, bool sitting) -> bool;

auto farmHoldWhy(const CCharEntity* PChar, const bool rideWait, const bool exitService, const bool sitting) -> const char*
{
    if (rideWait)
    {
        return "ride";
    }
    if (exitService)
    {
        return "exit";
    }
    if (PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return "fight";
    }
    if (sitting || (PChar != nullptr && (PChar->animation == xi::Animation::Sit || PChar->animation == xi::Animation::Healing)))
    {
        return "rest";
    }
    if (PChar != nullptr && PChar->isInEvent())
    {
        return "event";
    }
    if (PChar != nullptr && (PChar->requestedZoneChange || PChar->status == xi::Status::Disappear))
    {
        return "zoning";
    }
    return "hold";
}

// A ride wait, an exit service, a fight, or a rest. The gap is not walking time.
void foldMeetHold(Walk& walk, const timer::time_point tick, const bool holding)
{
    if (walk.meetTripAt == timer::time_point{} && walk.hopClock == timer::time_point{})
    {
        return;
    }
    if (holding)
    {
        if (walk.meetPauseAt == timer::time_point{})
        {
            walk.meetPauseAt = tick;
        }
        if (walk.hopPauseAt == timer::time_point{})
        {
            walk.hopPauseAt = tick;
        }
        return;
    }
    if (walk.meetPauseAt != timer::time_point{})
    {
        if (tick > walk.meetPauseAt)
        {
            walk.meetPausedSec += std::chrono::duration<float>(tick - walk.meetPauseAt).count();
        }
        walk.meetPauseAt = {};
    }
    if (walk.hopPauseAt != timer::time_point{})
    {
        if (walk.hopClock != timer::time_point{})
        {
            walk.hopClock = farmwalk::foldHopStart(walk.hopClock, walk.hopPauseAt, tick);
        }
        walk.hopPauseAt = {};
    }
}

// Once, when a farm hop's clock starts or stops standing still. The fold is the meet clock's.
// A fight or a rest that ends in another zone, or a dead bot, does not claim the same walk resumed.
// A ride, an exit, or a zone-out changes zone on purpose: the hops stay, and a real miss uses the
// unexpected-zone path.
void noteFarmHold(Walk& walk, const std::string_view name, const timer::time_point tick, const bool holding, const char* why, const uint16 zone, const bool dead)
{
    if (walk.tripWhat != "farm")
    {
        return;
    }
    const bool wasPaused = walk.hopPauseAt != timer::time_point{};
    foldMeetHold(walk, tick, holding);
    if (walk.hopClock == timer::time_point{} || name.empty() || walk.at >= walk.hops.size())
    {
        return;
    }
    const bool nowPaused = walk.hopPauseAt != timer::time_point{};
    if (wasPaused == nowPaused)
    {
        return;
    }
    if (nowPaused)
    {
        walk.hopPauseZone = zone;
        walk.hopPauseKind = farmloop::pauseKindOf(why);
        const char* word = "hold";
        if (why != nullptr && why[0] != '\0')
        {
            word = why;
        }
        ShowInfoFmt("bots: {} farmhop: hop {} of {} paused ({})", name, walk.at + 1, walk.hops.size(), word);
        return;
    }
    const auto kind        = walk.hopPauseKind;
    const bool zoneChanged = zone != 0 && walk.hopPauseZone != 0 && zone != walk.hopPauseZone;
    const bool zoned       = farmWalkFixOn() && farmloop::pauseZoneDropsHops(kind) && zoneChanged;
    const auto fate        = farmloop::farmAfterPause(dead, zoned, false);
    walk.hopPauseZone      = 0;
    walk.hopPauseKind      = farmloop::PauseKind::None;
    if (!farmloop::pauseResumes(fate))
    {
        // The hop list was for the zone the fight started in. Plan again from here, after this
        // clock check: the caller still holds a reference to the current hop.
        if (fate == farmloop::AfterPause::Zoned && walk.search == nullptr)
        {
            walk.farmDropHops = true;
        }
        return;
    }
    ShowInfoFmt("bots: {} farmhop: hop {} of {} resumed", name, walk.at + 1, walk.hops.size());
}

auto meetWalkedSec(const Walk& walk, const timer::time_point tick) -> float
{
    if (walk.meetTripAt == timer::time_point{} || tick < walk.meetTripAt)
    {
        return 0.0f;
    }
    auto paused = walk.meetPausedSec;
    if (walk.meetPauseAt != timer::time_point{} && tick > walk.meetPauseAt)
    {
        paused += std::chrono::duration<float>(tick - walk.meetPauseAt).count();
    }
    const auto wall = std::chrono::duration<float>(tick - walk.meetTripAt).count();
    if (paused >= wall)
    {
        return 0.0f;
    }
    return wall - paused;
}

auto farmPlanEntry(const Walk& walk) -> uint32;

// MEET_WALK_FIX. The current party-meet hop's clock, and the trip sum from the first start.
// Empty while the hop is inside its budget. A ferry wait does not spend it. A party exit hop does not
// either. A farm exit hop does, until the stand or the menu. Walking to the dock does, on the same
// scaled budget as a zone-line hop.
auto partyHopOver(Walk& walk, CCharEntity* PChar, const timer::time_point tick) -> std::string
{
    if (PChar == nullptr || walk.at >= walk.hops.size())
    {
        return {};
    }
    const auto& hop = walk.hops[walk.at];
    const bool rideWait = walk.ride.boarded || walk.ride.phase == RidePhase::Waiting || walk.ride.phase == RidePhase::Aboard ||
                          onAnyVoyage(static_cast<uint16>(PChar->getZone()));
    const bool sitting = walk.routeBot != nullptr && walk.routeBot->sitting;
    // Party and every other label hold the whole exit hop. A farm walk holds only the service.
    const auto exitHold = [&]() -> bool
    {
        if (hop.kind != HopKind::Exit)
        {
            return false;
        }
        if (walk.tripWhat != "farm")
        {
            return farmwalk::exitHopHeld(false, 0.0f, false);
        }
        const auto flat = distance(PChar->loc.p, hop.warp.stand, true);
        return farmwalk::exitHopHeld(true, flat, PChar->isInEvent());
    }();
    const bool holding = rideWait || exitHold || meetHeld(PChar, sitting);
    // The entry door, once per change. Not the ban book: a walking bot must not open or refresh one.
    if (farmWalkFixOn() && walk.tripWhat == "farm" && walk.routeBot != nullptr)
    {
        const auto entry = farmPlanEntry(walk);
        const auto goal  = static_cast<uint16>(walk.goal);
        const auto item  = walk.routeBot->farmItem;
        if (entry != 0 && (walk.routeBot->farmApproachLine != entry || walk.routeBot->farmApproachZone != goal || walk.routeBot->farmApproachItem != item))
        {
            walk.routeBot->farmApproachItem = item;
            walk.routeBot->farmApproachZone = goal;
            walk.routeBot->farmApproachLine = entry;
        }
    }
    if (walk.tripWhat == "farm")
    {
        noteFarmHold(walk, PChar->getName(), tick, holding, farmHoldWhy(PChar, rideWait, exitHold, sitting), static_cast<uint16>(PChar->getZone()), PChar->isDead());
    }
    else
    {
        foldMeetHold(walk, tick, holding);
    }
    if (holding)
    {
        return {};
    }
    // The trip sum is the party meet's. A farm walk keeps only the per-hop clock.
    if (walk.tripWhat == "party" && walk.meetBudgetSec > 0.0f)
    {
        const auto walked = meetWalkedSec(walk, tick);
        if (walked >= walk.meetBudgetSec)
        {
            const auto nMin = static_cast<int>(walked / 60.0f + 0.5f);
            const auto mMin = static_cast<int>((walk.meetBudgetSec + 59.0f) / 60.0f);
            return fmt::format("over the hop cap: {} min of {} planned, hop {} of {}", nMin, mMin, walk.at + 1, walk.hops.size());
        }
    }
    const float speed    = yalmsPerSecond(PChar);
    const float floorSec = static_cast<float>(moveHopMinutes()) * 60.0f;
    position_t  aim{};
    bool        have = false;
    if (hop.kind == HopKind::Line && hop.line < gEdges.size())
    {
        aim  = gEdges[hop.line].origin;
        have = true;
    }
    else if (hop.kind != HopKind::Line)
    {
        aim  = hop.warp.stand;
        have = true;
    }
    if (!have)
    {
        return {};
    }
    const float yalms = distance(PChar->loc.p, aim, true);
    if (walk.hopBudgetHop != walk.at)
    {
        walk.hopBudgetHop = walk.at;
        walk.hopClock     = tick;
        walk.hopPauseAt   = {};
        walk.hopBudgetSec = meetwalk::scaledHopSeconds(yalms, speed, floorSec, false);
        walk.hopFarAt     = {};
        storeHopMark(walk, hopMarkOf(hop));
        if (walk.tripWhat == "farm")
        {
            const auto mMin = static_cast<int>((walk.hopBudgetSec + 59.0f) / 60.0f);
            ShowInfoFmt("bots: {} farmhop: hop {} of {} clock {} min (flat {:.0f})", PChar->getName(), walk.at + 1, walk.hops.size(), mMin, yalms);
        }
    }
    if (walk.farHop == walk.at && !walk.farRoute.empty() && walk.hopFarAt != walk.farPlanAt)
    {
        std::vector<meetwalk::FlatPt> pts;
        pts.reserve(walk.farRoute.size());
        for (const auto& point : walk.farRoute)
        {
            pts.push_back(meetwalk::FlatPt{ point.x, point.z });
        }
        const float pathYalms = meetwalk::flatPathYalms(pts);
        const float raised = meetwalk::scaledHopSeconds(pathYalms, speed, floorSec, false);
        if (raised > walk.hopBudgetSec)
        {
            walk.hopBudgetSec = raised;
            if (walk.tripWhat == "farm")
            {
                const auto mMin = static_cast<int>((walk.hopBudgetSec + 59.0f) / 60.0f);
                ShowInfoFmt("bots: {} farmhop: hop {} of {} raised to {} min (path {:.0f})", PChar->getName(), walk.at + 1, walk.hops.size(), mMin,
                            pathYalms);
            }
        }
        walk.hopFarAt = walk.farPlanAt;
    }
    if (walk.hopClock == timer::time_point{})
    {
        return {};
    }
    const auto elapsedSec = std::chrono::duration<float>(tick - walk.hopClock).count();
    if (elapsedSec < walk.hopBudgetSec)
    {
        return {};
    }
    const auto nMin = std::chrono::duration_cast<std::chrono::minutes>(tick - walk.hopClock).count();
    const auto mMin = static_cast<int>((walk.hopBudgetSec + 59.0f) / 60.0f);
    return fmt::format("over the hop cap: {} min of {} in {}, hop {} of {}", nMin, mMin, zoneLabel(PChar->getZone()), walk.at + 1, walk.hops.size());
}

} // namespace

auto meetFailFlags() -> std::unordered_map<uint32, uint8>&
{
    static std::unordered_map<uint32, uint8> flags;
    return flags;
}

void noteMeetWalkFailed(const uint32 charId)
{
    auto& flags = meetFailFlags();
    if (flags.size() >= 4096 && !flags.contains(charId))
    {
        flags.clear();
    }
    flags[charId] = 1;
}

void clearMeetWalkFailed(const uint32 charId)
{
    meetFailFlags().erase(charId);
}

auto meetWalkFailed(const uint32 charId) -> bool
{
    return meetFailFlags().contains(charId);
}

void farProbeTick(const timer::time_point tick)
{
    stepFarProbe(tick);
    stepFarDeep(tick);
    stepRoadGround(tick);
}

void stand(CCharEntity* PChar)
{
    if (PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

// S415 R49 item 1: the ms a camp head-out waits so the planner's landing door is open (partylocal::headOutHoldMs). On a
// landing = the planner's onLanding test at the start node: within kReturnLanding (flat) of a line out of this zone that
// pairs with the line the bot came in by (m_PrevZonelineID). ms 0: not on a landing, no stamp, or the hold is over.
// R49b: doorTo is the refused door's destination zone (the planner keeps that door for a goal in that zone).
auto landingHold(const CCharEntity* PChar) -> LandingHold
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return {};
    }
    const auto stamp = zoneEntries().at.find(PChar->id);
    if (stamp == zoneEntries().at.end())
    {
        return {};
    }
    const auto ago = steadyMs(timer::now()) - stamp->second;
    if (partylocal::headOutHoldMs(true, true, ago) == 0)
    {
        return {}; // past the hold: the edge walk below is not needed
    }
    const auto  zone = zoneIndex(PChar->getZone());
    LandingHold hold;
    bool        onLanding = false;
    if (zone >= 0 && static_cast<std::size_t>(zone) < gExits.size())
    {
        for (const auto ei : gExits[static_cast<std::size_t>(zone)])
        {
            if (ei < gEdges.size() && distance(PChar->loc.p, gEdges[ei].origin, true) <= kReturnLanding && pairedArrival(PChar, gEdges[ei]))
            {
                onLanding   = true;
                hold.doorTo = gEdges[ei].to;
                break;
            }
        }
    }
    hold.ms = partylocal::headOutHoldMs(onLanding, true, ago);
    return hold;
}

auto shipDenied(const xi::ZoneId from, const xi::ZoneId to, const CCharEntity* PChar) -> std::string_view
{
    return shipGapBlock(from, to, PChar);
}

auto routeShopBlocked(const xi::ZoneId from, const xi::ZoneId to, const CCharEntity* PChar) -> bool
{
    if (from == to)
    {
        return false;
    }
    if (PChar == nullptr || !zoneLocal(to) || pastZone(to) || afterEra(static_cast<uint16>(to)))
    {
        return true;
    }
    if (routeHopHeld(PChar->id, from, to, timer::now()) || seaRefused(PChar, from, to, "shop"))
    {
        return true;
    }
    const auto why = shipGapReason(from, to, PChar);
    if (why == "needs kazham airship pass" || why == "needs boarding permit" || why == "needs ferry ticket")
    {
        return true;
    }
    // They hold the pass. The route can board; the hop cap still applies once the search runs.
    if (why == "ship wait")
    {
        return false;
    }
    // Selbina–Mhaura is not an elshimo or toau gap, so shipGapReason does not call it a ship.
    // A bot at the dock who can board should still be offered that vendor.
    for (const auto& ride : kRides)
    {
        if (static_cast<uint16>(from) != ride.from || static_cast<uint16>(to) != ride.to)
        {
            continue;
        }
        if (!holdsPass(PChar, ride.need))
        {
            continue;
        }
        if (hasTicket(PChar, ride) || (ride.gil > 0 && gilOf(PChar) >= ride.gil))
        {
            return false;
        }
    }
    return !onFootWithinCap(from, to);
}

// One zone-line search from `from`, kept for the process. A camp pick asks this for every row in range.
auto reachFrom(const xi::ZoneId from) -> const std::vector<ZoneReach>&
{
    static std::map<uint16, std::vector<ZoneReach>> cache;
    static const std::vector<ZoneReach>             none;
    const auto                                      start = static_cast<uint16>(from);
    if (start >= MAX_ZONEID)
    {
        return none;
    }
    if (const auto it = cache.find(start); it != cache.end())
    {
        return it->second;
    }

    constexpr int kReachHops = 16;
    std::vector<ZoneReach> rows(MAX_ZONEID);
    for (auto& row : rows)
    {
        row.hops = -1;
    }
    rows[start].hops = 0;

    // S415 R34c: the planner's dungeon count. A state is (zone, counted dungeons passed through so far: 0 ..
    // kMaxRoadDungeons); a dungeon passed THROUGH counts unless the next zone lies behind it (dungeonFreeStep), the zone
    // a row is for never counts (it is that walk's goal). Rows keep the fewest hops over the states that reach the zone.
    // The zone types are read whole here (no planner file budget): the rows are cached for the process.
    auto* const savedLoads = gFileLoads;
    gFileLoads             = nullptr;
    constexpr int kTiers   = partylocal::kMaxRoadDungeons + 1;
    std::vector<uint8> seen(static_cast<std::size_t>(MAX_ZONEID) * kTiers, 0);
    struct Node
    {
        uint16 zone{};
        int    hops{};
        int    used{};
    };
    std::vector<Node> queue;
    queue.push_back(Node{ start, 0, 0 });
    seen[start] = 1;
    for (std::size_t i = 0; i < queue.size(); ++i)
    {
        const auto node = queue[i];
        if (node.hops >= kReachHops)
        {
            continue;
        }
        loadZone(node.zone, true);
        if (node.zone >= gExits.size())
        {
            continue;
        }
        const bool dungeonHere = node.zone != start && dungeonZone(static_cast<xi::ZoneId>(node.zone)).value_or(false);
        const auto exits       = gExits[node.zone];
        for (const auto ei : exits)
        {
            if (ei >= gEdges.size())
            {
                continue;
            }
            const auto& edge = gEdges[ei];
            const auto  next = static_cast<uint16>(edge.to);
            if (next >= MAX_ZONEID || !spotSet(edge.destination))
            {
                continue;
            }
            // S415 R34: the planner's line rules, so partyRoutes / zoneReach do not call a pair walkable that the
            // planner will not walk: a line known unwalkable this way (Konschtat z304 -> Valkurm), and Oldton
            // Movalpolos as a road only to itself and what lies behind it (R31 oldtonThrough; R31 audit nit).
            if (partylocal::deadLine(node.zone, edge.tag, edge.lineId) || partylocal::oldtonSealed(start, node.zone, next))
            {
                continue;
            }
            const int used = node.used + (dungeonHere && !partylocal::dungeonFreeStep(node.zone, next) ? 1 : 0);
            if (used > partylocal::kMaxRoadDungeons)
            {
                continue;
            }
            const auto state = static_cast<std::size_t>(used) * MAX_ZONEID + next;
            if (seen[state] != 0)
            {
                continue;
            }
            seen[state] = 1;
            if (rows[next].hops < 0)
            {
                rows[next].hops = node.hops + 1;
                rows[next].land = edge.destination;
            }
            queue.push_back(Node{ next, node.hops + 1, used });
        }
    }
    gFileLoads = savedLoads;
    const auto placed = cache.emplace(start, std::move(rows));
    return placed.first->second;
}

auto zoneReach(const xi::ZoneId from, const xi::ZoneId to) -> std::optional<ZoneReach>
{
    const auto id = static_cast<uint16>(to);
    const auto& rows = reachFrom(from);
    if (id >= rows.size() || rows[id].hops < 1 || !spotSet(rows[id].land))
    {
        return std::nullopt;
    }
    return rows[id];
}

// S415 R34c/R34d: (bot, start zone, goal zone) rows whose party-type plan came back over the hop cap on a FRESH plan
// (partylocal::OverPairs). For 10 min partyWalkOver answers true for that bot and pair, so its callers that then travel()
// (follow, pfollow, the meet, a local recruit yank) take the instant move at once instead of planning again and holding
// on the hop deny. R34d (1): per bot, and never from a stalled replan (R34c's per-pair row let one bot move others).
namespace
{
partylocal::OverPairs gOverPairs;
constexpr int64       kOverPairHoldMs = 10 * 60 * 1000;
} // namespace

void noteOverPair(const CCharEntity* PChar, const Walk& walk)
{
    if (PChar == nullptr)
    {
        return;
    }
    const bool fresh = walk.blocked.empty() && walk.exitMiss.empty() && walk.rideMiss.empty();
    if (gOverPairs.note(PChar->id, static_cast<uint16>(PChar->getZone()), static_cast<uint16>(walk.goal), walk.tripWhat, fresh, tickMs(timer::now()), kOverPairHoldMs))
    {
        ShowInfoFmt("bots: {} {} -> {} over the hop cap on foot ({}): its party walks take the instant move for 10 min", PChar->getName(), zoneLabel(PChar->getZone()),
                    zoneLabel(walk.goal), walk.tripWhat);
    }
}

auto partyRouteNonFoot(const uint32 charId, const xi::ZoneId goal) -> bool
{
    const auto it = gNonFootPlans.find({ charId, static_cast<uint16>(goal) });
    return it != gNonFootPlans.end() && timer::now() - it->second <= kNonFootPlanTime;
}

auto partyWalkOver(const uint32 charId, const xi::ZoneId from, const xi::ZoneId goal) -> bool
{
    return gOverPairs.held(charId, static_cast<uint16>(from), static_cast<uint16>(goal), tickMs(timer::now()));
}

void noteHopDeny(const uint32 id, const xi::ZoneId from, const xi::ZoneId goal)
{
    if (id == 0)
    {
        return;
    }
    gHopDeny[hopDenyKey(id, static_cast<uint16>(from), static_cast<uint16>(goal))] =
        timer::now() + std::chrono::minutes(static_cast<std::chrono::minutes::rep>(moveHopMinutes()));
}

void pruneHopDeny(const timer::time_point now)
{
    for (auto it = gHopDeny.begin(); it != gHopDeny.end();)
    {
        if (now >= it->second)
        {
            it = gHopDeny.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void noteFreeRoadFailed(const uint32 charId)
{
    noteFreeRoad(charId);
}

void clearHopDeny(const uint32 charId)
{
    if (charId != 0)
    {
        const auto lo = static_cast<uint64>(charId) << 32;
        const auto hi = lo + (static_cast<uint64>(1) << 32);
        for (auto it = gHopDeny.lower_bound(lo); it != gHopDeny.end() && it->first < hi;)
        {
            it = gHopDeny.erase(it);
        }
        gShipDrop.erase(charId);
        gCityStuck.erase(charId);
        gOverPairs.clear(charId); // S415 R34d
    }
    pruneHopDeny(timer::now());
}

auto routeHopUntil(const uint32 charId, const xi::ZoneId from, const xi::ZoneId zone) -> timer::time_point
{
    const auto it = gHopDeny.find(hopDenyKey(charId, static_cast<uint16>(from), static_cast<uint16>(zone)));
    if (it == gHopDeny.end())
    {
        return {};
    }
    if (timer::now() >= it->second)
    {
        gHopDeny.erase(it);
        return {};
    }
    return it->second;
}

// WALKS2 fix round (item 5): recruitFootHops for a leader's own camp walk. Where the reach table says "no foot road" and
// this bot's walk to `camp` stands on the dead line's hop with UNBLOCK_GRANTS on, the line counts as one hop
// (partylocal::deadLineHops). Read by the head-out's last leg and progress test only; the reach tables are untouched.
auto campWalkFootHops(const CCharEntity* PChar, const xi::ZoneId camp) -> int
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return -1;
    }
    const int hops = recruitFootHops(camp, PChar->getZone(), ngStandY(PChar));
    if (hops >= 0)
    {
        return hops;
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || it->second.goal != camp || it->second.at >= it->second.hops.size())
    {
        return hops;
    }
    const auto& planned = it->second.hops[it->second.at];
    if (planned.kind != HopKind::Line || planned.line >= gEdges.size())
    {
        return hops;
    }
    const auto& edge = gEdges[planned.line];
    if (edge.from != PChar->getZone() || !partylocal::deadLine(static_cast<uint16>(edge.from), edge.tag, edge.lineId))
    {
        return hops;
    }
    return partylocal::deadLineHops(unblockGrantsOn(), true, edge.to == camp ? 0 : recruitFootHops(camp, edge.to));
}

auto routeHopHeld(const uint32 charId, const xi::ZoneId from, const xi::ZoneId zone, const timer::time_point tick) -> bool
{
    const auto until = routeHopUntil(charId, from, zone);
    return until != timer::time_point{} && tick < until;
}

// The zone-line half of resume(): past zones stay out, a paired return is not a shortcut,
// and the price is secondsAt plus the zone-change allowance. The home city also pays the
// walk from the middle of its gates to the line, which the old search left out.
// A dungeon is not a citizen road from any home. Jeuno's four zones are one city.
// The first hop from a Jeuno home is the walk from the far gate to the exit, the same edges
// resume() will walk, and a straight line past about 17.6 minutes is not offered.
// Other homes keep the last fifth. One search per home city. warmFootReach runs it at startup.
namespace
{
// A plan in the last fifth of the cap still turns back on the wall clock.
constexpr float kFootSlack = 1.25f;

// dist: seconds on foot from `from` (over the cap when unreached). hops: zone lines on that walk, -1 unreached.
// dist / hops: per zone (North Gustaberg: the nearer of its two nodes). nodeDist / nodeHops: per planner node (S415 R29:
// the zones, then North Gustaberg's terrace node at MAX_ZONEID), for a caller that knows where in the zone a bot stands.
struct FootRows
{
    std::vector<float> dist;
    std::vector<int>   hops;
    std::vector<float> nodeDist;
    std::vector<int>   nodeHops;
};

// S415 R29: footReach's node layout (one layer: no warps on foot).
auto footNodes() -> partylocal::NgNodes
{
    return partylocal::NgNodes{ static_cast<uint16>(MAX_ZONEID), false };
}

// One cache for every caller: citizen/shop plans and ZONE_PRESENCE use the default key
// (no dungeons, no [S] zones); a recruit walk keys its own rows.
struct FootKey
{
    uint16 zone{};
    uint32 minutes{};
    bool   dungeons{};
    bool   pastOpen{};
    bool   toward{};
    bool   meetFix{}; // MEET_WALK_FIX: the closed door pair is not a road. Off stays the old rows.
    bool   fullCap{}; // trust price: keep a road up to the hop cap, not the last-fifth slack
    auto   operator<(const FootKey& other) const -> bool
    {
        return std::tie(zone, minutes, dungeons, pastOpen, toward, meetFix, fullCap) <
               std::tie(other.zone, other.minutes, other.dungeons, other.pastOpen, other.toward, other.meetFix, other.fullCap);
    }
};

// S415 R34: the planner's line rules in footReach. A dead one-way line (Konschtat z304 -> Valkurm) is judged in the
// direction the walker crosses it (toward: the search runs from the goal, so backwards), and Oldton Movalpolos is a road
// only to itself and what lies behind it (R31 oldtonThrough; footReach used to let a recruit / camp reach cross it).
auto footLineClosed(const Edge& edge, const uint16 anchor, const uint16 at, const bool toward) -> bool
{
    const auto to   = static_cast<uint16>(edge.to);
    const bool dead = toward ? partylocal::deadBack(static_cast<uint16>(edge.from), to) : partylocal::deadLine(static_cast<uint16>(edge.from), edge.tag, edge.lineId);
    // LINE_CROSS_FIX: priced as the walks that may not take it. The other line to that zone keeps the pair open.
    return dead || (!toward && edge.cutOff) || partylocal::oldtonSealed(anchor, at, to);
}

auto footCache() -> std::map<FootKey, FootRows>&
{
    static std::map<FootKey, FootRows> cache;
    return cache;
}

// dungeons: a recruit walk may cross a dungeon (Ranguemont Pass from Beaucedine). Citizen and shop
// plans keep the default, which skips every edge into one.
// pastOpen: [S] zones are walkable (a recruit for a camp that is itself in the past).
// toward (S415 R34): the search runs from the GOAL outward (recruitFootHops / recruitRoadBlocked: walkers come to the camp),
// so a line it crosses A -> B is walked B -> A. A one-way dead line (partylocal::kDeadLines) is judged that way round.
auto footReach(const xi::ZoneId from, const bool dungeons = false, const bool pastOpen = false, const bool toward = false,
               const bool fullCap = false) -> const FootRows&
{
    using Key = FootKey;
    auto&                 cache = footCache();
    static const FootRows none;
    const auto            start   = static_cast<uint16>(from);
    const auto            minutes = moveHopMinutes();
    if (start >= MAX_ZONEID)
    {
        return none;
    }
    const Key key{ start, minutes, dungeons, pastOpen, toward, meetWalkFixOn(), fullCap };
    if (const auto it = cache.find(key); it != cache.end())
    {
        return it->second;
    }

    const float             cap    = static_cast<float>(minutes) * 60.0f;
    // S415 R34c (R34b audit): the Jeuno citizen's 1.7 slack is a walk OUT of a Jeuno home; a search toward a camp in
    // Jeuno is a walk in, at the ordinary slack.
    const bool jeuno = !toward && jeunoHome(from);
    // fullCap is the hop cap the "over the hop cap" line uses. The shared table still turns back in the last fifth.
    const float slack = [&]() -> float
    {
        if (fullCap)
        {
            return 1.0f;
        }
        if (jeuno)
        {
            return kJeunoSlack;
        }
        return kFootSlack;
    }();
    const float             inf   = cap + 1.0f;
    // S415 R29: one node per zone plus North Gustaberg's terrace (the planner's split). A search that starts in North
    // Gustaberg has no stand to pick a level by: both its nodes start at 0, as the one node did before.
    // S415 R34c: toward a camp with dungeons open, one tier per counted dungeon (at most kMaxRoadDungeons, the planner's).
    auto                    nodes = footNodes();
    const bool              counting = dungeons && toward;
    nodes.tiers                      = static_cast<uint8>(counting ? partylocal::kMaxRoadDungeons + 1 : 1);
    const auto              width = static_cast<std::size_t>(nodes.width());
    std::vector<float>      dist(width, inf);
    std::vector<int>        lines(width, -1);
    std::vector<position_t> entry(width);
    std::vector<int32>      via(width, -1);
    std::vector<uint8>      settled(width, 0);
    dist[start]  = 0.0f;
    lines[start] = 0;
    if (start == partylocal::kNorthGustaberg)
    {
        dist[nodes.terrace(false)]  = 0.0f;
        lines[nodes.terrace(false)] = 0;
    }

    loadZone(start, true);
    float cross = 0.0f;
    if (start < gExits.size())
    {
        position_t mid{};
        int        gates = 0;
        for (const auto ei : gExits[start])
        {
            if (ei >= gEdges.size())
            {
                continue;
            }
            const auto& origin = gEdges[ei].origin;
            mid.x += origin.x;
            mid.y += origin.y;
            mid.z += origin.z;
            ++gates;
        }
        if (gates > 1)
        {
            const auto n = static_cast<float>(gates);
            mid.x /= n;
            mid.y /= n;
            mid.z /= n;
            for (const auto ei : gExits[start])
            {
                if (ei >= gEdges.size())
                {
                    continue;
                }
                cross = std::max(cross, secondsAt(nullptr, mid, gEdges[ei].origin, false));
            }
        }
    }

    for (;;)
    {
        int   best     = -1;
        float bestCost = inf;
        for (uint16 i = 0; i < width; ++i)
        {
            if (settled[i] == 0 && dist[i] < bestCost)
            {
                best     = static_cast<int>(i);
                bestCost = dist[i];
            }
        }
        if (best < 0 || bestCost * slack > cap)
        {
            break;
        }
        const auto node   = static_cast<uint16>(best);
        const auto zoneId = nodes.zone(node);
        settled[node]     = 1;
        loadZone(zoneId, true);
        if (zoneId >= gExits.size())
        {
            continue;
        }
        // S415 R34c: toward a camp the walker crosses each line INTO this node's zone: a counted dungeon (not the camp's
        // zone, nor one the camp lies behind) moves the line's far end up a tier.
        const bool enterCounted = counting && dungeonZone(static_cast<xi::ZoneId>(zoneId)).value_or(false) && !partylocal::dungeonFree(zoneId, start);
        // MEET_WALK_FIX. A walker who entered one Sarutabaruta door cannot leave by the other.
        // A search that starts inside the ruins keeps both doors. Switch off: enteredPair stays empty.
        std::string enteredPair;
        if (meetWalkFixOn() && zoneId != start)
        {
            const auto came = via[node];
            if (came >= 0 && static_cast<std::size_t>(came) < gEdges.size())
            {
                enteredPair = gEdges[static_cast<std::size_t>(came)].tag;
            }
        }
        const auto pairClosed = [&](const Edge& edge) -> bool
        {
            return !enteredPair.empty() && meetwalk::crossClosed(zoneId, enteredPair, edge.tag);
        };
        int openExits = 0;
        for (const auto ei : gExits[zoneId])
        {
            if (ei >= gEdges.size())
            {
                continue;
            }
            const Edge edge = gEdges[ei];
            if (!pastOpen && pastZone(edge.to))
            {
                continue;
            }
            // resume() skips a dungeon door on every citizen trip. footReach is that offer.
            if (!dungeons && dungeonZone(edge.to).value_or(false))
            {
                continue;
            }
            if (footLineClosed(edge, start, zoneId, toward))
            {
                continue;
            }
            if (pairClosed(edge))
            {
                continue;
            }
            if (static_cast<uint16>(edge.to) >= MAX_ZONEID)
            {
                continue;
            }
            const auto next = nodes.lineTarget(node, edge.tag, static_cast<uint16>(edge.to), edge.destination.y, enterCounted);
            if (!next || settled[*next] != 0)
            {
                continue;
            }
            ++openExits;
        }
        const auto viaEdge = via[node];
        for (const auto ei : gExits[zoneId])
        {
            if (ei >= gEdges.size())
            {
                continue;
            }
            const Edge edge = gEdges[ei];
            // A present-day town is not reached by walking into a [S] zone. resume() skips the same edges.
            if (!pastOpen && pastZone(edge.to))
            {
                continue;
            }
            if (!dungeons && dungeonZone(edge.to).value_or(false))
            {
                continue;
            }
            if (footLineClosed(edge, start, zoneId, toward))
            {
                continue;
            }
            if (pairClosed(edge))
            {
                continue;
            }
            if (static_cast<uint16>(edge.to) >= MAX_ZONEID)
            {
                continue;
            }
            // S415 R29: a North Gustaberg line leaves only from its own level and lands on the level its landing y picks.
            const auto target = nodes.lineTarget(node, edge.tag, static_cast<uint16>(edge.to), edge.destination.y, enterCounted);
            if (!target || settled[*target] != 0)
            {
                continue;
            }
            const auto next = *target;
            // The door just used, taken backwards, does not move the bot. resume() skips it when another exit is open.
            if (viaEdge >= 0 && static_cast<std::size_t>(viaEdge) < gEdges.size() && pairedDoor(gEdges[static_cast<std::size_t>(viaEdge)], edge) && openExits > 1)
            {
                continue;
            }
            float step = kZoneSeconds;
            if (zoneId == start && jeuno)
            {
                // The citizen can be at the opposite gate. The midpoint of the three Lower Jeuno
                // lines is not that walk, and it is not the walk resume() prices from the character.
                position_t standAt = edge.origin;
                float      far    = 0.0f;
                bool       have   = false;
                for (const auto oi : gExits[start])
                {
                    if (oi >= gEdges.size() || oi == ei)
                    {
                        continue;
                    }
                    const auto sec = secondsAt(nullptr, gEdges[oi].origin, edge.origin, false);
                    if (!have || sec > far)
                    {
                        have    = true;
                        far     = sec;
                        standAt = gEdges[oi].origin;
                    }
                }
                step = (have ? secondsAt(nullptr, standAt, edge.origin, false) : cross) + kZoneSeconds;
            }
            else if (zoneId == start)
            {
                step = cross + kZoneSeconds;
            }
            else if (spotSet(entry[node]) && spotSet(edge.origin))
            {
                step = secondsAt(nullptr, entry[node], edge.origin, false) + kZoneSeconds;
            }
            const float nextCost = dist[node] + step;
            if (nextCost < dist[next] && nextCost * slack <= cap)
            {
                dist[next]  = nextCost;
                lines[next] = lines[node] + 1;
                entry[next] = edge.destination;
                via[next]   = static_cast<int32>(ei);
            }
        }
    }
    // S415 R34c: per node, the best of its tiers (the cheapest road with at most kMaxRoadDungeons counted dungeons).
    const auto         inner = static_cast<std::size_t>(nodes.inner());
    std::vector<float> nodeDist(dist.begin(), dist.begin() + static_cast<std::ptrdiff_t>(inner));
    std::vector<int>   nodeLines(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(inner));
    for (std::size_t i = inner; i < width; ++i)
    {
        const auto n = i % inner;
        if (dist[i] < nodeDist[n])
        {
            nodeDist[n]  = dist[i];
            nodeLines[n] = lines[i];
        }
    }
    // Per zone: North Gustaberg is the nearer of its two nodes (a caller with no stand to judge by).
    std::vector<float> zoneDist(nodeDist.begin(), nodeDist.begin() + MAX_ZONEID);
    std::vector<int>   zoneLines(nodeLines.begin(), nodeLines.begin() + MAX_ZONEID);
    const auto         terrace = nodes.terrace(false);
    if (nodeDist[terrace] < zoneDist[partylocal::kNorthGustaberg])
    {
        zoneDist[partylocal::kNorthGustaberg]  = nodeDist[terrace];
        zoneLines[partylocal::kNorthGustaberg] = nodeLines[terrace];
    }
    const auto placed = cache.emplace(key, FootRows{ std::move(zoneDist), std::move(zoneLines), std::move(nodeDist), std::move(nodeLines) });
    return placed.first->second;
}
} // namespace

auto nearestZoneLine(const CCharEntity* PChar) -> std::optional<position_t>
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return std::nullopt;
    }
    const auto id = static_cast<uint16>(PChar->getZone());
    // Load first. The loop only copies a position, so a later load cannot free it.
    loadZone(id, true);
    if (id >= gExits.size())
    {
        return std::nullopt;
    }
    position_t chosen{};
    float      best = 0.0f;
    bool       found = false;
    for (const auto ei : gExits[id])
    {
        if (ei >= gEdges.size())
        {
            continue;
        }
        const auto& edge = gEdges[ei];
        // A flee that walks into a Wings of the Goddess line is not a way out.
        if (pastZone(edge.to))
        {
            continue;
        }
        const float away = distance(PChar->loc.p, edge.origin);
        if (!found || away < best)
        {
            found  = true;
            best   = away;
            chosen = edge.origin;
        }
    }
    if (!found)
    {
        return std::nullopt;
    }
    return chosen;
}

auto onFootWithinCap(const xi::ZoneId from, const xi::ZoneId to) -> bool
{
    return onFootWithinCap(from, to, false);
}

// S415 R51e: dungeons open or not (the default caller keeps the citizen/shop rule: no dungeon road).
auto onFootWithinCap(const xi::ZoneId from, const xi::ZoneId to, const bool dungeons) -> bool
{
    if (from == to)
    {
        return true;
    }
    const auto  id   = static_cast<uint16>(to);
    const auto& dist = footReach(from, dungeons).dist;
    const float cap  = static_cast<float>(moveHopMinutes()) * 60.0f;
    return id < dist.size() && dist[id] <= cap;
}

// CAMP_TABLE_WIKI (review round): the goal zones a party walks to on foot, dungeons open ([S] closed), each leg inside
// the hop cap: from the starts, then on from every goal zone already reached (a party walks camp to camp). One footReach
// per start or reached goal; each is cached for the planner too.
auto footReachChain(const std::vector<xi::ZoneId>& starts, const std::vector<xi::ZoneId>& goals) -> std::set<xi::ZoneId>
{
    std::set<xi::ZoneId>    reached;
    std::set<xi::ZoneId>    expanded;
    std::vector<xi::ZoneId> queue(starts.begin(), starts.end());
    const float             cap = static_cast<float>(moveHopMinutes()) * 60.0f;
    while (!queue.empty())
    {
        const auto from = queue.back();
        queue.pop_back();
        if (!expanded.insert(from).second)
        {
            continue;
        }
        const auto& rows = footReach(from, true);
        for (const auto goal : goals)
        {
            if (reached.contains(goal))
            {
                continue;
            }
            const auto id = static_cast<uint16>(goal);
            if (goal == from || (id < rows.dist.size() && id < rows.hops.size() && rows.hops[id] >= 0 && rows.dist[id] <= cap))
            {
                reached.insert(goal);
                queue.push_back(goal);
            }
        }
    }
    return reached;
}

auto recruitFootHops(const xi::ZoneId camp, const xi::ZoneId at, const std::optional<float> atY) -> int
{
    if (camp == at)
    {
        return 0;
    }
    const auto  id   = static_cast<uint16>(at);
    // A camp in the past is walked through [S] zones (blocksPast lets a recruit for it cross them).
    const auto& rows = footReach(camp, true, pastZone(camp), true);
    const float cap  = static_cast<float>(moveHopMinutes()) * 60.0f;
    // S415 R29: a bot standing in North Gustaberg is on the node its y picks (the planner's split), so a lowland leader's
    // reach to a Konschtat camp is the walk round by South Gustaberg's west line, as the planner prices it.
    if (atY && id < MAX_ZONEID)
    {
        const auto node = footNodes().nodeOf(id, false, *atY);
        if (node >= rows.nodeDist.size() || node >= rows.nodeHops.size() || rows.nodeDist[node] > cap)
        {
            return -1;
        }
        return rows.nodeHops[node];
    }
    if (id >= rows.dist.size() || id >= rows.hops.size() || rows.dist[id] > cap)
    {
        return -1;
    }
    return rows.hops[id];
}

namespace
{
// PARTY_CAMP_ROAD_FIX: the old rule (every walk's stalls) would have closed this road; the party row keeps it.
// Camp pick: "bots: <leader>'s party camp road kept: <zone> (from <zone>; line <tag> +<s>s from other walks, party walks +<p>s)".
// Invite (round 2): "bots: <candidate> invite road kept: <meet zone> (from <zone>; line <tag> +<s>s from other walks, party walks +<p>s)".
void noteCampRoadKept(const CCharEntity* PChar, const xi::ZoneId camp, const Edge& line, const float allPen, const float partyPen, const int64 nowMs,
                      const bool campPick)
{
    static std::map<std::pair<uint32, uint16>, int64> saidCamp;
    static std::map<std::pair<uint32, uint16>, int64> saidInvite;
    auto& said = campPick ? saidCamp : saidInvite;
    auto& last = said[{ PChar->id, static_cast<uint16>(camp) }];
    if (!roadpen::keptSayDue(last, nowMs))
    {
        return;
    }
    last = nowMs;
    ShowInfoFmt("bots: {}{} road kept: {} (from {}; line {} +{:.0f}s from other walks, party walks +{:.0f}s)", PChar->getName(),
                campPick ? "'s party camp" : " invite", zoneLabel(camp), zoneLabel(PChar->getZone()), line.tag, allPen, partyPen);
    if (said.size() > 4096)
    {
        std::erase_if(said, [&](const auto& row) { return !roadpen::keptSayDue(row.second, nowMs); });
    }
}
} // namespace

// S415 R15 PARTY_LOCAL_FIRST: a far candidate whose every line toward the meet (the exits of its node one foot hop
// nearer, recruitFootHops from the meet) is penalised by LineStall. Empty: not blocked (also when the zone has no walk
// to the meet inside the cap: the recruit gate already judges that). S415 R29: North Gustaberg is judged on the node
// the candidate stands on (footReach's split, the planner's): its lowland's road to Konschtat is the one by South
// Gustaberg's west line, not blocked (R28's "off the terrace" refusal is gone).
auto recruitRoadBlocked(const CCharEntity* PCand, const xi::ZoneId meet, const bool campPick) -> std::string_view
{
    if (PCand == nullptr || PCand->loc.zone == nullptr || static_cast<uint16>(meet) == 0)
    {
        return {};
    }
    const auto at = PCand->getZone();
    if (at == meet)
    {
        return {};
    }
    const float standY = ngStandY(PCand); // S415 R30 (1): the level it entered North Gustaberg on
    const int   hops   = recruitFootHops(meet, at, standY);
    const auto zone = zoneIndex(at);
    if (hops <= 0 || zone < 0 || static_cast<std::size_t>(zone) >= gExits.size())
    {
        return {};
    }
    const auto& rows   = footReach(meet, true, pastZone(meet), true);
    const auto  nodes  = footNodes();
    const auto  from   = nodes.nodeOf(static_cast<uint16>(zone), false, standY);
    const float cap    = static_cast<float>(moveHopMinutes()) * 60.0f;
    const auto  nowMs  = tickMs(timer::now());
    int         toward = 0;
    // PARTY_CAMP_ROAD_FIX: the camp pick and (round 2) the recruit/invite gate judge each line by its party-walk row;
    // the first penalised line is named in the "road kept" line when only the old (all-walk) row would have closed it.
    const bool  partyRow = roadpen::partyRowJudges(partyCampRoadFixOn(), campPick);
    bool        oldOpen  = false;
    bool        newOpen  = false;
    const Edge* named    = nullptr;
    float       namedAll = 0.0f;
    float       namedPty = 0.0f;
    for (const auto ei : gExits[static_cast<std::size_t>(zone)])
    {
        if (ei >= gEdges.size())
        {
            continue;
        }
        const auto& edge = gEdges[ei];
        if (edge.to == at || static_cast<uint16>(edge.to) >= MAX_ZONEID)
        {
            continue;
        }
        // S415 R34: the candidate walks this line forward: not a dead one, and not into Oldton unless the meet is there.
        if (partylocal::deadLine(static_cast<uint16>(edge.from), edge.tag, edge.lineId) ||
            partylocal::oldtonThrough(static_cast<uint16>(edge.to), static_cast<uint16>(meet), static_cast<uint16>(edge.from)))
        {
            continue;
        }
        const auto next = nodes.lineTarget(from, edge.tag, static_cast<uint16>(edge.to), edge.destination.y);
        if (!next || *next >= rows.nodeHops.size() || rows.nodeDist[*next] > cap || rows.nodeHops[*next] != hops - 1)
        {
            continue;
        }
        ++toward;
        if (!partyRow)
        {
            if (linePenalty(ei, nowMs) > 0.0f)
            {
                continue;
            }
            return {};
        }
        const float all = linePenalty(ei, nowMs);
        const float pty = partyLinePenalty(ei, nowMs);
        if (all > 0.0f && named == nullptr)
        {
            named    = &edge;
            namedAll = all;
            namedPty = pty;
        }
        oldOpen = oldOpen || !(all > 0.0f);
        newOpen = newOpen || !(roadpen::campLinePenalty(partyRow, all, pty) > 0.0f);
    }
    if (toward == 0)
    {
        return {};
    }
    if (partyRow && newOpen)
    {
        if (!oldOpen && named != nullptr)
        {
            noteCampRoadKept(PCand, meet, *named, namedAll, namedPty, nowMs, campPick);
        }
        return {};
    }
    return "only road crosses a penalised zone line";
}

auto footReachCached(const xi::ZoneId from) -> bool
{
    const auto start = static_cast<uint16>(from);
    // footReach answers an out-of-range zone without a search.
    if (start >= MAX_ZONEID)
    {
        return true;
    }
    // The default key: the one ZONE_PRESENCE and warmFootReachFrom use.
    return footCache().contains(FootKey{ start, moveHopMinutes(), false, false, false, meetWalkFixOn() });
}

// S415 R51e: the dungeons-open key (farmZoneBlocked).
auto footReachCached(const xi::ZoneId from, const bool dungeons) -> bool
{
    const auto start = static_cast<uint16>(from);
    if (start >= MAX_ZONEID)
    {
        return true;
    }
    return footCache().contains(FootKey{ start, moveHopMinutes(), dungeons, false, false, meetWalkFixOn() });
}

auto farmFootHops(const xi::ZoneId from, const xi::ZoneId to) -> int
{
    if (from == to)
    {
        return 0;
    }
    if (!footReachCached(from, true))
    {
        return -1;
    }
    const auto  id   = static_cast<uint16>(to);
    const auto& rows = footReach(from, true);
    const float cap  = static_cast<float>(moveHopMinutes()) * 60.0f;
    if (id >= rows.dist.size() || id >= rows.hops.size() || rows.dist[id] > cap || rows.hops[id] < 0)
    {
        return -1;
    }
    return rows.hops[id];
}

auto farmStuckBans() -> farmloop::StuckBans<timer::time_point>&
{
    static farmloop::StuckBans<timer::time_point> book;
    return book;
}

namespace
{
auto farmPlanEntry(const Walk& walk) -> uint32
{
    const auto goal = static_cast<uint16>(walk.goal);
    for (const auto& hop : walk.hops)
    {
        if (hop.kind != HopKind::Line || hop.line >= gEdges.size())
        {
            continue;
        }
        const auto&             edge  = gEdges[hop.line];
        const farmloop::PlanHop row{ .line = edge.lineId, .enters = static_cast<uint16>(edge.to) };
        const auto              entry = farmloop::planEntryLine(std::span<const farmloop::PlanHop>(&row, 1), goal);
        if (entry != 0)
        {
            return entry;
        }
    }
    return 0;
}
} // namespace

void clearFarmApproach(Bot& bot)
{
    if (!farmWalkFixOn())
    {
        return;
    }
    bot.farmApproachItem = 0;
    bot.farmApproachZone = 0;
    bot.farmApproachLine = 0;
}

auto farmLineBanned(const uint32 charId, const uint16 item, const uint16 zone, const uint32 line, const timer::time_point now) -> bool
{
    if (!farmWalkFixOn() || line == 0)
    {
        return false;
    }
    const auto row = farmloop::Ban{ .item = item, .zone = zone, .line = line };
    return farmStuckBans().banned(charId, row, now);
}

auto farmZoneBanned(const uint32 charId, const uint16 item, const uint16 zone, const timer::time_point now) -> bool
{
    if (!farmWalkFixOn())
    {
        return false;
    }
    return farmStuckBans().bannedZone(charId, item, zone, now);
}

auto farmEntryLine(const xi::ZoneId from, const xi::ZoneId to, const position_t& at) -> uint32
{
    const auto start = static_cast<uint16>(from);
    const auto goal  = static_cast<uint16>(to);
    if (start >= MAX_ZONEID || goal >= MAX_ZONEID || start == goal)
    {
        return 0;
    }
    loadZone(start, true);
    if (start >= gExits.size())
    {
        return 0;
    }

    uint32 closest = 0;
    float  best    = 0.0f;
    bool   have    = false;
    for (const auto ei : gExits[start])
    {
        if (ei >= gEdges.size())
        {
            continue;
        }
        const auto& edge = gEdges[ei];
        if (static_cast<uint16>(edge.to) != goal || pastZone(edge.to) || edge.cutOff)
        {
            continue;
        }
        const float away = distance(at, edge.origin, true);
        if (!have || away < best)
        {
            have    = true;
            best    = away;
            closest = edge.lineId;
        }
    }
    if (have)
    {
        return closest;
    }

    // No door in this zone. The line that first enters the goal, a few dozen zones out.
    std::array<uint8, MAX_ZONEID>  seen{};
    std::array<uint16, MAX_ZONEID> queue{};
    seen[start] = 1;
    int head    = 0;
    int tail    = 0;
    queue[tail] = start;
    ++tail;
    int expanded = 0;
    while (head < tail && expanded < 64)
    {
        const auto zone = queue[head];
        ++head;
        ++expanded;
        loadZone(zone, true);
        if (zone >= gExits.size())
        {
            continue;
        }
        for (const auto ei : gExits[zone])
        {
            if (ei >= gEdges.size())
            {
                continue;
            }
            const auto& edge = gEdges[ei];
            const auto  next = static_cast<uint16>(edge.to);
            if (next >= MAX_ZONEID || seen[next] != 0 || pastZone(edge.to) || edge.cutOff)
            {
                continue;
            }
            seen[next] = 1;
            if (next == goal)
            {
                return edge.lineId;
            }
            if (tail < static_cast<int>(queue.size()))
            {
                queue[tail] = next;
                ++tail;
            }
        }
    }
    return 0;
}

// Direct doors from `from` into `to`. Empty when the bot is already in `to`, or this zone has none.
// Does not search outward: that is farmEntryLine, and only a pick with no direct door calls it.
auto farmDirectDoors(const xi::ZoneId from, const xi::ZoneId to, const position_t& at) -> std::vector<farmloop::Door>
{
    std::vector<farmloop::Door> doors;
    const auto                  start = static_cast<uint16>(from);
    const auto                  goal  = static_cast<uint16>(to);
    if (start >= MAX_ZONEID || goal >= MAX_ZONEID || start == goal)
    {
        return doors;
    }
    loadZone(start, true);
    if (start >= gExits.size())
    {
        return doors;
    }
    for (const auto ei : gExits[start])
    {
        if (ei >= gEdges.size())
        {
            continue;
        }
        const auto& edge = gEdges[ei];
        if (static_cast<uint16>(edge.to) != goal || pastZone(edge.to) || edge.cutOff)
        {
            continue;
        }
        doors.push_back(farmloop::Door{ .line = edge.lineId, .away = distance(at, edge.origin, true) });
    }
    return doors;
}

auto farmZoneSkipped(const uint32 charId, const uint16 item, const xi::ZoneId from, const xi::ZoneId to, const position_t& at, const timer::time_point now) -> bool
{
    if (!farmWalkFixOn() || charId == 0 || item == 0)
    {
        return false;
    }
    auto& book = farmStuckBans();
    if (!book.hasLive(charId, now))
    {
        return false;
    }
    book.notePick(charId, now);
    const auto zone   = static_cast<uint16>(to);
    const bool wide   = book.zoneWide(charId, item, zone, now);
    const auto listed = book.linesOf(charId, item, zone, now);
    const auto banned = std::span<const std::uint32_t>(listed.lines.data(), listed.n);
    std::vector<farmloop::Door> doors;
    uint32                      far = 0;
    if (!wide && from != to)
    {
        doors = farmDirectDoors(from, to, at);
        if (doors.empty())
        {
            far = farmEntryLine(from, to, at);
        }
    }
    const bool any = book.bannedZone(charId, item, zone, now);
    return farmloop::dropFarmZone(doors, banned, wide, far, any);
}

void noteFarmStuckBan(CCharEntity* PChar, const uint16 item, const uint16 zone, const uint16 approachItem, const uint16 approachZone, const uint32 approachLine,
                      const timer::time_point tick)
{
    if (!farmWalkFixOn() || PChar == nullptr || item == 0 || zone == 0)
    {
        return;
    }
    uint32 planEntry = 0;
    if (const auto it = gWalks.find(PChar->id); it != gWalks.end() && it->second.used && it->second.tripWhat == "farm" && static_cast<uint16>(it->second.goal) == zone)
    {
        planEntry = farmPlanEntry(it->second);
    }
    uint32 stored = 0;
    if (approachItem == item && approachZone == zone)
    {
        stored = approachLine;
    }
    const auto line = farmloop::stuckBanLine(planEntry, stored);
    const auto row  = farmloop::Ban{ .item = item, .zone = zone, .line = line };
    if (!farmStuckBans().ban(PChar->id, row, tick))
    {
        return;
    }
    if (line == 0)
    {
        ShowInfoFmt("bots: {} farm ban: item {} via any door in {} (2 h)", PChar->getName(), item, zoneLabel(static_cast<xi::ZoneId>(zone)));
        return;
    }
    ShowInfoFmt("bots: {} farm ban: item {} via {} in {} (2 h)", PChar->getName(), item, tagOf(line), zoneLabel(static_cast<xi::ZoneId>(zone)));
}

auto trustFootPrice(const xi::ZoneId from, const xi::ZoneId to, const bool fill) -> TrustFootPrice
{
    TrustFootPrice out;
    if (from == to)
    {
        out.known   = true;
        out.minutes = 0;
        return out;
    }
    const auto start = static_cast<uint16>(from);
    const auto goal  = static_cast<uint16>(to);
    if (start >= MAX_ZONEID || goal >= MAX_ZONEID)
    {
        return out;
    }
    const auto minutes = moveHopMinutes();
    const bool warm    = footCache().contains(FootKey{ start, minutes, true, false, false, meetWalkFixOn(), true });
    if (!warm && !fill)
    {
        return out;
    }
    if (!warm)
    {
        out.filled = true;
    }
    const auto& rows = footReach(from, true, false, false, true);
    if (goal >= rows.dist.size() || goal >= rows.hops.size())
    {
        return out;
    }
    const float cap = static_cast<float>(minutes) * 60.0f;
    const float sec = rows.dist[goal];
    out.known       = true;
    out.unreachable = rows.hops[goal] < 0;
    out.over        = trustwalk::priceOverSec(sec, cap) || out.unreachable;
    out.minutes     = trustwalk::priceMinutes(sec);
    if (out.over && out.minutes < static_cast<int>(minutes))
    {
        out.minutes = static_cast<int>(minutes);
    }
    return out;
}

void warmFootReachFrom(const xi::ZoneId from)
{
    (void)footReach(from);
}

void warmFootReach()
{
    // Citizen anchors. Filling these here keeps the first visit off the tick.
    static constexpr xi::ZoneId kHomes[] = {
        xi::ZoneId::SouthernSanDoria, xi::ZoneId::BastokMarkets, xi::ZoneId::WindurstWoods, xi::ZoneId::LowerJeuno, xi::ZoneId::Selbina,
        xi::ZoneId::Mhaura,           xi::ZoneId::Kazham,        xi::ZoneId::Norg,          xi::ZoneId::Rabao,
    };
    for (const auto home : kHomes)
    {
        (void)footReach(home);
    }
}

auto routeDebug(const uint32 charId) -> std::string
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return "no route";
    }
    const auto& walk = it->second;
    std::string detour;
    if (walk.touch.phase == TouchPhase::Going || walk.touch.phase == TouchPhase::Waiting)
    {
        detour = walk.touch.guide ? std::string(", detour to a survival guide") : fmt::format(", detour to home point {}", walk.touch.index);
    }
    const auto stalled = walk.progressOn ? stallSeconds(walk) : 0u;
    return fmt::format("{} hop {}/{}{}{}", walk.tripWhat.empty() ? std::string("walk") : walk.tripWhat, walk.at + 1, walk.hops.size(), detour,
                       stalled > 0 ? fmt::format(", stalled {}s", stalled) : std::string());
}

void dropRoute(const uint32 charId)
{
    eraseWalk(charId);
    // The path row outlives the route. forgetPathTrack is logout and handoff only: a give-up
    // (blocked, pending, strikes, the stuck timers, the aside) has to still be there when
    // abandonStuck reads takeStuck or a later walk asks walkBlocked. The query text is the
    // part that belongs to the route that just ended. A give-up keeps its own reason.
    clearPathResult(charId);
    // Arrival and an ended trip forget the denial. A stand that is still holding the goal keeps
    // its row: that path erases nothing through here.
    gShipDrop.erase(charId);
}

void noteGapCensus(const timer::time_point tick)
{
    gapCensus(tick);
    rideCensus(tick);
}

void forgetRideTrip(const uint32 charId)
{
    if (charId == 0)
    {
        return;
    }
    // Before endRoute. That call still sees the character, so it would file the trip as a walk the caller dropped
    // and leave the row for the next plan. A logout or handoff closes it here instead.
    if (const auto drop = gRideLedger.leave(charId, "walk ended by its caller (bot not on this map: logout or handoff)"))
    {
        logRideDrop(*drop);
    }
}

void noteRideAshore(const uint32 charId, const uint16 zone, const bool dead)
{
    landRideAshore(charId, !onAnyVoyage(zone), dead);
}

auto onVoyageZone(const uint16 zone) -> bool
{
    return onAnyVoyage(zone);
}

namespace
{

struct FlipRow
{
    arbiter::FlipClock clock{};
    timer::time_point  logged{};
};

uint32                              gArbiterRefused{};
arbiter::RefusedPairs               gArbiterPairs;
std::map<uint32, timer::time_point> gArbiterRefusedAt;
std::map<uint32, timer::time_point> gArbiterHandoverAt;
std::map<uint32, FlipRow>           gArbiterFlips;

auto takeWalkId() -> uint32
{
    static uint32 next = 1;
    const auto    id   = next;
    if (next != 0xFFFFFFFFu)
    {
        ++next;
    }
    return id;
}

auto heldKind(const Walk& walk) -> arbiter::PlanKind
{
    if (walk.owner.kind != arbiter::PlanKind::None)
    {
        return walk.owner.kind;
    }
    return arbiter::kindOf(walk.tripWhat);
}

void stampOwner(Walk& walk)
{
    if (!walk.used)
    {
        return;
    }
    const auto kind = arbiter::kindOf(walk.tripWhat);
    if (kind == arbiter::PlanKind::None)
    {
        return;
    }
    if (walk.owner.walkId != 0 && walk.owner.kind == kind)
    {
        return;
    }
    walk.owner.kind   = kind;
    walk.owner.walkId = takeWalkId();
}

auto callerKind(const std::string_view what) -> arbiter::PlanKind
{
    if (what.empty())
    {
        return arbiter::PlanKind::None;
    }
    return arbiter::kindOf(what);
}

// A used walk this caller does not own. goalMismatch also requires the walk's goal is not `zone`.
auto foreignWalk(const uint32 charId, const std::string_view what, const bool goalMismatch, const xi::ZoneId zone) -> bool
{
    if (!planArbiterA())
    {
        return false;
    }
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return false;
    }
    if (goalMismatch && it->second.goal == zone)
    {
        return false;
    }
    return !arbiter::sameFamily(heldKind(it->second), callerKind(what));
}

void noteHandover(CCharEntity* PChar, const arbiter::PlanKind from, const arbiter::PlanKind to, const std::string_view why)
{
    if (PChar == nullptr || from == to || from == arbiter::PlanKind::None || to == arbiter::PlanKind::None)
    {
        return;
    }
    const auto now = timer::now();
    auto&      at  = gArbiterHandoverAt[PChar->id];
    if (at != timer::time_point{} && now < at + std::chrono::minutes(10))
    {
        return;
    }
    at = now;
    ShowInfoFmt("bots: {} owner {} -> {} ({})", PChar->getName(), arbiter::kindName(from), arbiter::kindName(to), why);
}

// True: more than 3 fresh restarts already landed this minute, so the walk stays.
// The line is once per bot per 10 minutes.
auto keepOwnerFlip(CCharEntity* PChar, const arbiter::PlanKind from, const arbiter::PlanKind to, const timer::time_point tick) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    auto&      row  = gArbiterFlips[PChar->id];
    const bool keep = arbiter::noteFlip(row.clock, tickMs(tick));
    if (!keep)
    {
        return false;
    }
    const auto now = timer::now();
    if (row.logged != timer::time_point{} && now < row.logged + std::chrono::minutes(10))
    {
        return true;
    }
    row.logged = now;
    ShowInfoFmt("bots: {} owner flip {}/{}", PChar->getName(), arbiter::kindName(from), arbiter::kindName(to));
    return true;
}

void noteRefused(const uint32 charId, const arbiter::PlanKind asker, const arbiter::PlanKind holder)
{
    ++gArbiterRefused;
    gArbiterPairs.note(charId, asker, holder);
    const auto now = timer::now();
    auto&      at  = gArbiterRefusedAt[charId];
    if (at != timer::time_point{} && now < at + std::chrono::minutes(10))
    {
        return;
    }
    at = now;
    if (const auto* PChar = zoneutils::GetChar(charId); PChar != nullptr)
    {
        ShowInfoFmt("bots: {} {} tried to end {}'s walk", PChar->getName(), arbiter::kindName(asker), arbiter::kindName(holder));
        return;
    }
    ShowInfoFmt("bots: {} {} tried to end {}'s walk", charId, arbiter::kindName(asker), arbiter::kindName(holder));
}

auto liveOf(const Bot& bot) -> arbiter::OwnerLive
{
    arbiter::OwnerLive live;
    live.mission   = bot.mission.has_value();
    live.hourglass = bot.hourglass.has_value();
    live.bag       = bot.bag.has_value();
    live.party     = bot.partyMeet.has_value();
    live.huntHelp  = huntHelpActive(bot.charId);
    live.subhelp   = subhelpOnJob(bot.charId) || subhelpTaken(bot.charId);
    live.farm      = bot.activity == Activity::Farm;
    live.solo      = bot.activity == Activity::Solo;
    live.seeking   = bot.activity == Activity::Seeking;
    live.gather    = bot.gather.has_value() || bot.activity == Activity::Gather;
    live.fish      = bot.fishing.has_value() || bot.activity == Activity::Fish;
    live.craft     = bot.crafting.has_value() || bot.activity == Activity::Craft;
    live.bazaar    = bot.bazaar.has_value() || bot.activity == Activity::Bazaar;
    live.auction   = bot.auction.has_value() || bot.activity == Activity::Auction;
    return live;
}

void pruneArbiterTimes(std::map<uint32, timer::time_point>& rows, const timer::time_point now)
{
    for (auto it = rows.begin(); it != rows.end();)
    {
        if (it->second == timer::time_point{} || now >= it->second + std::chrono::minutes(10))
        {
            it = rows.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

} // namespace

void endRoute(const uint32 charId)
{
    dropRoute(charId);
    gFallback.erase(charId);
    gClosedHold.erase(charId);
    // The stamp only changes a search inside the gap. Older rows are one per character that ever
    // searched, and nothing else drops them. A stamp still inside the gap stays, so the next
    // search keeps waiting. Sweeping on every call would walk the map once per route.
    const auto now = timer::now();
    static timer::time_point swept;
    if (swept == timer::time_point{} || now >= swept + kMemberSearchGap)
    {
        swept = now;
        for (auto it = gMemberSearch.begin(); it != gMemberSearch.end();)
        {
            if (now >= it->second + kMemberSearchGap)
            {
                it = gMemberSearch.erase(it);
            }
            else
            {
                ++it;
            }
        }
        pruneHopDeny(now);
        for (auto it = gShipDrop.begin(); it != gShipDrop.end();)
        {
            if (it->second.at == timer::time_point{} || now >= it->second.at + std::chrono::minutes(3))
            {
                it = gShipDrop.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
}

void endRoute(const uint32 charId, const arbiter::PlanKind kind)
{
    if (!planArbiterA())
    {
        endRoute(charId);
        return;
    }
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        endRoute(charId);
        return;
    }
    auto& walk = it->second;
    if (walk.owner.walkId == 0 || walk.owner.kind == arbiter::PlanKind::None)
    {
        auto labeled = arbiter::kindOf(walk.tripWhat);
        if (labeled == arbiter::PlanKind::None)
        {
            labeled = arbiter::PlanKind::Other;
        }
        walk.owner.kind   = labeled;
        walk.owner.walkId = takeWalkId();
    }
    arbiter::Owner asker;
    asker.kind = kind;
    if (arbiter::endAllowed(walk.owner, asker))
    {
        endRoute(charId);
        return;
    }
    // No bot in this tick: treat the holder as live, so a real clash is not hidden.
    bool holderLive = true;
    if (const auto* who = missionBot(charId); who != nullptr)
    {
        holderLive = !arbiter::orphaned(walk.owner.kind, liveOf(*who));
    }
    if (arbiter::refusedClash(kind, walk.owner.kind, holderLive))
    {
        noteRefused(charId, kind, walk.owner.kind);
    }
}

void endQuietWalk(const uint32 charId, const arbiter::PlanKind kind)
{
    if (!planArbiterA())
    {
        endRoute(charId);
        return;
    }
    // No walk: the old endRoute(kind) still cleared the fallback, and it did not log.
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        endRoute(charId);
        return;
    }
    endOwnedWalk(charId, kind);
}

void endOwnedWalk(const uint32 charId, const arbiter::PlanKind kind)
{
    if (!planArbiterA() || kind == arbiter::PlanKind::None || kind == arbiter::PlanKind::Other)
    {
        return;
    }
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return;
    }
    // Not a steal. Another owner's walk stays, and that is not a refused end.
    if (heldKind(it->second) != kind)
    {
        return;
    }
    endRoute(charId);
}

void noteRouteCaller(CCharEntity* PChar, const std::string_view label)
{
    if (!planArbiterA() || PChar == nullptr || label.empty())
    {
        return;
    }
    // The walk lookup is the cheap check. kindOf is a label walk, and most calls have no unstamped walk.
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || !it->second.used || it->second.owner.walkId != 0)
    {
        return;
    }
    const auto kind = arbiter::kindOf(label);
    if (kind == arbiter::PlanKind::None || kind == arbiter::PlanKind::Other)
    {
        return;
    }
    if (arbiter::kindOf(it->second.tripWhat) != kind)
    {
        return;
    }
    stampOwner(it->second);
}

void noteArbiterCensus(const timer::time_point tick)
{
    static timer::time_point next{};
    if (!planArbiterA())
    {
        // Off clears the clock, so the next time the switch is on it arms a fresh hour.
        // The pair set and the refused count go too, or the next hour counts them again.
        next = {};
        arbiter::clearRefusedHour(gArbiterRefused, gArbiterPairs);
        return;
    }
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + std::chrono::hours(1);
    pruneArbiterTimes(gArbiterRefusedAt, tick);
    pruneArbiterTimes(gArbiterHandoverAt, tick);
    const auto nowMs = tickMs(tick);
    for (auto flip = gArbiterFlips.begin(); flip != gArbiterFlips.end();)
    {
        const bool windowOld = flip->second.clock.windowStartMs < 0 || nowMs < flip->second.clock.windowStartMs ||
                               nowMs - flip->second.clock.windowStartMs >= arbiter::kFlipWindowMs;
        const bool logOld = flip->second.logged == timer::time_point{} || tick >= flip->second.logged + std::chrono::minutes(10);
        if (windowOld && logOld)
        {
            flip = gArbiterFlips.erase(flip);
        }
        else
        {
            ++flip;
        }
    }

    int counts[static_cast<int>(arbiter::PlanKind::Count)] = {};
    int walks                                               = 0;
    int orphans                                             = 0;
    for (const auto& [id, walk] : gWalks)
    {
        if (!walk.used)
        {
            continue;
        }
        const auto kind = heldKind(walk);
        const auto slot = static_cast<int>(kind);
        if (slot <= 0 || slot >= static_cast<int>(arbiter::PlanKind::Count))
        {
            continue;
        }
        ++counts[slot];
        ++walks;
        if (const auto* bot = missionBot(id); bot != nullptr && arbiter::orphaned(kind, liveOf(*bot)))
        {
            ++orphans;
        }
    }
    std::string body;
    if (walks == 0)
    {
        body = "none";
    }
    for (int i = 1; i < static_cast<int>(arbiter::PlanKind::Count) && walks > 0; ++i)
    {
        if (counts[i] == 0)
        {
            continue;
        }
        if (!body.empty())
        {
            body += ", ";
        }
        body += arbiter::kindName(static_cast<arbiter::PlanKind>(i));
        body += ' ';
        body += std::to_string(counts[i]);
    }
    const auto refused   = gArbiterRefused;
    const auto distinct = gArbiterPairs.distinct();
    const auto top      = gArbiterPairs.formatTop(5);
    gArbiterRefused     = 0;
    gArbiterPairs.clear();
    ShowInfoFmt("bots: arbiter: walks {}; orphans {}; refused ends {}", body, orphans, refused);
    ShowInfoFmt("bots: arbiter hour: refused {} (distinct pairs {}); top: {}", refused, distinct, top);
}

void endFreeRoute(const uint32 charId, const std::string_view what)
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !moveFreeLabel(it->second.tripWhat))
    {
        return;
    }
    if (!what.empty() && it->second.tripWhat != what)
    {
        return;
    }
    endRoute(charId);
}

auto routeActive(const uint32 charId) -> bool
{
    return gWalks.find(charId) != gWalks.end();
}

// Followers have no bridge of their own once the same-zone follow drops their route. The row keeps snaps off
// while that leader is still on the gap.
auto bridgeFollowers() -> std::unordered_map<uint32, uint32>&
{
    static std::unordered_map<uint32, uint32> rows;
    return rows;
}

auto roadGapHolds(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    if (it != gWalks.end() && it->second.bridge.on && roadBridgeHoldsSnaps(true, it->second.bridge.phase))
    {
        return true;
    }
    auto&      followers = bridgeFollowers();
    const auto followed  = followers.find(charId);
    if (followed == followers.end())
    {
        return false;
    }
    if (!leaderBridgeOpen(followed->second))
    {
        followers.erase(followed);
        return false;
    }
    return true;
}

auto leaderBridgeOpen(const uint32 leaderId) -> bool
{
    const auto it = gWalks.find(leaderId);
    if (it == gWalks.end() || !it->second.bridge.on || it->second.bridge.pts.empty())
    {
        return false;
    }
    return roadBridgeInGap(it->second.bridge.phase);
}

// The leader's sampled steps. A follower on the gap walks those, and does not warp to the leader.
void followLeaderBridge(CCharEntity* PChar, const uint32 leaderId, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr || !leaderBridgeOpen(leaderId))
    {
        return;
    }
    bridgeFollowers()[PChar->id] = leaderId;
    const auto& legs = gWalks.find(leaderId)->second.bridge.pts;
    auto&       path = *PChar->PAI->PathFind;
    if (path.IsFollowingPath())
    {
        const auto dest = path.GetDestination();
        for (const auto& leg : legs)
        {
            if (distance(dest, leg) < 1.0f)
            {
                followStep(PChar, tick);
                return;
            }
        }
    }
    std::size_t nearest = 0;
    float       best    = distance(PChar->loc.p, legs[0], true);
    for (std::size_t i = 1; i < legs.size(); ++i)
    {
        const float dist = distance(PChar->loc.p, legs[i], true);
        if (dist < best)
        {
            best    = dist;
            nearest = i;
        }
    }
    std::vector<pathpoint_t> leg;
    for (std::size_t i = nearest; i < legs.size() && leg.size() < kFarLeg; ++i)
    {
        leg.push_back(pathpoint_t{ legs[i], {}, false });
    }
    if (leg.empty())
    {
        return;
    }
    path.PathThrough(std::move(leg), PATHFLAG_RUN);
    followStep(PChar, tick);
}

auto routeWalking(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return false;
    }
    return it->second.search != nullptr || !it->second.hops.empty();
}

auto routeStepping(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    // shipHold is a denied continent trip that is standing on purpose. A search still waiting on the
    // path budget is not stepping: the follow stall clock must still run for it.
    return it != gWalks.end() && it->second.used && (it->second.shipHold || !it->second.hops.empty());
}

// S415 R40: the inviter's line hold (bot_join_guard.h inviterLineHold). The current hop's zone line when it is a line
// hop in the bot's zone, and the last stand snap to a zone line.
auto routeLineNear(const CCharEntity* PChar) -> RouteLineNear
{
    RouteLineNear out;
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return out;
    }
    if (const auto snap = gLineSnaps.find(PChar->id); snap != gLineSnaps.end())
    {
        out.snapLine    = snap->second.first;
        out.sinceSnapMs = std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::milliseconds>(timer::now() - snap->second.second).count());
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || !it->second.used || it->second.at >= it->second.hops.size())
    {
        return out;
    }
    const auto& planned = it->second.hops[it->second.at];
    if (planned.kind != HopKind::Line || planned.line >= gEdges.size() || gEdges[planned.line].from != PChar->getZone())
    {
        return out;
    }
    out.line     = planned.line;
    out.lineFlat = distance(PChar->loc.p, gEdges[planned.line].origin, true);
    return out;
}

auto routeShipHeld(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    return it != gWalks.end() && it->second.used && it->second.shipHold;
}

auto routeDeckWait(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    // The deck wait clears the hop list on purpose. That is the voyage, not a stalled search.
    return it != gWalks.end() && it->second.used && it->second.deckZone != 0 && !it->second.deckGaveUp &&
           it->second.deckSince != timer::time_point{};
}

auto routeOwnerKind(const uint32 charId) -> arbiter::PlanKind
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return arbiter::PlanKind::None;
    }
    return heldKind(it->second);
}

auto routeIdleExempt(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return false;
    }
    const auto kind = heldKind(it->second);
    bool       orphan = false;
    const auto* who = missionBot(charId);
    if (who != nullptr)
    {
        orphan = arbiter::orphaned(kind, liveOf(*who));
    }
    bool recordLive = true;
    if (arbiter::partyRecordKind(kind))
    {
        const auto* PChar = who != nullptr ? who->entity() : nullptr;
        if (PChar == nullptr)
        {
            PChar = zoneutils::GetChar(charId);
        }
        const bool starterLive = who != nullptr && who->toStarter && kind == arbiter::PlanKind::Starter;
        recordLive             = starterLive || partyRouteOn(PChar, timer::now());
    }
    return arbiter::tokenExempt(kind, orphan, recordLive);
}

auto routeMidCross(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (PChar->requestedZoneChange || PChar->status == xi::Status::Disappear)
    {
        return true;
    }
    if (PChar->loc.zone != nullptr && onAnyVoyage(static_cast<uint16>(PChar->getZone())))
    {
        return true;
    }
    if (routeDeckWait(PChar->id))
    {
        return true;
    }
    if (rentalChocobo(PChar) && PChar->isMounted())
    {
        return true;
    }
    return arbiter::midZoneLine(routeLineNear(PChar).lineFlat);
}

auto routeClosedHeld(const uint32 charId, const timer::time_point tick) -> bool
{
    const auto it = gClosedHold.find(charId);
    return it != gClosedHold.end() && tick < it->second;
}

auto routeGoal(const uint32 charId) -> std::optional<xi::ZoneId>
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used || it->second.goal == xi::ZoneId::Unknown)
    {
        return std::nullopt;
    }
    return it->second.goal;
}

auto routeSearching(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    return it != gWalks.end() && it->second.used && it->second.search != nullptr;
}

auto routeMeetServed(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    return it != gWalks.end() && it->second.used && it->second.meetServed;
}

auto takePathShareMinute() -> PathShareMinute
{
    PathShareMinute out;
    out.plannerWaited = gMinuteWaited;
    gMinuteWaited     = 0;
    const auto far    = gFarSlice.takeMinute();
    out.farRun        = far.run;
    out.farDeferred   = far.deferred;
    out.farWaiting    = static_cast<int64>(gFarSlice.waiting());
    // S415 R10
    out.farExtra        = far.extra;
    out.farBehind       = far.behind;
    out.farWindow       = gFarSlice.caps().window;
    gFarCache.prune(tickMs(timer::now()));
    out.farCacheHits    = gFarCacheMinute.hits;
    out.farCacheMisses  = gFarCacheMinute.misses;
    out.farCacheRefused = gFarCacheMinute.refused;
    out.farCacheStores  = gFarCacheMinute.stores;
    out.farCacheSize    = static_cast<int64>(gFarCache.size());
    gFarCacheMinute     = {};
    // S415 R11
    out.farCacheEvicted = gFarCache.takeEvicted();
    out.farHeld         = far.held;
    out.farHeadWaitMs   = far.headWaitMaxMs;
    // The meet's "search queue": a party walk whose search has never had a plan slot.
    // S415 R7: plans in progress (a slice run, not finished) and the oldest live wait for the planner.
    const auto now = timer::now();
    for (const auto& [id, walk] : gWalks)
    {
        if (walk.used && walk.search != nullptr && !walk.meetServed && walk.tripWhat == "party")
        {
            ++out.meetQueue;
        }
        if (!planLive(walk, now))
        {
            continue;
        }
        if (walk.search != nullptr && walk.planSlices > 0)
        {
            ++out.plansInProgress;
        }
        else
        {
            ++out.plansQueued;
        }
        const auto waited = static_cast<int64>(std::chrono::duration_cast<std::chrono::seconds>(now - walk.planSince).count());
        if (waited >= out.oldestWaitSec)
        {
            out.oldestWaitSec = waited;
            // S415 R8: name the oldest waiter on the minute line (no debugger on the live server).
            // By id, never walk.routeBot: that Bot* points into online_, which logouts and logins move.
            const auto* PWho = zoneutils::GetChar(id);
            out.oldestWho    = fmt::format("{} ({}, goal {}, in {}, search {}, slices {}, hops {}{})",
                                           PWho != nullptr ? std::string(PWho->getName()) : fmt::format("#{}", id),
                                           walk.tripWhat.empty() ? std::string("walk") : walk.tripWhat, zoneLabel(walk.goal),
                                           PWho != nullptr ? zoneLabel(PWho->getZone()) : std::string("?"), walk.search != nullptr ? "yes" : "no",
                                           walk.planSlices, walk.hops.size(), walk.planGate ? ", gate" : "");
        }
    }
    out.plansStarted  = gMinuteStarted;
    out.plansFinished = gMinuteFinished;
    out.planSlices    = gMinuteSlices;
    gMinuteStarted    = 0;
    gMinuteFinished   = 0;
    gMinuteSlices     = 0;
    // S415 R8
    out.plansAbandoned = gMinuteAbandoned;
    out.reservedSlices = gMinuteReserved;
    gMinuteAbandoned   = 0;
    gMinuteReserved    = 0;
    const auto slices  = gSliceStats.take();
    out.sliceAvgUs     = slices.avgNs() / 1000;
    out.sliceMaxUs     = slices.maxNs / 1000;
    out.sliceNodes     = slices.nodes;
    out.sliceFiles     = slices.files;
    // S415 R9
    out.usPerNode  = slices.usPerNode();
    out.pickUs     = slices.phaseUsPerNode(pathshare::SlicePhase::Pick);
    out.loadUs     = slices.phaseUsPerNode(pathshare::SlicePhase::Load);
    out.warpsUs    = slices.phaseUsPerNode(pathshare::SlicePhase::Warps);
    out.ridesUs    = slices.phaseUsPerNode(pathshare::SlicePhase::Rides);
    out.servicesUs = slices.phaseUsPerNode(pathshare::SlicePhase::Services);
    out.linesUs    = slices.phaseUsPerNode(pathshare::SlicePhase::Lines);
    out.miscFiles  = gMinuteMiscFiles;
    gMinuteMiscFiles = 0;
    return out;
}

auto routePlanWaiters(const timer::time_point now) -> std::vector<std::pair<uint32, int64>>
{
    std::vector<std::pair<uint32, int64>> out;
    for (const auto& [id, walk] : gWalks)
    {
        if (planLive(walk, now))
        {
            out.emplace_back(id, static_cast<int64>(std::chrono::duration_cast<std::chrono::milliseconds>(walk.planSince.time_since_epoch()).count()));
        }
    }
    return out;
}

auto routeNamed(const uint32 charId, const std::string_view what) -> bool
{
    const auto it = gWalks.find(charId);
    return it != gWalks.end() && it->second.tripWhat == what;
}

auto routeDropsParty(const uint32 charId) -> bool
{
    const auto it = gWalks.find(charId);
    return it != gWalks.end() && dropsPartyRoute(it->second.tripWhat);
}

auto partyRouteOn(const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end())
    {
        return false;
    }
    const auto& walk    = it->second;
    const bool  goalSet = walk.goal != xi::ZoneId::Unknown;
    const bool  inGoal  = goalSet && PChar->loc.zone != nullptr && PChar->getZone() == walk.goal;
    // No recency term: the member's follow() runs after the idle-stand gate, so a walk paused by a fight,
    // a rest or a cast would never be driven again once it went stale (the efe05da freeze). In a party,
    // a goal not yet reached and a used record already reject kicked, disbanded and arrived walks.
    (void)tick;
    return partyWalkActive(walk.tripWhat, walk.used, PChar->PParty != nullptr, goalSet, inGoal, true);
}

auto routeTouchMenu(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->currentEvent == nullptr || PChar->currentEvent->targetEntity == nullptr)
    {
        return false;
    }
    const auto it = gWalks.find(PChar->id);
    if (it != gWalks.end() && it->second.warp.phase == WarpPhase::Menu)
    {
        return false;
    }
    const auto& name = PChar->currentEvent->targetEntity->getName();
    return name == "Survival_Guide" || name.compare(0, 10, "HomePoint#") == 0;
}

auto routeWarpOption(const CCharEntity* PChar) -> std::optional<uint32>
{
    if (!moveWarpsOn() || PChar == nullptr || PChar->currentEvent == nullptr || PChar->currentEvent->targetEntity == nullptr)
    {
        return std::nullopt;
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || it->second.warp.phase != WarpPhase::Menu || it->second.at >= it->second.hops.size())
    {
        return std::nullopt;
    }
    const auto& hop = it->second.hops[it->second.at];
    if (hop.kind != HopKind::Home && hop.kind != HopKind::Guide)
    {
        return std::nullopt;
    }
    const auto& name = PChar->currentEvent->targetEntity->getName();
    if (hop.kind == HopKind::Home && name.compare(0, 10, "HomePoint#") != 0)
    {
        return std::nullopt;
    }
    if (hop.kind == HopKind::Guide && name != "Survival_Guide")
    {
        return std::nullopt;
    }
    return hop.warp.option;
}

void routeWarpNote(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || it->second.at >= it->second.hops.size())
    {
        return;
    }
    const auto& hop = it->second.hops[it->second.at];
    if (hop.kind != HopKind::Home && hop.kind != HopKind::Guide)
    {
        return;
    }
    noteWarp(PChar, it->second, hop.warp);
}

// Selbina's ticket event stays open while the bot is still outside the dock line.
// One step toward the dock. True means the caller must not end the event yet.
auto routeRideHold(CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!moveShipsOn() || PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return false;
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || it->second.at >= it->second.hops.size())
    {
        return false;
    }
    const auto& hop = it->second.hops[it->second.at];
    if (hop.kind != HopKind::Ride)
    {
        return false;
    }
    const auto* ride = rideRow(hop);
    if (ride == nullptr || !ride->stepIn)
    {
        return false;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    if (zone != ride->from || ride->ticketEvent == 0 || PChar->currentEvent->eventId != ride->ticketEvent)
    {
        return false;
    }
    if (PChar->loc.p.z < kSelbinaLine)
    {
        return false;
    }
    const auto dock = placed(ride->dx, ride->dy, ride->dz);
    const auto goal = guardWalk(PChar, dock, kLineStand, tick, "the dock");
    if (goal.take == WalkTake::Stop)
    {
        return false;
    }
    moveToward(PChar, goal.point, goal.stop, tick);
    return PChar->loc.p.z >= kSelbinaLine;
}

auto routeRideOption(CCharEntity* PChar) -> std::optional<uint32>
{
    if (!moveShipsOn() || PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return std::nullopt;
    }
    const auto it = gWalks.find(PChar->id);
    if (it == gWalks.end() || it->second.at >= it->second.hops.size())
    {
        return std::nullopt;
    }
    const auto& hop     = it->second.hops[it->second.at];
    const auto  eventId = PChar->currentEvent->eventId;
    const auto  zone    = static_cast<uint16>(PChar->getZone());
    if (hop.kind == HopKind::Exit)
    {
        const auto* ex = exitRow(hop);
        if (ex == nullptr || zone != ex->from || eventId != ex->event)
        {
            return std::nullopt;
        }
        return ex->option;
    }
    if (hop.kind != HopKind::Ride)
    {
        return std::nullopt;
    }
    const auto* ride = rideRow(hop);
    if (ride == nullptr)
    {
        return std::nullopt;
    }
    if (zone == ride->from && ride->ticketEvent != 0 && eventId == ride->ticketEvent)
    {
        // Lucia's event is held open by routeRideHold until the bot has walked across the line.
        return ride->ticketOption;
    }
    if (zone == ride->from && eventId == ride->boardEvent)
    {
        return 0u;
    }
    if (onVoyage(*ride, zone) && eventId == ride->arriveEvent)
    {
        return 0u;
    }
    return std::nullopt;
}

auto routeServiceOption(const CCharEntity* PChar) -> std::optional<uint32>
{
    if (!moveServicesOn() || PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return std::nullopt;
    }
    const auto eventId = PChar->currentEvent->eventId;
    if (const auto it = gSupply.find(PChar->id); it != gSupply.end() && it->second.armed && it->second.event == eventId)
    {
        const auto* target = PChar->currentEvent->targetEntity;
        if (target != nullptr && it->second.npc != nullptr && target->getName() == it->second.npc)
        {
            return it->second.option;
        }
    }
    const auto walk = gWalks.find(PChar->id);
    if (walk == gWalks.end() || walk->second.at >= walk->second.hops.size())
    {
        return std::nullopt;
    }
    const auto& hop = walk->second.hops[walk->second.at];
    if (hop.kind == HopKind::Chocobo && eventId == hop.warp.spell)
    {
        return 0u;
    }
    if (hop.kind == HopKind::Outpost && eventId == hop.warp.spell)
    {
        return hop.warp.option;
    }
    return std::nullopt;
}

auto chocoboWanted(const uint32 charId) -> bool
{
    return gChocoWant.contains(charId);
}

void clearChocoboWant(const uint32 charId)
{
    gChocoWant.erase(charId);
}

auto outpostWanted(const uint32 charId) -> uint8
{
    const auto it = gOutpostWant.find(charId);
    return it == gOutpostWant.end() ? static_cast<uint8>(0xFF) : it->second;
}

void clearOutpostWant(const uint32 charId)
{
    gOutpostWant.erase(charId);
}

void clearSupplyRun(const uint32 charId)
{
    gSupply.erase(charId);
}

auto routeSupply(CCharEntity* PChar, Bot* bot, PacketSystem* packets, const timer::time_point tick) -> RouteMove
{
    if (!moveServicesOn() || PChar == nullptr || PChar->loc.zone == nullptr || bot == nullptr || packets == nullptr)
    {
        return RouteMove::Failed;
    }
    const auto want = outpostWanted(PChar->id);
    if (want == 0xFF)
    {
        gSupply.erase(PChar->id);
        return RouteMove::Failed;
    }
    if (hasOutpostBit(PChar, want))
    {
        clearOutpostWant(PChar->id);
        gSupply.erase(PChar->id);
        gOutpostHold.erase(PChar->id);
        return RouteMove::Arrived;
    }
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    if (nation > static_cast<uint8>(xi::Nation::Windurst))
    {
        return failSupply(PChar->id);
    }
    const CityGuard* city = nullptr;
    for (const auto& row : kCityGuards)
    {
        if (row.nation == nation)
        {
            city = &row;
            break;
        }
    }
    if (city == nullptr)
    {
        return failSupply(PChar->id);
    }
    // Region 0 is Ronfaure. An unset var is also 0, so the key item is what means "held".
    const auto  heldId = PChar->getCharVar("supplyQuest_region");
    const auto* held   = heldId >= 0 && heldId <= 255 ? outpostRow(static_cast<uint8>(heldId)) : nullptr;
    const bool  hasKi  = held != nullptr && held->ki != xi::KeyItem::None && charutils::hasKeyItem(PChar, held->ki);
    const auto  fresh  = PChar->getCharVar("supplyQuest_fresh");
    // conquest.lua only disposes when the region is above 0, so Ronfaure supplies are still delivered.
    const bool  rotten = hasKi && held != nullptr && held->region > 0 && fresh > 0 && fresh <= static_cast<int32>(std::time(nullptr));
    if (rotten)
    {
        // The trigger disposes of rotten supplies. There is no finish option.
        return walkSupplyNpc(PChar, bot, packets, tick, city->zone, city->npc, city->event, 0u);
    }
    if (hasKi)
    {
        // A key item already in hand is delivered, even when it is not the region this route wanted.
        return walkSupplyNpc(PChar, bot, packets, tick, held->zone, guardName(*held, nation), guardEvent(nation), 2u);
    }
    const auto* row = outpostRow(want);
    if (row == nullptr || row->ki == xi::KeyItem::None)
    {
        return failSupply(PChar->id);
    }
    if (conquest::GetRegionOwner(static_cast<xi::Region>(want)) != static_cast<xi::Nation>(nation))
    {
        return failSupply(PChar->id);
    }
    if (want == 18 && !(PChar->m_missionLog[6].current > 358))
    {
        return failSupply(PChar->id);
    }
    const auto today = static_cast<int32>(vanadiel_time::count_days(vanadiel_time::now().time_since_epoch()));
    if (PChar->getCharVar("supplyQuest_started") == today)
    {
        return failSupply(PChar->id);
    }
    return walkSupplyNpc(PChar, bot, packets, tick, city->zone, city->npc, city->event, 65541u + want);
}

namespace
{
// RIDE_KEEP: the facts for bot_travel_plan.h keepRideOnGoalChange. Read only on a goal change with the switch on.
// The zone-line counts are zoneReach's (cached per source zone), the test the chocobo and outpost wants use.
auto keepsRide(const Walk& walk, const CCharEntity* PChar, const xi::ZoneId goal) -> bool
{
    travelplan::RideKeep facts;
    facts.on = rideKeepOn();
    if (!facts.on || walk.search != nullptr || walk.at >= walk.hops.size())
    {
        return false;
    }
    const auto* ride = rideRow(walk.hops[walk.at]);
    if (ride == nullptr)
    {
        return false;
    }
    const auto here   = static_cast<uint16>(PChar->getZone());
    facts.rideCurrent = true;
    facts.boarded     = walk.ride.boarded || onVoyage(*ride, here);
    facts.inDeparture = here == ride->from;
    facts.landsInGoal = static_cast<uint16>(goal) == ride->to;
    if (facts.inDeparture && !facts.boarded && !facts.landsInGoal)
    {
        if (const auto past = zoneReach(static_cast<xi::ZoneId>(ride->to), goal))
        {
            facts.fromLanding = past->hops;
        }
        if (const auto dock = zoneReach(static_cast<xi::ZoneId>(ride->from), goal))
        {
            facts.fromHere = dock->hops;
        }
    }
    return travelplan::keepRideOnGoalChange(facts);
}

// 0 no used walk, 1 the party-meet walk, 2 some other walk.
auto meetWalkKind(const uint32 charId) -> int
{
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used)
    {
        return 0;
    }
    if (it->second.tripWhat == "party")
    {
        return 1;
    }
    return 2;
}

auto errandBit(const std::string_view errand) -> int
{
    if (errand == "bag")
    {
        return 0;
    }
    if (errand == "shop")
    {
        return 1;
    }
    if (errand == "bazaar")
    {
        return 2;
    }
    if (errand == "farm")
    {
        return 3;
    }
    if (errand == "gather")
    {
        return 4;
    }
    if (errand == "fish")
    {
        return 5;
    }
    if (errand == "craft")
    {
        return 6;
    }
    return -1;
}

struct MeetKeepRow
{
    uint32            gen{};
    uint8             mask{};
    uint16            zone{};
    uint32            hop{};
    bool              watched{};
    bool              stallSaid{};
    bool              anchorOn{};
    float             anchorX{};
    float             anchorZ{};
    timer::time_point progressAt{};
    timer::time_point heldSince{};
};

auto meetKeepRows() -> std::unordered_map<uint32, MeetKeepRow>&
{
    static std::unordered_map<uint32, MeetKeepRow> rows;
    return rows;
}

auto syncMeetRow(const uint32 charId, const uint32 gen) -> MeetKeepRow&
{
    auto& rows = meetKeepRows();
    if (rows.size() >= 4096 && !rows.contains(charId))
    {
        rows.clear();
    }
    auto& row = rows[charId];
    if (row.gen != gen)
    {
        row     = {};
        row.gen = gen;
        clearMeetWalkFailed(charId);
    }
    return row;
}

// True the first time this errand is held on this meet assignment.
auto noteMeetKept(const uint32 charId, const uint32 gen, const std::string_view errand) -> bool
{
    const auto bit = errandBit(errand);
    if (bit < 0)
    {
        return false;
    }
    auto&      row  = syncMeetRow(charId, gen);
    const auto flag = static_cast<uint8>(1u << static_cast<unsigned>(bit));
    if ((row.mask & flag) != 0)
    {
        return false;
    }
    row.mask = static_cast<uint8>(row.mask | flag);
    return true;
}

// Fighting, resting, an event, or a zone change in progress. That time is not part of the stall window.
auto meetHeld(const CCharEntity* PChar, const bool sitting) -> bool
{
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return true;
    }
    if (sitting || PChar->animation == xi::Animation::Sit || PChar->animation == xi::Animation::Healing)
    {
        return true;
    }
    if (PChar->isInEvent())
    {
        return true;
    }
    if (PChar->requestedZoneChange || PChar->status == xi::Status::Disappear)
    {
        return true;
    }
    return false;
}

// The window starts the first time a live meet is asked. A real hop change or a zone
// change starts it over. A walk that disappeared is not a hop. No character: not a stall.
auto sampleMeetProgress(Bot& bot) -> meetkeep::MeetMove
{
    meetkeep::MeetMove out;
    auto*              PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return out;
    }
    const auto it   = gWalks.find(bot.charId);
    const bool live = it != gWalks.end() && it->second.used;
    const auto zone = static_cast<uint16>(PChar->getZone());
    const auto now  = timer::now();
    auto&      row  = syncMeetRow(bot.charId, bot.meetTripGen);
    out.walkFailed  = meetWalkFailed(bot.charId);
    if (!row.watched)
    {
        row.watched    = true;
        row.hop        = live ? static_cast<uint32>(it->second.at) : 0u;
        row.zone       = zone;
        row.progressAt = now;
        row.anchorOn   = true;
        row.anchorX    = PChar->loc.p.x;
        row.anchorZ    = PChar->loc.p.z;
        return out;
    }
    const bool hopAdvanced = live && row.hop != static_cast<uint32>(it->second.at);
    const bool zoneChanged = row.zone != zone;
    out.hopAdvanced        = hopAdvanced;
    out.zoneChanged        = zoneChanged;
    if (hopAdvanced || zoneChanged)
    {
        if (live)
        {
            row.hop = static_cast<uint32>(it->second.at);
        }
        row.zone       = zone;
        row.progressAt = now;
        row.anchorOn   = true;
        row.anchorX    = PChar->loc.p.x;
        row.anchorZ    = PChar->loc.p.z;
        row.heldSince  = {};
        clearMeetWalkFailed(bot.charId);
        out.walkFailed = false;
        return out;
    }
    const bool waiting = live && it->second.ride.phase == RidePhase::Waiting;
    const bool aboard  = live && it->second.ride.phase == RidePhase::Aboard;
    const bool boarded = live && it->second.ride.boarded;
    const bool voyage  = onAnyVoyage(zone);
    const bool atMeet  = bot.partyMeet.has_value() && PChar->getZone() == bot.partyMeet->zone;
    if (meetHeld(PChar, bot.sitting) || meetkeep::dockWaitHeld(waiting, aboard, boarded, voyage) || meetkeep::meetPointHeld(atMeet))
    {
        if (row.heldSince == timer::time_point{})
        {
            row.heldSince = now;
        }
        out.held = true;
        return out;
    }
    if (row.heldSince != timer::time_point{})
    {
        row.progressAt += now - row.heldSince;
        row.heldSince = {};
    }
    if (!row.anchorOn)
    {
        row.anchorOn   = true;
        row.anchorX    = PChar->loc.p.x;
        row.anchorZ    = PChar->loc.p.z;
        row.progressAt = now;
        return out;
    }
    position_t anchor{};
    anchor.x          = row.anchorX;
    anchor.z          = row.anchorZ;
    const float net   = distance(anchor, PChar->loc.p, true);
    if (net >= meetkeep::kMeetMoveYalms)
    {
        row.anchorX    = PChar->loc.p.x;
        row.anchorZ    = PChar->loc.p.z;
        row.progressAt = now;
        return out;
    }
    out.netYalms     = net;
    out.minutesOpen  = static_cast<int>(std::chrono::duration_cast<std::chrono::minutes>(now - row.progressAt).count());
    return out;
}

// True the first time this meet assignment is reported stalled.
auto noteMeetStalled(const uint32 charId, const uint32 gen) -> bool
{
    auto& row = syncMeetRow(charId, gen);
    if (row.stallSaid)
    {
        return false;
    }
    row.stallSaid = true;
    return true;
}

} // namespace

void watchMeetProgress(Bot& bot)
{
    if (!meetKeepsTripOn() || !bot.partyMeet.has_value())
    {
        return;
    }
    (void)sampleMeetProgress(bot);
}

void holdFarmWalkClock(const uint32 charId, const timer::time_point tick, const bool holding, const char* why)
{
    if (!farmWalkFixOn())
    {
        return;
    }
    const auto it = gWalks.find(charId);
    if (it == gWalks.end() || !it->second.used || it->second.tripWhat != "farm")
    {
        return;
    }
    // By id, never walk.routeBot: that Bot* points into online_, which logouts and logins move. This runs from
    // think() and rest(), outside routeToZone, so routeBot can be stale here (41.5.58 crash).
    const auto* PWho = zoneutils::GetChar(charId);
    const auto  name = PWho != nullptr ? std::string(PWho->getName()) : std::string();
    const auto  zone = PWho != nullptr ? static_cast<uint16>(PWho->getZone()) : static_cast<uint16>(0);
    const auto  dead = PWho != nullptr && PWho->isDead();
    noteFarmHold(it->second, name, tick, holding, why, zone, dead);
}

void holdPartyMeetClocks(const uint32 charId, const timer::time_point tick, const bool holding, const char* why)
{
    if (meetWalkFixOn())
    {
        const auto it = gWalks.find(charId);
        if (it != gWalks.end() && it->second.used && it->second.tripWhat == "party")
        {
            foldMeetHold(it->second, tick, holding);
        }
    }
    holdFarmWalkClock(charId, tick, holding, why);
}

void holdRouteClocks(const uint32 charId, const timer::time_point tick, const bool holding)
{
    const auto found = gWalks.find(charId);
    if (found == gWalks.end() || !found->second.used)
    {
        return;
    }
    // The release edge's gap is still the fight. Fold it as a pause, the same as each holding tick.
    (void)holding;
    foldBridgeClock(found->second, tick, true);
    if (!partyWalkLabel(found->second.tripWhat))
    {
        return;
    }
    found->second.routeTick = tick;
    if (!found->second.progressOn)
    {
        return;
    }
    found->second.progressAt      = tick;
    found->second.progressCheck   = tick;
    found->second.progressHasPrev = false;
    if (const auto* PChar = zoneutils::GetChar(charId); PChar != nullptr)
    {
        found->second.progressPos = PChar->loc.p;
    }
}

auto meetErrandWaits(Bot& bot, const std::string_view errand) -> bool
{
    if (!meetKeepsTripOn() || !meetkeep::soloErrand(errand))
    {
        return false;
    }
    if (meetkeep::missionClearsMeet(true, bot.goalSteer, bot.goalLeveling))
    {
        return false;
    }
    const auto kind = meetWalkKind(bot.charId);
    if (!meetkeep::meetRouteHeld(bot.partyMeet.has_value(), kind))
    {
        return false;
    }
    const auto progress = sampleMeetProgress(bot);
    if (meetkeep::meetTripStalled(progress))
    {
        if (noteMeetStalled(bot.charId, bot.meetTripGen))
        {
            auto* PChar = bot.entity();
            if (PChar != nullptr && PChar->loc.zone != nullptr)
            {
                const auto& at = PChar->loc.p;
                ShowInfoFmt("bots: {} meet trip stalled in {} at {:.1f},{:.1f},{:.1f}, errands resume", bot.name, zoneLabel(PChar->getZone()), at.x, at.y, at.z);
            }
            else
            {
                ShowInfoFmt("bots: {} meet trip stalled, errands resume", bot.name);
            }
        }
        return false;
    }
    if (noteMeetKept(bot.charId, bot.meetTripGen, errand))
    {
        ShowInfoFmt("bots: {} keeps the meet trip ({} waits)", bot.name, errand);
    }
    return true;
}

void endPartyWalk(Bot& bot)
{
    if (!meetKeepsTripOn())
    {
        return;
    }
    if (routeNamed(bot.charId, "party"))
    {
        endRoute(bot.charId);
    }
}

auto routeToZone(CCharEntity* PChar, const xi::ZoneId zone, const timer::time_point tick, const std::string_view what, Bot* bot, PacketSystem* packets, const position_t& goalAt) -> RouteMove
{
    if (PChar == nullptr)
    {
        return RouteMove::Failed;
    }
    if (PChar->loc.zone == nullptr)
    {
        return RouteMove::Moving;
    }
    noteCrystalZone(PChar);
    if (PChar->getZone() == zone)
    {
        // Another owner's walk is leaving this zone. Do not drop it, and do not report Arrived:
        // routeFree and a few callers end the route on Arrived.
        if (foreignWalk(PChar->id, what, true, zone))
        {
            return RouteMove::Kept;
        }
        // In the goal, and not still on the voyage: a boarded trip lands here. The hop loop below is not reached.
        const bool dead = PChar->PAI != nullptr && PChar->isDead();
        landRideAshore(PChar->id, !onAnyVoyage(static_cast<uint16>(PChar->getZone())), dead);
        if (const auto it = gWalks.find(PChar->id); it != gWalks.end() && it->second.at < it->second.hops.size())
        {
            const auto& hop = it->second.hops[it->second.at];
            if ((hop.kind == HopKind::Chocobo || hop.kind == HopKind::Outpost) && PChar->getZone() == hop.warp.to &&
                (hop.kind != HopKind::Chocobo || hop.warp.from != hop.warp.to || rentalChocobo(PChar)))
            {
                noteServiceLand(PChar, hop);
            }
        }
        dismountOnce(PChar, bot, packets, "arrived", tick);
        dropRoute(PChar->id);
        return RouteMove::Arrived;
    }
    if (!rentalChocobo(PChar))
    {
        gDismountSent.erase(PChar->id);
    }
    else if (rideLeft(PChar) <= 1.0f)
    {
        dismountOnce(PChar, bot, packets, "expired", tick);
    }
    // Decided from the caller, not the stored walk: the first tick has no walk yet, and the old rule
    // would stand there before one was ever made.
    // A fight still pauses the walk. A leftover battle target, with auto-attack off, used to pause a
    // recruit or pfollow forever: routeToZone returned here and nothing ever cleared it.
    const bool realFollowWalk = (what == "pfollow" || what == "follow") && bot != nullptr && bot->playerFollowParty != 0;
    if (paused(PChar, realFollowWalk))
    {
        // A mob on this bot, a party or alliance member, or a pet of theirs is a fight, and the walk waits for it as before.
        // Stale: a dead mob, or one fighting nobody, or nobody of ours. That target is dropped and the walk goes on
        // this tick. No clock: a dead deck mob cannot pull a bot off a ferry, and a walk with no record yet cannot freeze.
        auto*       PFoe = PChar->PAI != nullptr && !PChar->isDead() && !PChar->PAI->IsEngaged() ? PChar->GetBattleTarget() : nullptr;
        const auto* POn  = PFoe != nullptr ? PFoe->GetBattleTarget() : nullptr;
        const auto  ours = [&](const CBattleEntity* PWho) -> std::pair<bool, bool>
        {
            // {same party, same alliance}
            if (PWho == nullptr || PChar->PParty == nullptr || PWho->PParty == nullptr)
            {
                return { false, false };
            }
            const bool party    = PWho->PParty == PChar->PParty;
            const bool alliance = !party && PChar->PParty->m_PAlliance != nullptr && PWho->PParty->m_PAlliance == PChar->PParty->m_PAlliance;
            return { party, alliance };
        };
        TargetSeen seen;
        seen.foe = PFoe != nullptr;
        if (PFoe != nullptr)
        {
            seen.foeDead  = PFoe->isDead();
            seen.onNobody = POn == nullptr;
            if (POn != nullptr)
            {
                seen.onSelf                             = POn == PChar;
                std::tie(seen.onParty, seen.onAlliance) = ours(POn);
                if (const auto* PMaster = POn->PMaster; PMaster != nullptr && POn != PMaster)
                {
                    const auto [party, alliance] = ours(PMaster);
                    seen.onOurPet                = PMaster == PChar || party || alliance;
                }
            }
        }
        if (pauseStep(seen) == PauseStep::Wait)
        {
            // B off: the old yield. B on: follow, camp, and any caller the pause does not own still stop.
            // A crossing does not. A walker the pause skips does not yield again after the five-minute release.
            bool yield = true;
            if (planArbiterB())
            {
                yield = arbiter::routeYieldStops(true, routeMidCross(PChar), what);
            }
            if (yield)
            {
                // A real fight is not a stall, and the walk is still being driven (the idle-stand exemption
                // reads routeTick). Without this, the first tick after a fight at the stand would count the
                // whole fight against the walk. A bridge in the gap pauses its own 60 s the same way.
                if (const auto found = gWalks.find(PChar->id); found != gWalks.end() && found->second.used)
                {
                    foldBridgeClock(found->second, tick, true);
                    if (partyWalkLabel(what) && found->second.tripWhat == what)
                    {
                        found->second.routeTick = tick;
                        if (found->second.progressOn)
                        {
                            found->second.progressAt      = tick;
                            found->second.progressCheck   = tick;
                            found->second.progressPos     = PChar->loc.p;
                            found->second.progressHasPrev = false;
                        }
                    }
                    holdPartyMeetClocks(PChar->id, tick, true, "fight");
                }
                return RouteMove::Moving;
            }
        }
        else
        {
            // Not engaged, so there is no attack state to end: the leftover target is all that pauses the walk.
            PChar->setBattleTarget(std::nullopt);
            if (PChar->animation == xi::Animation::Attack)
            {
                PChar->animation = xi::Animation::None;
                PChar->updatemask |= UPDATE_HP;
            }
        }
    }

    // This start zone and goal already failed the hop cap up front. Do not search it again
    // inside that window. A walk that is already on the way keeps going; a different start zone is not held.
    // Checked before gWalks[] so a refusal does not insert an empty walk.
    if (const auto until = routeHopUntil(PChar->id, PChar->getZone(), zone); until != timer::time_point{} && tick < until)
    {
        const auto it       = gWalks.find(PChar->id);
        const bool underway = it != gWalks.end() && it->second.used && it->second.goal == zone &&
                              (static_cast<bool>(it->second.search) || !it->second.hops.empty());
        if (!underway)
        {
            // Failed makes routeFree (and citizen, and the meet) end the route. A walk another
            // owner still holds is not this refusal.
            if (foreignWalk(PChar->id, what, false, zone))
            {
                return RouteMove::Kept;
            }
            return RouteMove::Failed;
        }
    }

    auto& walk     = gWalks[PChar->id];
    walk.id        = PChar->id;
    auto  goal     = zone;
    bool  keptGoal = false;
    // The leader's next zone does not start another search inside the gap. Keep walking the one already in hand.
    if (memberPlan(what) && walk.used && walk.tripWhat == what && walk.goal != goal)
    {
        const auto stamped = gMemberSearch.find(PChar->id);
        const bool recent  = stamped != gMemberSearch.end() && tick < stamped->second + kMemberSearchGap;
        // Already in that goal: the walk is finished. Keeping it would run the hop list out and fail.
        if (recent && PChar->getZone() != walk.goal && (walk.search || !walk.hops.empty()))
        {
            goal     = walk.goal;
            keptGoal = true;
        }
    }
    // MEET_KEEPS_TRIP: do not hand this party-meet walk to a solo errand. The hops stay.
    if (bot != nullptr && walk.used && walk.tripWhat == "party")
    {
        const bool newGoal = walk.goal != goal;
        const bool relabel = !what.empty() && what != walk.tripWhat;
        if ((newGoal || relabel) && meetErrandWaits(*bot, what))
        {
            return RouteMove::Kept;
        }
    }
    // PLAN_ARBITER_A: a different owner starts a fresh walk. An unstamped walk's label is its owner.
    // Off, both kinds stay None and the walk is not reset for ownership.
    auto       heldNow      = arbiter::PlanKind::None;
    auto       incomingKind = arbiter::PlanKind::None;
    const bool ownerFresh   = [&]() -> bool
    {
        if (!planArbiterA())
        {
            return false;
        }
        if (walk.used)
        {
            heldNow = heldKind(walk);
        }
        if (!what.empty())
        {
            incomingKind = arbiter::kindOf(what);
        }
        return arbiter::relabelFresh(heldNow, incomingKind);
    }();
    // More than 3 fresh restarts in a minute: alternating owners would never finish the search.
    const bool keepWalk = ownerFresh && keepOwnerFlip(PChar, heldNow, incomingKind, tick);
    // RIDE_KEEP (default false): the bot is in the departure zone with the ride hop current (ticket, dock walk or wait)
    // and the new goal lies across the same ride. The walk keeps its hops up to the ride and its ride state; the landing
    // plans again toward the new goal. Off: the old path below (a new walk).
    if (!ownerFresh && walk.used && walk.goal != goal && rideKeepOn() && keepsRide(walk, PChar, goal))
    {
        const std::string_view newWhat = what.empty() ? std::string_view(walk.tripWhat) : what;
        ShowInfoFmt("bots: {} keeps the {} on a goal change ({} {} -> {} {})", PChar->getName(), rideNameOf(walk.hops[walk.at].warp.index), walk.tripWhat,
                    zoneLabel(walk.goal), newWhat, zoneLabel(goal));
        // Same as a replaced walk: a discarded free-time trip does not leave its fallback count.
        if (moveFreeLabel(walk.tripWhat))
        {
            gFallback.erase(PChar->id);
        }
        walk.hops.resize(walk.at + 1);
        walk.goal     = goal;
        walk.goalAt   = position_t{}; // the old goal's spot; the caller's new spot is stored below
        walk.rideKept = true;
    }
    if (!keepWalk && (!walk.used || walk.goal != goal || ownerFresh))
    {
        if (ownerFresh)
        {
            noteHandover(PChar, heldNow, incomingKind, what);
        }
        // A discarded free-time walk must not leave its warp count for the next trip.
        if (walk.used)
        {
            // Log only: the trip label, old goal -> new goal (the ledger adds the ride phase). No line here: a next plan
            // with the same ride is the same trip, any other plan logs the drop. A boarded trip lands only once ashore;
            // still on the ship, the unloading zone-in lands it.
            if (gRideLedger.aboard(PChar->id))
            {
                const bool dead = PChar->PAI != nullptr && PChar->isDead();
                landRideAshore(PChar->id, !onAnyVoyage(static_cast<uint16>(PChar->getZone())), dead);
            }
            else if (gRideLedger.unboarded(PChar->id))
            {
                const std::string_view newWhat = what.empty() ? std::string_view(walk.tripWhat) : what;
                noteUnboardedRide(walk, PChar->getName(),
                                  fmt::format("plan replaced: {} {} -> {} {}", walk.tripWhat, zoneLabel(walk.goal), newWhat, zoneLabel(goal)));
            }
            if (moveFreeLabel(walk.tripWhat))
            {
                gFallback.erase(PChar->id);
            }
        }
        // S415 R7: a new goal is a new search, but a bot that was already waiting for the planner keeps its place in
        // the FIFO (a party or follow goal that moves must not send it to the back each time).
        // S415 R8: the old goal's unfinished search is abandoned (minute line). A kept place is a gate wait until the
        // new search starts (planGate), and it is live only while the bot keeps asking (planAsk), so a new goal that
        // never reaches the planner (a hold, the deck) does not age on the minute line.
        // Only a wait still queued (no slice yet) keeps its place: a search that was being served and is replaced
        // starts a new wait, so a follow goal that keeps moving does not carry one stamp forever.
        const bool kept        = !ownerFresh && walk.used && planLive(walk, tick) && walk.planSlices == 0;
        const auto waitedSince = kept ? walk.planSince : timer::time_point{};
        const auto waitedAsk   = kept ? walk.planAsk : timer::time_point{};
        if (walk.used && walk.search != nullptr)
        {
            ++gMinuteAbandoned;
        }
        walk           = Walk{};
        // A new walk must not reuse an hours-old farm door. The plan records its own entry once it has hops.
        if (bot != nullptr)
        {
            clearFarmApproach(*bot);
        }
        walk.id        = PChar->id; // S415 R7: Walk{} cleared it, and resetHop's far-slice leave needs it
        walk.used      = true;
        walk.goal      = goal;
        walk.planSince = waitedSince;
        walk.planAsk   = waitedAsk;
        walk.planGate  = kept;
    }
    // The caller's spot is in the new zone. Keeping the old goal must not store those coordinates.
    // A capped owner flip keeps the walk that is already searching, label and spot included.
    if (!keepWalk && spotSet(goalAt) && !keptGoal)
    {
        walk.goalAt = goalAt;
    }
    // A fight that never reached routeToZone still must not spend the bridge's 60 s.
    if (walk.bridge.on && walk.routeTick != timer::time_point{} && roadBridgeInGap(walk.bridge.phase) &&
        stallResumeRestarts(true, std::chrono::duration_cast<std::chrono::milliseconds>(tick - walk.routeTick).count(), thinkCadenceMs()))
    {
        foldBridgeClock(walk, tick, true);
    }
    // A party walk that was not driven for a while (a fight path that returns before routeToZone)
    // restarts its clock, or the first tick back would count that whole gap as standing still.
    // A farm walk restarts only when that gap was a fight or a rest, not a ride or a missed tick.
    const auto drivenLabel = what.empty() ? std::string_view(walk.tripWhat) : what;
    const bool farmGap     = farmloop::farmGapRestarts(farmWalkFixOn(), drivenLabel == "farm", walk.hopPauseKind);
    if (walk.progressOn && (partyWalkLabel(drivenLabel) || farmGap) &&
        stallResumeRestarts(true, std::chrono::duration_cast<std::chrono::milliseconds>(tick - walk.routeTick).count(), thinkCadenceMs()))
    {
        walk.progressAt      = tick;
        walk.progressCheck   = tick;
        walk.progressPos     = PChar->loc.p;
        walk.progressHasPrev = false;
    }
    walk.routeBot     = bot;
    walk.routePackets = packets;
    walk.routeTick    = tick;
    if (!keepWalk && !what.empty())
    {
        const bool wasClock = perHopClock(walk);
        const bool wasFarm  = walk.tripWhat == "farm";
        walk.tripWhat       = std::string(what);
        // The old trip start would fail the cap on this same tick once the per-hop clock is gone.
        if (farmwalk::relabelResetsClock(farmWalkFixOn(), wasClock, perHopClock(walk), wasFarm, walk.tripWhat == "farm"))
        {
            walk.started      = tick;
            walk.hopPauseAt   = {};
            walk.hopBudgetHop = static_cast<std::size_t>(-1);
        }
    }
    if (planArbiterA() && !keepWalk)
    {
        stampOwner(walk);
    }
    if (partyClosed(walk.tripWhat))
    {
        if (const auto held = gClosedHold.find(PChar->id); held != gClosedHold.end())
        {
            if (tick < held->second)
            {
                stand(PChar);
                return RouteMove::Moving;
            }
            gClosedHold.erase(held);
        }
    }
    // A ferry, airship, or pirate deck has no zone line. Wait for the landing instead of an instant hop.
    // A ride hop that is already current still boards through runService.
    {
        const auto here   = static_cast<uint16>(PChar->getZone());
        const bool riding = walk.at < walk.hops.size() && walk.hops[walk.at].kind == HopKind::Ride;
        if (!onAnyVoyage(here))
        {
            if (walk.deckZone != 0 && !walk.deckGaveUp)
            {
                ShowInfoFmt("bots: {} lands in {}", PChar->getName(), zoneLabel(PChar->getZone()));
                // The voyage is not the next walk's clock.
                walk.started = tick;
            }
            // Log only: a deck crossing ends here for the ride ledger.
            if (walk.deckZone != 0)
            {
                gRideLedger.land(PChar->id);
            }
            walk.deckZone   = 0;
            walk.deckSince  = {};
            walk.deckGaveUp = false;
        }
        else if (!riding)
        {
            if (walk.deckZone != here || walk.deckSince == timer::time_point{})
            {
                walk.deckZone   = here;
                walk.deckSince  = tick;
                walk.deckGaveUp = false;
                // Log only: aboard with no ride hop current (the walk was replaced or its plan dropped as the ship came
                // in). The hourly ride line counts it as boarded, once per trip.
                if (gRideLedger.deck(PChar->id, PChar->getName(), tickMs(tick)))
                {
                    ShowInfoFmt("bots: {} is aboard in {} with no ride hop (deck crossing, counted as boarded)", PChar->getName(),
                                zoneLabel(PChar->getZone()));
                }
            }
            // A few voyage lengths, then the hop cap and the rest-of-trip fallback run again.
            if (!walk.deckGaveUp && tick - walk.deckSince < deckWaitLimit(here))
            {
                // S415 R8: dropSearch also leaves the planner's FIFO (planSince stayed set here before, a ghost waiter).
                dropSearch(walk);
                // The farm hop log names this hop. Clearing first left it with nothing to name.
                holdPartyMeetClocks(PChar->id, tick, true, "ride");
                walk.hops.clear();
                walk.at         = 0;
                walk.announced  = false;
                walk.started    = {};
                walk.progressOn = false;
                stand(PChar);
                return RouteMove::Moving;
            }
            walk.deckGaveUp = true;
        }
    }
    // A previous search already found no hop, and the pass is still missing. Do not plan that miss
    // again, and do not walk out. A new pass, or three minutes, lets the search run.
    if (!onAnyVoyage(static_cast<uint16>(PChar->getZone())))
    {
        if (const auto held = shipDropHeld(walk, PChar); held.has_value())
        {
            return *held;
        }
    }
    if (walk.holdFallback != timer::time_point{} && tick < walk.holdFallback && PChar->getZone() == walk.holdZone)
    {
        return RouteMove::Moving;
    }
    if (const auto it = gFallback.find(PChar->id); it != gFallback.end() && it->second.rest)
    {
        return restOfTrip(walk, PChar, it->second, "no path");
    }
    // Already in a [S] zone, and the goal is not. There is no present-day line out, so leave by warp or one hop.
    if (moveFallbackSeconds() > 0 && pastZone(PChar->getZone()) && !pastZone(walk.goal) && !walk.pastOut && !walk.fallbackWarp)
    {
        walk.pastOut = true;
        return doFallback(walk, PChar, "past zone");
    }

    const auto cap = std::chrono::minutes(static_cast<std::chrono::minutes::rep>(moveHopMinutes()));
    const bool onService = walk.at < walk.hops.size() &&
                           (walk.hops[walk.at].kind == HopKind::Ride || walk.hops[walk.at].kind == HopKind::Exit);
    // The walk to the dock is still this ride. The cap used to cancel it before the ride hop was current,
    // so the boat was counted and never boarded, and the miss line never ran.
    bool rideAhead = false;
    for (std::size_t i = walk.at; i < walk.hops.size(); ++i)
    {
        if (walk.hops[i].kind == HopKind::Ride)
        {
            rideAhead = true;
            break;
        }
    }
    // Standing at the dock is the schedule. The hop cap was cancelling the boat before it boarded.
    // The walk to that dock is not free of a cap: a slow approach used to run until stuck.
    const bool exitService = onService && walk.hops[walk.at].kind == HopKind::Exit;
    const bool rideWait    = walk.ride.boarded || walk.ride.phase == RidePhase::Waiting || walk.ride.phase == RidePhase::Aboard ||
                          onAnyVoyage(static_cast<uint16>(PChar->getZone()));
    // FARM_WALK_FIX: a farm walk uses that same per-hop clock. The trip clock stays for every other label.
    if (perHopClock(walk))
    {
        walk.dockApproach = {};
        if (const auto why = partyHopOver(walk, PChar, tick); !why.empty())
        {
            return failRoute(PChar->id, PChar->getName(), why.c_str());
        }
    }
    else if (rideAhead && !rideWait && !exitService)
    {
        if (walk.dockApproach == timer::time_point{})
        {
            walk.dockApproach = tick;
        }
        else if (tick - walk.dockApproach >= cap)
        {
            return failRoute(PChar->id, PChar->getName(), "over the hop cap");
        }
    }
    else if (!rideAhead || rideWait)
    {
        walk.dockApproach = {};
    }
    if (!perHopClock(walk) && !onService && !rideAhead && walk.started != timer::time_point{} && tick - walk.started >= cap)
    {
        return failRoute(PChar->id, PChar->getName(), "over the hop cap");
    }
    if (walk.farmDropHops)
    {
        walk.farmDropHops = false;
        walk.hops.clear();
        walk.at           = 0;
        walk.progressOn   = false;
        walk.meshSet      = false;
        walk.hopClock     = {};
        walk.hopPauseAt   = {};
        walk.hopBudgetHop = static_cast<std::size_t>(-1);
    }

    // It joined a party on the way: a free road chosen while nobody waited is planned again with the party's clock. Not on a ride.
    if (walk.plannedAlone && PChar->PParty != nullptr && !rideWait && walk.warp.phase == WarpPhase::Idle &&
        !onAnyVoyage(static_cast<uint16>(PChar->getZone())) && (walk.freeRoad || (walk.search && walk.search->fund.on)))
    {
        walk.plannedAlone = false;
        walk.freeRoad     = false;
        dropPaidPlan(walk, "joined a party");
    }
    if (!walk.search && walk.hops.empty())
    {
        // Each member searches for itself. A goal that just changed still waits out the gap, and a full tick budget waits one tick.
        if (memberPlan(walk.tripWhat))
        {
            const auto stamped = gMemberSearch.find(PChar->id);
            if (stamped != gMemberSearch.end() && tick < stamped->second + kMemberSearchGap)
            {
                stand(PChar);
                return RouteMove::Moving;
            }
            if (!planRoom(tick, realFollow(walk)))
            {
                notePlannerWait(PChar->id, tick);
                // S415 R7: the wait for a plan slot starts here (FIFO order), not at the first slice.
                if (walk.planSince == timer::time_point{} || !planAskFresh(walk, tick))
                {
                    walk.planSince = tick;
                }
                // S415 R8: a waiter at the gate (no search yet) that keeps asking.
                walk.planGate = true;
                walk.planAsk  = tick;
                stand(PChar);
                return RouteMove::Moving;
            }
            gMemberSearch[PChar->id] = tick;
        }
        beginSearch(walk, PChar);
    }
    if (walk.search)
    {
        const auto result = resume(walk, PChar, tick);
        if (result == PlanResult::Pending)
        {
            return RouteMove::Moving;
        }
        if (result == PlanResult::Over)
        {
            // Land route past the cap, and no ship was the crossing. Do not instant-hop a boat.
            // This start zone only. A later plan from a closer zone is not refused.
            // UNBLOCK_GRANTS (owner rule, Dec 8): an errand road over the cap travels instead of failing, never into a zone
            // that has killed this bot twice in the last hour.
            // S415 R52c (review 1): "warped" only once travel() has started the zone change. A refused travel (a zone-loop
            // hold, a move swap) used to log the line, wait 5 s and plan the whole 90-min search again; now it is a hop
            // deny and a failed route like any other refusal (the errand's backoff, then a fresh try).
            if (unblockGrantsOn() && questgroup::errandTrip(walk.tripWhat) && spotSet(walk.goalAt) && !errandDeathZone(PChar->id, walk.goal, tick))
            {
                const auto goalZone = walk.goal;
                const auto goalSpot = walk.goalAt;
                const auto overMin  = walk.overSec / 60.0f;
                const auto from     = PChar->getZone();
                const std::string what{ walk.tripWhat };
                dropPaidPlan(walk, "over the hop cap, unblock warp");
                if (const auto moved = travelHop(walk, PChar, goalZone, goalSpot); moved == RouteMove::Zoning || moved == RouteMove::Failed)
                {
                    if (moved == RouteMove::Zoning)
                    {
                        ShowInfoFmt("bots: {} warped to {} (unblock: {} over the hop cap, {:.0f} min)", PChar->getName(), zoneLabel(goalZone), what, overMin);
                    }
                    return moved;
                }
                noteHopDeny(PChar->id, from, goalZone);
                return failRoute(PChar->id, PChar->getName(), fmt::format("over the hop cap ({} -> {}, warp refused)", zoneLabel(from), zoneLabel(goalZone)));
            }
            noteHopDeny(PChar->id, PChar->getZone(), walk.goal);
            if (walk.meetPlanRefuse)
            {
                const auto nMin = static_cast<int>(walk.overSec / 60.0f + 0.5f);
                const auto mMin = static_cast<int>((walk.meetBudgetSec + 59.0f) / 60.0f);
                return failRoute(PChar->id, PChar->getName(),
                                 fmt::format("over the hop cap: {} min of {} planned, hop 0 of {}", nMin, mMin, walk.meetHopCount));
            }
            noteOverPair(PChar, walk);
            // S415 R52: the pair and the price (the evidence had no goal for the refusals). The prefix is unchanged.
            auto capMin = questgroup::tripCapMinutes(questTripsOn(), walk.tripWhat, moveHopMinutes(), questTripMinutes());
            if (meetWalkFixOn() && walk.tripWhat == "party")
            {
                capMin = static_cast<int>(meetTripMaxMinutes());
            }
            // S415 R52c (review 11): overSec is the goal's price from this search (beginSearch clears it); 0 means the search
            // ended over the cap without reaching the goal, so the line says "> cap".
            const auto price = walk.overSec > 0.0f ? fmt::format("{:.0f} min > {} min", walk.overSec / 60.0f, capMin) : fmt::format("over {} min", capMin);
            return failRoute(PChar->id, PChar->getName(), fmt::format("over the hop cap ({} -> {}, {})", zoneLabel(PChar->getZone()), zoneLabel(walk.goal), price));
        }
        if (result == PlanResult::Same)
        {
            return giveUp(walk, PChar, "same hop");
        }
        if (result == PlanResult::None)
        {
            // Warps, rides, and services were already in this search. A missing pass with no other
            // hop is unreachable: drop it. A same-continent miss still walks the nearest exit.
            if (const auto why = shipGapBlock(PChar->getZone(), walk.goal, PChar); !why.empty())
            {
                return dropShipGap(walk, PChar, why);
            }
            if (!installEscape(walk, PChar))
            {
                return giveUp(walk, PChar, "no zone line");
            }
        }
    }

    if (walk.hops.empty())
    {
        if (const auto why = shipGapBlock(PChar->getZone(), walk.goal, PChar); !why.empty())
        {
            return dropShipGap(walk, PChar, why);
        }
        return giveUp(walk, PChar, "no zone line");
    }

    while (walk.at < walk.hops.size())
    {
        const auto& planned = walk.hops[walk.at];
        if (planned.kind == HopKind::Ride || planned.kind == HopKind::Exit)
        {
            if (PChar->getZone() == planned.warp.to)
            {
                if (planned.kind == HopKind::Ride && walk.ride.boarded)
                {
                    ShowInfoFmt("bots: {} lands in {}", PChar->getName(), zoneLabel(PChar->getZone()));
                }
                if (planned.kind == HopKind::Ride)
                {
                    // Log only: the ledger's trip ends on the landing. In the landing zone without a boarding is a drop.
                    if (!gRideLedger.land(PChar->id))
                    {
                        noteUnboardedRide(walk, PChar->getName(), "in the landing zone without boarding");
                    }
                    // RIDE_KEEP: the kept ride was this plan's last hop. Plan again from the landing toward the goal the
                    // ride was kept for (the same steps as a landed fallback warp). `planned` is not read after this.
                    if (walk.rideKept)
                    {
                        dropPaidPlan(walk, "kept ride landed");
                        beginSearch(walk, PChar);
                        return RouteMove::Moving;
                    }
                }
                advanceHop(walk, HopClear{ .ride = true });
                // The voyage is not the next walk's clock. Restart it so the cap does not fire for the walk already done.
                walk.started = tick;
                continue;
            }
            return runService(walk, PChar, bot, packets, planned, tick);
        }
        if (planned.kind == HopKind::Chocobo || planned.kind == HopKind::Outpost)
        {
            const auto& link = planned.warp;
            const bool  stay = planned.kind == HopKind::Chocobo && link.from == link.to;
            const bool  there = PChar->getZone() == link.to && (!stay || rentalChocobo(PChar));
            if (there)
            {
                noteServiceLand(PChar, planned);
                advanceHop(walk, HopClear{ .warp = true, .ride = true });
                walk.started = {};
                continue;
            }
            if (PChar->getZone() != link.from)
            {
                dropPaidPlan(walk, "in a zone the plan did not enter");
                return RouteMove::Moving;
            }
            return runMenuHop(walk, PChar, bot, packets, planned, tick, "mission");
        }
        if (planned.kind != HopKind::Line)
        {
            const auto& link = planned.warp;
            if (PChar->getZone() == link.to)
            {
                if (walk.warp.at == walk.at && (walk.warp.counted || walk.warp.phase != WarpPhase::Idle))
                {
                    noteWarp(PChar, walk, link);
                }
                // A fallback warp is one hop. The plan from here is a new search, or the end of the hop list fails closed.
                if (walk.fallbackWarp)
                {
                    walk.fallbackWarp = false;
                    dropPaidPlan(walk);
                    beginSearch(walk, PChar);
                    return RouteMove::Moving;
                }
                advanceHop(walk, HopClear{ .warp = true });
                continue;
            }
            if (PChar->getZone() != link.from)
            {
                dropPaidPlan(walk, "in a zone the plan did not enter");
                return RouteMove::Moving;
            }
            if (!walk.announced)
            {
                if (planned.kind == HopKind::Home)
                {
                    ShowInfoFmt("bots: {} walks to a home point toward {}", PChar->getName(), zoneLabel(link.to));
                }
                else if (planned.kind == HopKind::Guide)
                {
                    ShowInfoFmt("bots: {} walks to a survival guide toward {}", PChar->getName(), zoneLabel(link.to));
                }
                walk.announced = true;
                if (walk.started == timer::time_point{})
                {
                    walk.started = tick;
                }
            }
            return runWarp(walk, PChar, bot, packets, planned, tick);
        }
        if (planned.line >= gEdges.size())
        {
            return giveUp(walk, PChar, "no zone line");
        }
        const auto lineIndex = planned.line;
        const Edge hop       = gEdges[lineIndex];
        // A shop or citizen that stops gaining on this door tries another exit. The trip ends
        // only when no other exit is left, and that end is the one "no progress" line.
        const auto anotherExit = [&]() -> bool
        {
            if (walk.tripWhat != "shop" && walk.tripWhat != "citizen")
            {
                return false;
            }
            if (!takeNextLine(walk, PChar, hop, lineIndex))
            {
                return false;
            }
            walk.progressOn = false;
            return true;
        };
        if (PChar->getZone() == hop.to)
        {
            advanceHop(walk, {});
            // S415 R52 (1) QUEST_TRIPS: an errand's wall clock is per zone leg. The next hop's announce starts it again.
            if (questgroup::legClock(questTripsOn(), walk.tripWhat))
            {
                walk.started = {};
            }
            continue;
        }
        if (PChar->getZone() != hop.from)
        {
            // Homepoint, or a zone this plan did not enter. A new plan from here, not the stuck replan.
            dropPaidPlan(walk, "in a zone the plan did not enter");
            return RouteMove::Moving;
        }
        if (farmWalkFixOn() && walk.tripWhat == "farm" && walk.routeBot != nullptr &&
            farmLineBanned(PChar->id, walk.routeBot->farmItem, static_cast<uint16>(walk.goal), hop.lineId, tick))
        {
            // The same skip a shop or citizen uses when this door will not do. The trip ends only
            // when no other door into this hop's zone is left.
            if (takeNextLine(walk, PChar, hop, lineIndex))
            {
                walk.progressOn = false;
                continue;
            }
            return failRoute(PChar->id, PChar->getName(), "banned line");
        }

        if (!walk.announced)
        {
            const std::string deadClause = walk.at == 0 && walk.valkurmLineDead ? partylocal::valkurmDeadClause(zoneLabel(hop.from), zoneLabel(walk.goal)) : std::string{};
            ShowInfoFmt("bots: {} walks to zone line {} toward {}{}", PChar->getName(), hop.tag, zoneLabel(hop.to), deadClause);
            // Once per first hop, and not again for the same line and goal inside 5 min (a stuck replan). A different
            // line (the walk turning around) is said at once. The seconds are the ones beginSearch stored.
            if (walk.at == 0 && walk.detourDoor != 0)
            {
                using DetourKey = std::tuple<uint32, uint32, uint16>;
                static std::map<DetourKey, timer::time_point> said;
                const DetourKey key{ PChar->id, lineIndex, static_cast<uint16>(walk.goal) };
                const auto      prior = said.find(key);
                if (prior == said.end() || tick - prior->second >= std::chrono::minutes(5))
                {
                    said[key] = tick;
                    const std::string ago  = walk.detourAgoSec < 0 ? std::string("no zone-in stamp") : std::to_string(walk.detourAgoSec) + " s after zone-in";
                    const auto*       lead = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
                    std::string       role = partylocal::detourRole(true, {});
                    if (lead != nullptr && lead != PChar)
                    {
                        role = partylocal::detourRole(false, lead->getName());
                    }
                    ShowInfoFmt("bots: {} takes zone line {} toward {} with the landing door refused ({}, trip {}, {}, goal {}, refused door to {})",
                                PChar->getName(), hop.tag, zoneLabel(hop.to), ago, walk.tripWhat, role, zoneLabel(walk.goal),
                                zoneLabel(static_cast<xi::ZoneId>(walk.detourDoor)));
                }
                if (said.size() > 4096)
                {
                    std::erase_if(said, [&](const auto& row) { return tick - row.second >= std::chrono::minutes(5); });
                }
            }
            walk.announced   = true;
            walk.hopFromFlat = distance(PChar->loc.p, hop.origin, true); // WALKS2 fix: deadLineCross' "gained"
            if (walk.started == timer::time_point{})
            {
                walk.started = tick;
            }
        }
        if (detour(walk, PChar, bot, packets, hop, tick))
        {
            // Walking off to register a crystal is not a stall toward the line.
            walk.progressOn = false;
            return RouteMove::Moving;
        }
        if (walk.backing)
        {
            walk.backing = false;
        }

        // A zone-in that lands inside the return line used to cross it on the next tick.
        if (PChar->m_PrevZonelineID != walk.doorLine)
        {
            walk.doorLine    = PChar->m_PrevZonelineID;
            walk.clearedDoor = false;
        }
        if (!walk.clearedDoor && pairedArrival(PChar, hop))
        {
            if (distance(PChar->loc.p, hop.origin, true) > kLineRange)
            {
                walk.clearedDoor = true;
            }
            else
            {
                // progressStalled treats "within 5 yalms" as arrived, and this landing is about 5.
                if (!walk.progressOn || walk.progressHop != walk.at)
                {
                    walk.progressOn   = true;
                    walk.progressHop  = walk.at;
                    walk.progressPlan = walk.stallLeg;
                    walk.progressAt   = tick;
                    walk.progressDist = distance(PChar->loc.p, hop.origin, true);
                    walk.progressPos  = PChar->loc.p;
                    walk.progressHasPrev = false;
                }
                const auto wait = moveFallbackSeconds() > 0 ? moveFallbackSeconds() : 15;
                if (tick - walk.progressAt >= std::chrono::seconds(wait))
                {
                    if (takeNextLine(walk, PChar, hop, lineIndex))
                    {
                        continue;
                    }
                    walk.clearedDoor = true;
                }
                else
                {
                    stepBack(PChar, hop.origin, tick, what);
                    return RouteMove::Moving;
                }
            }
        }

        // Town-walk fix: inside the cross with no stand, walk the door. The stop is the stand radius.
        // Stopping at the cross radius takes no step at 23.5, and the fallback then logs "no path".
        const float lineFlat = distance(PChar->loc.p, hop.origin, true);
        const bool  lineWide = campWalkFromTownFixOn() && hop.tag == "z2w2" && static_cast<uint16>(hop.from) == partylocal::kJugnerForest;
        bool        walkDoor = false;
        if (campWalkFromTownFixOn() && lineFlat <= kLineRange)
        {
            if (!walk.meshSet || walk.meshLine != lineIndex)
            {
                const auto at = lineStandPoint(PChar->loc.zone, hop.origin, PChar->loc.p, lineWide);
                if (at.take == MeshTake::Later)
                {
                    moveToward(PChar, hop.origin, noStandStepWithin(lineFlat, kLineRange, kLineStand), tick);
                    return RouteMove::Moving;
                }
                noteLineMesh(walk, PChar, hop, lineIndex, at);
            }
            walkDoor = noStandSkipCross(true, walk.meshOk, lineFlat, kLineRange, kLineStand);
        }

        if (!walkDoor && lineFlat <= kLineRange)
        {
            walk.progressAt   = tick;
            walk.progressDist = distance(PChar->loc.p, hop.origin, true);
            walk.progressPos  = PChar->loc.p;
            walk.progressHasPrev = false;
            walk.progressOn   = true;
            walk.progressHop  = walk.at;
            walk.progressPlan = walk.stallLeg;
            // The line leaves this process. Land in the camp zone, not the first zone past the gate.
            if (campLeavesMap(walk, hop.to))
            {
                position_t prefer = walk.goalAt;
                if (hop.to == walk.goal && spotSet(hop.destination))
                {
                    prefer = hop.destination;
                }
                const auto step = finishCampHandoff(walk, PChar, prefer);
                if (step == RouteMove::Holding)
                {
                    stand(PChar);
                    return RouteMove::Holding;
                }
                return step;
            }
            if (rentalChocobo(PChar) && !zoneMountOk(hop.to))
            {
                if (!moveServicesOn() || bot == nullptr || packets == nullptr)
                {
                    if (takeNextLine(walk, PChar, hop, lineIndex))
                    {
                        continue;
                    }
                    return replan(PChar->id, PChar->getName(), hop.origin, HopKind::Line, lineIndex);
                }
                if (walk.dismountHop != walk.at)
                {
                    walk.dismountHop = walk.at;
                    walk.dismountAt  = tick;
                }
                dismountOnce(PChar, bot, packets, "no mount zone", tick);
                if (tick - walk.dismountAt >= serviceGiveUp())
                {
                    walk.dismountHop = static_cast<std::size_t>(-1);
                    walk.dismountAt  = {};
                    if (takeNextLine(walk, PChar, hop, lineIndex))
                    {
                        continue;
                    }
                    return replan(PChar->id, PChar->getName(), hop.origin, HopKind::Line, lineIndex);
                }
                stand(PChar);
                return RouteMove::Moving;
            }
            const auto cross  = tryCross(PChar, hop);
            if (cross == Cross::Held)
            {
                stand(PChar);
                return RouteMove::Holding;
            }
            if (cross == Cross::No)
            {
                ++walk.refusals;
                if (walk.refusals >= 2)
                {
                    if (takeNextLine(walk, PChar, hop, lineIndex))
                    {
                        continue;
                    }
                    return replan(PChar->id, PChar->getName(), hop.origin, HopKind::Line, lineIndex);
                }
                walk.backing = true;
                stepBack(PChar, hop.origin, tick, what);
                return RouteMove::Moving;
            }
            // This process is about to lose the bot. The next map plans again from the arrival.
            noteLineCross(walk.tripWhat, lineIndex, tick);
            gCityStuck.erase(PChar->id);
            if (splitMode() && !zoneLocal(hop.to))
            {
                eraseWalk(PChar->id);
            }
            return RouteMove::Zoning;
        }

        // S415 R1 (routing fix, no switch): lineStandPoint keeps the stand on the bot's floor (its y). Snapped from
        // across the zone, that floor is wherever the bot stood then (a valley under a ridge line, a ledge), and the
        // stand can be a point the bot cannot reach from the line's side. Judge it once more from near the line.
        // A re-snap that finds no stand keeps the old one: the no-stand branch below would change how the hop ends.
        // The old stand lives on the Walk until the re-snap gives a Point or None (a deferred query answers later).
        if (standResnap(walk.meshSet && walk.meshOk, walk.meshLine == lineIndex, walk.meshFar, distance(PChar->loc.p, hop.origin, true), kMeshResnapNear))
        {
            walk.resnapOld = walk.meshAt;
            walk.meshSet   = false;
            walk.meshFar   = false;
        }
        // S415 R2: a None judged from far away is judged again near the line too. From across the zone the bot's floor
        // is 12-27 yalms off the line's, so lineStandPoint answered None for 64 of 65 stalls. This re-judge is final
        // (meshFar is cleared): None again keeps the no-stand branch, now from within kMeshResnapNear.
        // On the sampled gap the stall clock does not run, and the stand is not re-judged from off the mesh.
        if (roadBridgeSkipsStall(walk.bridge.on, walk.bridge.phase))
        {
            farLineWalk(walk, PChar, hop, lineIndex, tick);
            return RouteMove::Moving;
        }
        if (noStandResnap(walk.meshSet && !walk.meshOk, walk.meshLine == lineIndex, walk.meshFar, distance(PChar->loc.p, hop.origin, true), kMeshResnapNear))
        {
            walk.meshSet   = false;
            walk.meshFar   = false;
            walk.rejudging = true;
        }
        const std::optional<position_t> resnapFrom = walk.meshLine == lineIndex ? walk.resnapOld : std::nullopt;
        if (!walk.meshSet || walk.meshLine != lineIndex)
        {
            const auto at = lineStandPoint(PChar->loc.zone, hop.origin, PChar->loc.p, lineWide);
            if (at.take == MeshTake::Later)
            {
                // Leave meshSet clear so the next tick asks again. Keep walking the line instead of stopping.
                moveToward(PChar, hop.origin, noStandStepWithin(lineFlat, kLineRange, kLineStand), tick);
                return RouteMove::Moving;
            }
            else
            {
                walk.resnapOld.reset();
                if (walk.meshLine != lineIndex)
                {
                    walk.standBack = false;
                }
                walk.meshSet  = true;
                walk.meshLine = lineIndex;
                walk.stepOn   = false;
                walk.meshFar  = distance(PChar->loc.p, hop.origin, true) > kMeshResnapFar;
                if (std::exchange(walk.rejudging, false))
                {
                    if (at.take == MeshTake::Point)
                    {
                        ShowInfoFmt("bots: {} re-judges zone line {} near the line: stand {:.1f},{:.1f},{:.1f}", PChar->getName(), hop.tag, at.point.x, at.point.y,
                                    at.point.z);
                    }
                    else
                    {
                        ShowInfoFmt("bots: {} re-judges zone line {} near the line: no stand (flat {:.1f} dy {:.1f})", PChar->getName(), hop.tag,
                                    distance(PChar->loc.p, hop.origin, true), PChar->loc.p.y - hop.origin.y);
                    }
                }
                // A via row with a goal (farViaBeforeStand): no stand from this far, so the via walk below runs. noStandResnap judges it
                // again near the line. MOVE_FALLBACK 0 has no far walk, so it keeps the stand.
                const auto viaZone   = static_cast<uint16>(PChar->getZone());
                const bool viasFirst = moveFallbackSeconds() > 0 && farViaLive(viaZone) &&
                                       farViaBeforeStand(farViaRow(viaZone, hop.tag), PChar->loc.p.x, PChar->loc.p.z,
                                                         distance(PChar->loc.p, hop.origin, true), kMeshResnapFar);
                // FAR_DEEP_SEARCH: the same from far away on any line, so the deeper plan is asked before the stand is walked to.
                const bool deepFirst = moveFallbackSeconds() > 0 && !walk.standBack && fardeep::plannerBeforeStand(farDeepOn(), distance(PChar->loc.p, hop.origin, true));
                walk.standPutOff     = deepFirst && !viasFirst && at.take == MeshTake::Point;
                if (at.take == MeshTake::Point && !viasFirst && !deepFirst)
                {
                    walk.meshOk = true;
                    walk.meshAt = at.point;
                    gLineSnaps[PChar->id] = { lineIndex, timer::now() }; // S415 R40: the inviter's line hold
                    if (resnapFrom && distance(*resnapFrom, at.point) > 0.05f)
                    {
                        // Gains toward the new stand are measured from here, not against the old stand's minimum.
                        stepOnRebase(walk, distance(PChar->loc.p, at.point, true), PChar->loc.p);
                    }
                    if (resnapFrom && distance(*resnapFrom, at.point) > 5.0f)
                    {
                        ShowInfoFmt("bots: {} re-snaps zone line {} stand {:.1f},{:.1f},{:.1f} -> {:.1f},{:.1f},{:.1f}", PChar->getName(), hop.tag, resnapFrom->x,
                                    resnapFrom->y, resnapFrom->z, at.point.x, at.point.y, at.point.z);
                    }
                    else if (distance(at.point, hop.origin) > 0.05f && routeNoted(PChar->id, 's', lineIndex))
                    {
                        ShowInfoFmt("bots: {} snap zone line {} to the mesh at {:.1f},{:.1f},{:.1f}", PChar->getName(), hop.tag, at.point.x, at.point.y, at.point.z);
                    }
                    // Once per line. Clearing every tick would reset guardWalk's stuck timer.
                    clearStuck(PChar->id);
                }
                else if (resnapFrom)
                {
                    walk.meshOk = true;
                    walk.meshAt = *resnapFrom;
                }
                else
                {
                    walk.meshOk = false;
                }
            }
        }
        if (!walk.meshOk)
        {
            // The stand is judged from the bot's floor. Failing it from across the zone is not
            // "no path": walk to the line and judge it again once the cross is in range.
            // Town-walk fix: already inside the cross with no stand walks the same way. The progress
            // clock fails it. Off, that case still fails at once below.
            // MOVE_FALLBACK 0 has no stall clock, so that walk would never give up. Replan instead.
            if (moveFallbackSeconds() > 0 &&
                noStandInRange(campWalkFromTownFixOn(), distance(PChar->loc.p, hop.origin, true), kLineRange) == NoStandStep::Walk)
            {
                if (progressStalled(walk, PChar, hop.origin, tick, false, farmRoutePocket(walk, PChar, lineIndex)))
                {
                    if (const auto crossed = deadLineCross(walk, PChar, hop, lineIndex, tick, farmDeadEnd(walk, PChar, hop), false)) // WALKS2 C
                    {
                        return *crossed;
                    }
                    noteLineStall(walk, PChar, hop, lineIndex, tick);
                    if (anotherExit())
                    {
                        continue;
                    }
                    const auto farmAct = applyFarmStall(walk, PChar, hop, lineIndex);
                    if (farmAct == FarmStallDone::Retry)
                    {
                        continue;
                    }
                    if (farmAct == FarmStallDone::Fail)
                    {
                        return RouteMove::Failed;
                    }
                    logPartyStall(walk, PChar, hop, "no stand");
                    if (partyStallRetry(walk, PChar, hop, lineIndex))
                    {
                        continue;
                    }
                    return doFallback(walk, PChar, "no progress");
                }
                // S415 R2: judged far, the walk follows its own navmesh route (bot_stall.h FarRoute) until the re-judge.
                if (walk.meshFar)
                {
                    farLineWalk(walk, PChar, hop, lineIndex, tick);
                    const bool planned = walk.farLine == lineIndex && walk.farHop == walk.at && walk.farPlanAt != timer::time_point{};
                    if (fardeep::backToStand(walk.standPutOff, planned, farRouteFollowed(walk.farKind, walk.farChainOn), walk.farPend.on || walk.farPend.begun))
                    {
                        // Judged again next tick, from here: the stand walk, as with the switch off.
                        walk.standPutOff = false;
                        walk.standBack   = true;
                        walk.meshSet     = false;
                        walk.meshFar     = false;
                        ShowInfoFmt("bots: {} far plan to zone line {} failed, back to its stand", PChar->getName(), hop.tag);
                    }
                    return RouteMove::Moving;
                }
                moveToward(PChar, hop.origin, noStandStepWithin(lineFlat, kLineRange, kLineStand), tick);
                return RouteMove::Moving;
            }
            // WALKS2 fix: no stand, judged from beside the line: the dead line is crossed here too.
            if (const auto crossed = deadLineCross(walk, PChar, hop, lineIndex, tick, false, false))
            {
                return *crossed;
            }
            if (takeNextLine(walk, PChar, hop, lineIndex))
            {
                continue;
            }
            if (moveFallbackSeconds() > 0)
            {
                return doFallback(walk, PChar, "no path");
            }
            return replan(PChar->id, PChar->getName(), hop.origin, HopKind::Line, lineIndex);
        }

        const auto label = what.empty() ? std::string_view("a zone line") : what;
        // The snapped stand can sit up to kLineRange from the line, and guardWalk stops kLineStand short
        // of it: a bot on the far side then stood just outside kLineRange forever. A party walk steps on
        // toward the line itself, and keeps stepping on until this hop ends: handing back to guardWalk
        // once the path wandered past 5 yalms from the stand paced the bot between the two forever.
        // While stepping on, the clock measures against the line. If the mesh will not take it there,
        // the clock fires.
        const bool stepping = walk.stepOn && walk.stepOnLine == lineIndex && walk.stepOnHop == walk.at;
        const bool atStand  = distance(PChar->loc.p, walk.meshAt, true) <= kLineStand + 1.0f;
        // The first step-on tick moves the clock's baseline from the stand to the line, or the
        // stand-measured distance would hide (or fake) gains toward the line.
        if (stepOnLatches(partyWalkLabel(walk.tripWhat), stepping, atStand))
        {
            stepOnRebase(walk, distance(PChar->loc.p, hop.origin, true), PChar->loc.p);
        }
        if (stepOnNow(partyWalkLabel(walk.tripWhat), stepping, atStand))
        {
            walk.stepOn     = true;
            walk.stepOnLine = lineIndex;
            walk.stepOnHop  = walk.at;
        }
        const bool stepOnLine = walk.stepOn && walk.stepOnLine == lineIndex && walk.stepOnHop == walk.at;
        if (progressStalled(walk, PChar, stepOnLine ? hop.origin : walk.meshAt, tick, true, farmRoutePocket(walk, PChar, lineIndex)))
        {
            if (const auto crossed = deadLineCross(walk, PChar, hop, lineIndex, tick, atStand || stepOnLine || farmDeadEnd(walk, PChar, hop), false)) // WALKS2 C
            {
                return *crossed;
            }
            noteLineStall(walk, PChar, hop, lineIndex, tick);
            if (anotherExit())
            {
                continue;
            }
            const auto farmAct = applyFarmStall(walk, PChar, hop, lineIndex);
            if (farmAct == FarmStallDone::Retry)
            {
                continue;
            }
            if (farmAct == FarmStallDone::Fail)
            {
                return RouteMove::Failed;
            }
            logPartyStall(walk, PChar, hop, stepOnLine ? "step-on" : "stand");
            if (partyStallRetry(walk, PChar, hop, lineIndex))
            {
                continue;
            }
            return doFallback(walk, PChar, "no progress");
        }
        if (stepOnLine)
        {
            moveToward(PChar, hop.origin, kLineRange - 1.0f, tick);
            return RouteMove::Moving;
        }
        const auto goal = guardWalk(PChar, walk.meshAt, kLineStand, tick, label);
        if (goal.take == WalkTake::Stop)
        {
            // WALKS2 fix: guardWalk gives up at ~30 s, before the 60 s clock above: the dead line is crossed here too.
            if (const auto crossed = deadLineCross(walk, PChar, hop, lineIndex, tick, atStand, true))
            {
                return *crossed;
            }
            if (anotherExit())
            {
                continue;
            }
            if (moveFallbackSeconds() > 0)
            {
                return doFallback(walk, PChar, "stuck");
            }
            if (takeNextLine(walk, PChar, hop, lineIndex))
            {
                continue;
            }
            return replan(PChar->id, PChar->getName(), hop.origin, HopKind::Line, lineIndex);
        }
        moveToward(PChar, goal.point, goal.stop, tick);
        return RouteMove::Moving;
    }

    // The escape hop landed. Search again from here. A second miss fails below on the next plan.
    if (walk.escaped)
    {
        walk.hops.clear();
        resetHop(walk, HopClear{ .zeroAt = true, .mesh = true, .search = true });
        beginSearch(walk, PChar);
        return RouteMove::Moving;
    }
    return giveUp(walk, PChar, "no zone line");
}

auto routeFree(CCharEntity* PChar, const xi::ZoneId zone, const position_t& pos, const char* what, const timer::time_point tick, Bot* bot, PacketSystem* packets) -> RouteMove
{
    if (PChar == nullptr || what == nullptr)
    {
        return RouteMove::Failed;
    }
    // The markings walk stops at the entry zone. The interior is not a destination.
    if (dynamisZone(zone))
    {
        ShowInfoFmt("bots: {} route failed ({}): dynamis interior", PChar->getName(), what);
        endFreeRoute(PChar->id);
        return RouteMove::Failed;
    }
    // A pool errand has no Wings of the Goddess reason. Do not plan a guide or a chocobo into [S].
    if (pastZone(zone))
    {
        ShowInfoFmt("bots: {} route failed ({}): past zone", PChar->getName(), what);
        endFreeRoute(PChar->id);
        return RouteMove::Failed;
    }
    // Prices come down before the walk. The replay drops the hold; the next call plans.
    if (bazaarHoldZone(PChar, zone, pos, what))
    {
        return RouteMove::Holding;
    }
    // An errand and a camp do not reverse each other inside a minute. Standing is not a travel.
    if (moveSwapHeld(PChar, zone, what))
    {
        return RouteMove::Holding;
    }
    // Already standing in the past, and the errand is not. There is no zone line out, so take the instant move.
    if (PChar->loc.zone != nullptr && pastZone(PChar->getZone()))
    {
        travel(PChar, zone, pos, what);
        const bool moved = PChar->requestedZoneChange || PChar->status == xi::Status::Disappear || PChar->loc.destination == zone;
        endFreeRoute(PChar->id);
        return moved ? RouteMove::Zoning : RouteMove::Failed;
    }
    const auto step = routeToZone(PChar, zone, tick, what, bot, packets, pos);
    // Arrival only drops the walk. The fallback count has to go too, or the next errand inherits it.
    // A walk another owner still holds is not this arrival or this hop-cap refusal.
    if ((step == RouteMove::Arrived || step == RouteMove::Failed) && !foreignWalk(PChar->id, what, false, zone))
    {
        endRoute(PChar->id);
    }
    return step;
}

} // namespace bots
