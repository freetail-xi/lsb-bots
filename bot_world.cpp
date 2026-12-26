//
// Where bots go: level-appropriate camps, and spots near real players.
//
//   A camp is the spawn point of an ordinary monster close to the bot's level,
//   in an outdoor zone or dungeon. Read from the live zones, so it follows
//   whatever content the server has enabled.
//

#include "bots.h"
#include "bot_stall.h"
#include "bot_band_camps.h"
#include "bot_camp_anchor.h"
#include "bot_camp_reach.h"

#include "common/database.h"
#include "common/enum_traits.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "map/data/datasets/zones/mobs/dataset.h"
#include "map/data/datasets/zones/regions/dataset.h"
#include "map/data/datasets/zones/settings/dataset.h"
#include "map/data/loader.h"
#include "map/alliance.h"
#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/npc_entity.h"
#include "map/map_engine.h"
#include "map/navmesh/navmesh.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bots
{

// Zones from after the 75 era (June 2008 on): the Abyssea areas, and everything numbered 256 and up
// (Adoulin, Escha, Reisenjima, Dynamis - Divergence...). A test-server login put a bot in Abyssea - La Theine.
auto afterEra(const uint16 zoneId) -> bool
{
    static constexpr std::array<uint16, 10> abyssea = { 15, 45, 132, 215, 216, 217, 218, 253, 254, 255 };
    return zoneId >= 256 || std::ranges::find(abyssea, zoneId) != abyssea.end();
}

namespace
{

// A mob with no spawn of its own (scripted, event, fished, or a template never placed) sits at the origin.
// The origin is often outside the playable map, so it is never a camp.
auto hasSpawnPoint(const CMobEntity* PMob) -> bool
{
    return PMob->m_SpawnPoint.x != 0.0f || PMob->m_SpawnPoint.z != 0.0f;
}

// QUFIM (CAMP_TABLE_WIKI): a camp place from a live spawn point also leaves out the yaml placeholder (1,1,1); a mob placed
// there stands inside the map's origin, not at a camp. Off: hasSpawnPoint, as before.
auto realSpawn(const position_t& pos) -> bool;

auto campSpawnPoint(const CMobEntity* PMob) -> bool
{
    return hasSpawnPoint(PMob) && (!campTableWikiOn() || realSpawn(PMob->m_SpawnPoint));
}

constexpr auto kFieldZones = static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon);

auto isField(const CZone* PZone) -> bool
{
    const auto type = static_cast<uint16>(PZone->GetTypeMask());
    return (type & kFieldZones) != 0 && (type & static_cast<uint16>(xi::ZoneType::Instanced)) == 0;
}

// Nation 0 San d'Oria, 1 Bastok, 2 Windurst. Same values as chars.nation and profile.nation.
// West Ronfaure, East Ronfaure, North Gustaberg, South Gustaberg, West Sarutabaruta, East Sarutabaruta.
constexpr std::array<std::array<xi::ZoneId, 2>, 3> kStartingAreas{ {
    { static_cast<xi::ZoneId>(100), static_cast<xi::ZoneId>(101) },
    { static_cast<xi::ZoneId>(106), static_cast<xi::ZoneId>(107) },
    { static_cast<xi::ZoneId>(115), static_cast<xi::ZoneId>(116) },
} };

auto zonesFor(const uint8 nation) -> std::vector<xi::ZoneId>
{
    std::vector<xi::ZoneId> zones;
    if (nation < kStartingAreas.size())
    {
        zones.push_back(kStartingAreas[nation][0]);
        zones.push_back(kStartingAreas[nation][1]);
        return zones;
    }

    for (const auto& pair : kStartingAreas)
    {
        zones.push_back(pair[0]);
        zones.push_back(pair[1]);
    }
    return zones;
}

auto inZones(const xi::ZoneId zone, const std::vector<xi::ZoneId>& zones) -> bool
{
    return std::ranges::find(zones, zone) != zones.end();
}

// findCamps first. Failing that, a Normal spawn the bot can still hunt: not entirely above it
// (min level <= bot + 1), and no weaker than the hunt floor (min level >= bot - 6). A spawn
// of rabbits does not count as a camp for a bot who will refuse every mob there.
auto spotsFor(const uint8 level, const std::vector<xi::ZoneId>& zones) -> std::vector<Place>
{
    std::vector<Place> spots;
    for (const auto& camp : findCamps(level))
    {
        if (inZones(camp.zone, zones))
        {
            spots.push_back(camp);
        }
    }
    if (!spots.empty())
    {
        return spots;
    }

    const auto floor = level > 6 ? static_cast<uint8>(level - 6) : static_cast<uint8>(0);
    for (auto& [zoneId, PZone] : g_PZoneList)
    {
        const auto zone = static_cast<xi::ZoneId>(zoneId);
        if (PZone == nullptr || !inZones(zone, zones))
        {
            continue;
        }

        snapshotMobs(PZone,
            [&](CMobEntity* PMob)
            {
                if (PMob->m_Type == xi::MobType::Normal && PMob->m_minLevel >= floor && PMob->m_minLevel <= level + 1 && campSpawnPoint(PMob))
                {
                    spots.push_back(Place{ zone, PMob->m_SpawnPoint });
                }
            });
    }
    return spots;
}

auto chooseSpot(const std::vector<Place>& spots) -> std::optional<Place>
{
    if (spots.empty())
    {
        return std::nullopt;
    }

    const auto& camp = spots[xirand::GetRandomNumber<std::size_t>(spots.size())];
    return Place{ camp.zone, spotNear(camp.zone, camp.pos, 5.0f, 25.0f, true).point };
}

// How often the starter-zone bot counts and camp lists are rebuilt. Login is 8 seconds apart,
// so a shorter window still sees the bot who just zoned in.
constexpr auto kStarterCache = std::chrono::seconds(4);
constexpr float kStarterNear = 40.0f; // another bot this close is sharing the camp
constexpr float kStarterFar  = 30.0f; // past hunt range, so a move is worth the walk

// Pool bots committed to the six starter zones, plus picks made since the last rebuild.
// A bot already walking or zoning to the other zone counts there, not where it still stands.
// Pending only covers picks since this rebuild, so one tick does not all choose the empty zone.
struct StarterLoad
{
    timer::time_point when{};
    struct Row
    {
        int                     bots{};
        std::vector<position_t> pos;
    };
    std::array<Row, 6> rows{};
    std::array<int, 6> pending{};
};

auto starterSlot(const xi::ZoneId zone) -> std::optional<std::size_t>
{
    std::size_t index = 0;
    for (const auto& pair : kStartingAreas)
    {
        for (const auto starter : pair)
        {
            if (zone == starter)
            {
                return index;
            }
            ++index;
        }
    }
    return std::nullopt;
}

// Where this bot counts. A travel target or a zone-line walk wins over the zone it is standing in,
// for as long as that trip lasts. preySpot in the other zone is handed to travel() on that look,
// so the travel target is the commitment. A same-zone preySpot is already the zone it stands in.
auto committedStarter(const CCharEntity* PChar) -> std::optional<xi::ZoneId>
{
    if (PChar == nullptr)
    {
        return std::nullopt;
    }

    if (charZoning(PChar) && starterSlot(PChar->loc.destination))
    {
        return PChar->loc.destination;
    }

    if (const auto goal = routeGoal(PChar->id); goal && starterSlot(*goal))
    {
        return *goal;
    }

    if (PChar->loc.zone != nullptr && starterSlot(PChar->getZone()))
    {
        return PChar->getZone();
    }
    return std::nullopt;
}

auto starterLoad() -> StarterLoad&
{
    static StarterLoad held;
    const auto         now = timer::now();
    if (held.when != timer::time_point{} && now >= held.when && now - held.when < kStarterCache)
    {
        return held;
    }

    held      = {};
    held.when = now;
    for (const auto& pair : kStartingAreas)
    {
        for (const auto zone : pair)
        {
            auto* PZone = zoneutils::GetZone(zone);
            if (PZone == nullptr)
            {
                continue;
            }
            PZone->ForEachChar(
                [&](CCharEntity* PChar)
                {
                    if (PChar == nullptr || !isPoolChar(PChar->id) || PChar->inMogHouse())
                    {
                        return;
                    }
                    const auto where = committedStarter(PChar);
                    if (!where)
                    {
                        return;
                    }
                    const auto slot = starterSlot(*where);
                    if (!slot || *slot >= held.rows.size())
                    {
                        return;
                    }
                    ++held.rows[*slot].bots;
                    // Camp spacing uses where they stand. A bot still walking is not at the camp yet.
                    if (PChar->loc.zone != nullptr && PChar->getZone() == *where)
                    {
                        held.rows[*slot].pos.push_back(PChar->loc.p);
                    }
                });
        }
    }
    return held;
}

struct SpotKey
{
    uint8 level{};
    uint8 nation{};
    auto operator<(const SpotKey& other) const -> bool
    {
        return level < other.level || (level == other.level && nation < other.nation);
    }
};

// Camps in each of the nation's two zones. Cached with the load, so a wave of seekers does not
// walk the mob list once per bot.
auto nationSpots(const uint8 level, const uint8 nation) -> const std::array<std::vector<Place>, 2>&
{
    struct Row
    {
        timer::time_point                    when{};
        std::array<std::vector<Place>, 2>    spots;
    };
    static std::map<SpotKey, Row> cache;
    const auto                    now = timer::now();
    auto&                         row = cache[SpotKey{ level, nation }];
    if (row.when != timer::time_point{} && now >= row.when && now - row.when < kStarterCache)
    {
        return row.spots;
    }
    row.spots[0] = spotsFor(level, { kStartingAreas[nation][0] });
    row.spots[1] = spotsFor(level, { kStartingAreas[nation][1] });
    row.when     = now;
    return row.spots;
}

// The quietest spawns, then one of those at random. far prefers a point past hunt range.
auto pickQuiet(const std::vector<Place>& spots, const std::vector<position_t>& bots, const position_t* from, const bool far) -> std::optional<Place>
{
    if (spots.empty())
    {
        return std::nullopt;
    }

    std::vector<Place> away;
    if (far && from != nullptr)
    {
        for (const auto& spot : spots)
        {
            if (distance(spot.pos, *from) > kStarterFar)
            {
                away.push_back(spot);
            }
        }
    }
    const auto& use = away.empty() ? spots : away;

    int                best = 1000000;
    std::vector<Place> tied;
    for (const auto& spot : use)
    {
        int near = 0;
        for (const auto& pos : bots)
        {
            if (distance(spot.pos, pos) < kStarterNear)
            {
                ++near;
            }
        }
        if (near < best)
        {
            best = near;
            tied.clear();
        }
        if (near == best)
        {
            tied.push_back(spot);
        }
    }
    return chooseSpot(tied);
}

} // namespace

// One walk of every loaded field, shared by every caller at this level. The band is the same
// window findCamps has always used (min at least level-1, max at most level+2). Each Place
// names its zone, so a later filter does not walk the mobs again. 60s, then the list is rebuilt.
constexpr auto kCampCache = std::chrono::seconds(60);

struct CachedCamps
{
    timer::time_point  when{};
    std::vector<Place> camps;
};

static auto applyCampBans(std::vector<Place> camps) -> std::vector<Place>
{
    if (camps.empty())
    {
        return camps;
    }
    const auto nowMs = partyLocalMs(timer::now());
    std::erase_if(camps, [&](const Place& camp) {
        return campreach::campPointBanned(campreach::sharedCampBans(), static_cast<uint16>(camp.zone), camp.pos.x, camp.pos.z, nowMs);
    });
    return camps;
}

auto findCamps(const uint8 level) -> std::vector<Place>
{
    static std::array<CachedCamps, 256> cache{};
    auto&                               row = cache[level];
    const auto                          now = timer::now();
    if (row.when != timer::time_point{} && now >= row.when && now - row.when < kCampCache)
    {
        return applyCampBans(row.camps);
    }

    std::vector<Place> camps;
    for (auto& [zoneId, PZone] : g_PZoneList)
    {
        if (PZone == nullptr || !isField(PZone) || afterEra(static_cast<uint16>(zoneId)))
        {
            continue;
        }

        snapshotMobs(PZone,
                     [&](CMobEntity* PMob)
                     {
                         if (PMob->m_Type == xi::MobType::Normal && PMob->m_minLevel + 1 >= level && PMob->m_maxLevel <= level + 2 && campSpawnPoint(PMob))
                         {
                             camps.push_back(Place{ zoneId, PMob->m_SpawnPoint });
                         }
                     });
    }

    row.when  = now;
    row.camps = camps;
    return applyCampBans(row.camps);
}

auto campZoneNames(const uint8 level, const std::size_t count) -> std::vector<std::string>
{
    std::map<xi::ZoneId, std::size_t> spawns;
    for (const auto& camp : findCamps(level))
    {
        spawns[camp.zone]++;
    }

    std::vector<std::pair<std::size_t, xi::ZoneId>> ranked;
    for (const auto& [zone, n] : spawns)
    {
        ranked.emplace_back(n, zone);
    }
    std::ranges::sort(ranked, std::greater{});

    std::vector<std::string> names;
    for (const auto& [n, zone] : ranked)
    {
        if (names.size() >= count)
        {
            break;
        }
        if (auto* PZone = zoneutils::GetZone(zone))
        {
            names.push_back(PZone->getName());
        }
    }
    return names;
}

auto inStartingArea(const xi::ZoneId zone) -> bool
{
    for (const auto& pair : kStartingAreas)
    {
        if (zone == pair[0] || zone == pair[1])
        {
            return true;
        }
    }
    return false;
}

// The nation whose starter zones this city or its neighboring fields belong to.
// Jeuno and everywhere else are unset: a bot there is not sent to its home nation.
auto regionNation(const xi::ZoneId zone) -> std::optional<uint8>
{
    for (uint8 nation = 0; nation < kStartingAreas.size(); ++nation)
    {
        if (zone == kStartingAreas[nation][0] || zone == kStartingAreas[nation][1])
        {
            return nation;
        }
    }
    const auto id = static_cast<uint16>(zone);
    if (id >= 230 && id <= 233)
    {
        return 0;
    }
    if (id >= 234 && id <= 237)
    {
        return 1;
    }
    if (id >= 238 && id <= 242)
    {
        return 2;
    }
    // The same field zones neighborZones lists for those cities, and not Jeuno's.
    static constexpr std::array<std::pair<uint16, uint8>, 14> fields{ {
        { 102, 0 }, { 140, 0 },
        { 108, 1 }, { 109, 1 }, { 172, 1 },
        { 117, 2 }, { 118, 2 }, { 145, 2 }, { 192, 2 },
        { 100, 0 }, { 101, 0 }, { 106, 1 }, { 107, 1 }, { 115, 2 },
    } };
    for (const auto& [field, nation] : fields)
    {
        if (field == id)
        {
            return nation;
        }
    }
    return std::nullopt;
}

// Jeuno, Selbina, and the rest have no region. The home nation is where that bot solos.
auto starterNation(const xi::ZoneId zone, const uint8 home) -> uint8
{
    if (const auto region = regionNation(zone))
    {
        return *region;
    }
    return home;
}

// Nation under 3 is chars.nation / profile.nation. Anything else: the other zone of the pair `here` belongs to.
auto otherStartingZone(const uint8 nation, const xi::ZoneId here) -> std::optional<xi::ZoneId>
{
    if (nation < kStartingAreas.size())
    {
        if (here == kStartingAreas[nation][0])
        {
            return kStartingAreas[nation][1];
        }
        if (here == kStartingAreas[nation][1])
        {
            return kStartingAreas[nation][0];
        }
        return std::nullopt;
    }

    for (const auto& pair : kStartingAreas)
    {
        if (here == pair[0])
        {
            return pair[1];
        }
        if (here == pair[1])
        {
            return pair[0];
        }
    }
    return std::nullopt;
}

// CROWD. The lighter starter zone, then a spawn with fewer bots nearby.
// stay is kept when it is not heavier by more than one, so seekers do not swap zones every look.
// from, when staying, prefers a spawn past hunt range. A null from has no distance preference.
auto spreadStarter(const uint8 level, const uint8 nation, const xi::ZoneId stay, const position_t* from) -> std::optional<Place>
{
    if (nation >= kStartingAreas.size())
    {
        return chooseSpot(spotsFor(level, zonesFor(nation)));
    }

    const auto& spots = nationSpots(level, nation);
    auto&       load  = starterLoad();
    const auto  z0    = kStartingAreas[nation][0];
    const auto  z1    = kStartingAreas[nation][1];
    const int   c0    = load.rows[nation * 2].bots + load.pending[nation * 2];
    const int   c1    = load.rows[nation * 2 + 1].bots + load.pending[nation * 2 + 1];

    const auto choose = [&](const std::size_t index, const std::vector<Place>& spot, const std::vector<position_t>& pos, const bool stayed) -> std::optional<Place>
    {
        auto place = pickQuiet(spot, pos, from, stayed);
        // Already standing in this zone: rows[].bots has them. Pending is a trip to the other one.
        if (place && !stayed)
        {
            ++load.pending[index];
        }
        return place;
    };

    if (spots[0].empty() && spots[1].empty())
    {
        return std::nullopt;
    }
    if (spots[0].empty())
    {
        return choose(nation * 2 + 1, spots[1], load.rows[nation * 2 + 1].pos, stay == z1);
    }
    if (spots[1].empty())
    {
        return choose(nation * 2, spots[0], load.rows[nation * 2].pos, stay == z0);
    }
    if (stay == z0 && c0 <= c1 + 1)
    {
        return choose(nation * 2, spots[0], load.rows[nation * 2].pos, true);
    }
    if (stay == z1 && c1 <= c0 + 1)
    {
        return choose(nation * 2 + 1, spots[1], load.rows[nation * 2 + 1].pos, true);
    }
    if (c0 < c1)
    {
        return choose(nation * 2, spots[0], load.rows[nation * 2].pos, false);
    }
    if (c1 < c0)
    {
        return choose(nation * 2 + 1, spots[1], load.rows[nation * 2 + 1].pos, false);
    }
    if (xirand::GetRandomNumber(2) == 0)
    {
        return choose(nation * 2, spots[0], load.rows[nation * 2].pos, stay == z0);
    }
    return choose(nation * 2 + 1, spots[1], load.rows[nation * 2 + 1].pos, stay == z1);
}

// Where a bot below SOLO_BELOW logs in. Nation under 3 keeps to that nation's two zones; otherwise any of the six.
// CROWD uses both zones, the lighter one first, instead of a random camp in whichever zone has more spawns.
auto soloPlace(const uint8 level, const uint8 nation) -> std::optional<Place>
{
    if (crowdOn() && nation < kStartingAreas.size())
    {
        return spreadStarter(level, nation, xi::ZoneId{}, nullptr);
    }
    return chooseSpot(spotsFor(level, zonesFor(nation)));
}

// True when soloPlace would return a camp. The answer is the empty-list check, not the navmesh
// point, and it is shared for a few seconds so an errand can drop toStarter without the walk.
auto starterSpotExists(const uint8 level, const uint8 nation) -> bool
{
    struct Key
    {
        uint8 level{};
        uint8 nation{};
        uint8 crowd{};

        auto operator<(const Key& other) const -> bool
        {
            if (level != other.level)
            {
                return level < other.level;
            }
            if (nation != other.nation)
            {
                return nation < other.nation;
            }
            return crowd < other.crowd;
        }
    };
    struct Row
    {
        timer::time_point when{};
        bool              any{};
    };
    static std::map<Key, Row> cache;
    const auto                crowd = static_cast<uint8>(crowdOn() && nation < kStartingAreas.size() ? 1 : 0);
    const auto                now   = timer::now();
    auto&                     row   = cache[Key{ level, nation, crowd }];
    if (row.when != timer::time_point{} && now >= row.when && now - row.when < kStarterCache)
    {
        return row.any;
    }
    bool any = false;
    if (crowd != 0)
    {
        const auto& spots = nationSpots(level, nation);
        any               = !spots[0].empty() || !spots[1].empty();
    }
    else
    {
        any = !spotsFor(level, zonesFor(nation)).empty();
    }
    row.when = now;
    row.any  = any;
    return any;
}

// A point on the navmesh between minRadius and maxRadius from around, or around itself if none turns up.
// later means the search waited: the anchor is not a placement. required runs the search anyway.
auto spotNear(const xi::ZoneId zone, const position_t& around, const float minRadius, const float maxRadius, const bool required) -> SpotNear
{
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone != nullptr && PZone->navMesh() != nullptr)
    {
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            if (!required && !pathbudget::allow())
            {
                return { true, {} };
            }
            pathbudget::Charge charge;
            if (const auto spot = PZone->navMesh()->findRandomPosition(around, maxRadius);
                spot && charsPosOk(*spot) && distance(*spot, around) >= minRadius)
            {
                auto pos     = *spot;
                pos.rotation = xirand::GetRandomNumber<uint8>(255);
                return { false, pos };
            }
        }
    }
    return { false, charsPosOk(around) ? around : position_t{} };
}

namespace
{

// Real players in each zone, walked once per tick. Ids only, so a logout cannot leave a dangling pointer.
bool                                    realBuilt = false;
std::unordered_map<uint16, std::vector<uint32>> realByZone;

void ensureRealPlayers()
{
    if (realBuilt)
    {
        return;
    }
    realBuilt = true;
    realByZone.clear();
    zoneutils::ForEachZone(
        [&](CZone* PZone)
        {
            if (PZone == nullptr)
            {
                return;
            }
            auto& ids = realByZone[static_cast<uint16>(PZone->GetID())];
            PZone->ForEachChar(
                [&](CCharEntity* PChar)
                {
                    if (PChar != nullptr && !isPoolChar(PChar->id))
                    {
                        ids.push_back(PChar->id);
                    }
                });
        });
}

} // namespace

void clearRealPlayers()
{
    realBuilt = false;
    realByZone.clear();
}

auto realPlayerIds(const xi::ZoneId zone) -> const std::vector<uint32>&
{
    ensureRealPlayers();
    static const std::vector<uint32> none;
    const auto                       it = realByZone.find(static_cast<uint16>(zone));
    return it == realByZone.end() ? none : it->second;
}

// A real player (not a pool bot, and not in a Mog House) standing within leeway of pos.
// A zone that can't be looked up counts as near, so a camp spot is not used unchecked.
// The id list can outlive a zone change. GetCharByID stays in this zone, so a player
// who has left is not matched by the position they now have somewhere else.
auto nearRealPlayer(const xi::ZoneId zone, const position_t& pos, const float leeway) -> bool
{
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return true;
    }

    for (const auto id : realPlayerIds(zone))
    {
        const auto* PChar = PZone->GetCharByID(id);
        if (PChar != nullptr && !PChar->inMogHouse() && distance(pos, PChar->loc.p) < leeway)
        {
            return true;
        }
    }
    return false;
}

// The real player standing within leeway, for a log line. A zone that is not loaded is not "someone".
auto realPlayerAt(const xi::ZoneId zone, const position_t& pos, const float leeway) -> CCharEntity*
{
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return nullptr;
    }

    for (const auto id : realPlayerIds(zone))
    {
        auto* PChar = PZone->GetCharByID(id);
        if (PChar != nullptr && !PChar->inMogHouse() && distance(pos, PChar->loc.p) < leeway)
        {
            return PChar;
        }
    }
    return nullptr;
}

// Leave the mob for a real player who is fighting it or has claimed it, or who is standing within
// PLAYER_LEEWAY and is not in this character's party. Another bot nearby does not count.
auto leaveForPlayers(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    if (PChar == nullptr || PMob == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }

    auto* PZone = zoneutils::GetZone(PChar->getZone());
    if (PZone == nullptr)
    {
        return false;
    }

    const auto& ids = realPlayerIds(PChar->getZone());
    if (ids.empty())
    {
        return false;
    }

    const float leeway = static_cast<float>(playerLeeway());
    for (const auto id : ids)
    {
        auto* POther = PZone->GetCharByID(id);
        if (POther == nullptr || POther == PChar || POther->inMogHouse())
        {
            continue;
        }

        // The bot's own party, or its alliance, is not "someone else's pull": their fight is the bot's fight.
        if (PChar->PParty != nullptr && POther->PParty != nullptr &&
            (POther->PParty == PChar->PParty || (PChar->PParty->m_PAlliance != nullptr && POther->PParty->m_PAlliance == PChar->PParty->m_PAlliance)))
        {
            continue;
        }

        const bool claimed  = PMob->m_OwnerID.isSet() && PMob->m_OwnerID.UniqueNo == POther->id;
        const bool fighting = POther->PAI != nullptr &&
                              ((POther->PAI->IsEngaged() && POther->GetBattleTarget() == PMob) ||
                               (PMob->PAI != nullptr && PMob->PAI->IsEngaged() && PMob->GetBattleTarget() == POther));
        if (claimed || fighting)
        {
            return true;
        }
        if (distance(PMob->loc.p, POther->loc.p) < leeway)
        {
            return true;
        }
    }
    return false;
}

// The next login lands here; LoadChar reads the position back from the database.
void placeAt(const uint32 charId, const Place& place)
{
    // (0,0,0) is no real spot: a mob or pool row without a position. Keep wherever the character already is.
    // chars.pos_y is float(7,3). A navmesh height can be finite and still out of that column.
    if (!charsPosOk(place.pos))
    {
        std::string name = std::to_string(charId);
        if (const auto rset = ([&]
            {
                bots::BotDbTimer t;
                return db::preparedStmt("SELECT charname FROM chars WHERE charid = ? LIMIT 1", charId);
            }());
            rset && rset->next() && !rset->isNull("charname"))
        {
            name = rset->get<std::string>("charname");
        }
        noteSavePosition(name, charId, place.pos, static_cast<uint16>(place.zone), "placeAt");
        return;
    }
    if (place.pos.x == 0.0f && place.pos.z == 0.0f)
    {
        ShowWarningFmt("bots: char {} not placed in zone {} at {:.1f},{:.1f},{:.1f} (no real spot)", charId, static_cast<uint16>(place.zone), place.pos.x,
                       place.pos.y, place.pos.z);
        return;
    }
    // KAZHAM_RIDE: a bot that feature gave the pass logs in where it was, not over the sea.
    if (seaPlaceStopped(charId, place.zone))
    {
        return;
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("UPDATE chars SET pos_zone = ?, pos_prevzone = ?, pos_x = ?, pos_y = ?, pos_z = ?, pos_rot = ?, moghouse = 0, boundary = 0 "
                         "WHERE charid = ?",
                         place.zone, place.zone, place.pos.x, place.pos.y, place.pos.z, place.pos.rotation, charId);
    }
}

// Every bot_pool home was seeded at (0,0,0). A random NPC in town, else a random mob spawn, then a navmesh point near it.
// HOMEPOINT_FIX. The floor beside a saved spot that is cut off from every home point of its city. Empty: the spot is fine, or
// there is nowhere near enough to put the bot. Raw searches: the path builder would add the far side of the gap itself.
auto floorBesideCutOff(CZone* PZone, const position_t& saved, const float clearance, const std::string_view name) -> std::optional<position_t>
{
    if (PZone == nullptr || PZone->navMesh() == nullptr || (static_cast<uint16>(PZone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) == 0)
    {
        return std::nullopt;
    }
    std::vector<position_t> crystals;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc->status == xi::Status::Normal && PNpc->getName().starts_with("HomePoint#") && (PNpc->loc.p.x != 0.0f || PNpc->loc.p.z != 0.0f))
            {
                crystals.push_back(PNpc->loc.p);
            }
        });
    std::ranges::sort(crystals, {}, [&](const position_t& at) { return distance(at, saved); });
    auto&                     mesh = *PZone->navMesh();
    pathbudget::Charge        charge;
    std::vector<position_t>   ends;
    std::vector<LoginSpot>    spots;
    bool                      pit = false;
    for (const auto& crystal : crystals)
    {
        if (const auto out = mesh.findPath(saved, crystal, clearance, AvoidLinks::No); out && !out->points.empty() && !out->isPartial)
        {
            return std::nullopt;
        }
        const auto in = mesh.findPath(crystal, saved, clearance, AvoidLinks::No);
        if (!in || in->points.empty() || !charsPosOk(in->points.back().position))
        {
            continue;
        }
        const auto end = in->points.back().position;
        LoginSpot  spot{ .gap = distance(end, saved) };
        if (!loginSpotMoves(false, spot.gap))
        {
            continue;
        }
        const auto back = mesh.findPath(end, crystal, clearance, AvoidLinks::No);
        spot.back       = back && !back->points.empty() && !back->isPartial;
        pit             = pit || !spot.back;
        ends.push_back(end);
        spots.push_back(spot);
    }
    const int pick = loginSpotPick(spots);
    if (pick < 0)
    {
        if (pit)
        {
            ShowInfoFmt("bots: {} stays on the cut-off spot {:.1f},{:.1f},{:.1f} in {}: no floor beside it leads back to a home point", name, saved.x,
                        saved.y, saved.z, prettyName(PZone->getName()));
        }
        return std::nullopt;
    }
    auto floor     = ends[static_cast<std::size_t>(pick)];
    floor.rotation = saved.rotation;
    return floor;
}

auto homeSpot(const xi::ZoneId zone) -> std::optional<position_t>
{
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return std::nullopt;
    }
    std::vector<position_t> anchors;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc->status == xi::Status::Normal && (PNpc->loc.p.x != 0.0f || PNpc->loc.p.z != 0.0f))
            {
                anchors.push_back(PNpc->loc.p);
            }
        });
    if (anchors.empty())
    {
        snapshotMobs(PZone,
            [&](CMobEntity* PMob)
            {
                if (hasSpawnPoint(PMob))
                {
                    anchors.push_back(PMob->m_SpawnPoint);
                }
            });
    }
    if (anchors.empty())
    {
        return std::nullopt;
    }
    const auto spot = spotNear(zone, anchors[xirand::GetRandomNumber(anchors.size())], 3.0f, 12.0f, true).point;
    if (spot.x == 0.0f && spot.z == 0.0f)
    {
        return std::nullopt;
    }
    return spot;
}

void placeAtHome(const uint32 charId)
{
    // bot_pool.pos_y is a plain float. Copying it straight into chars fails when it is NaN or past float(7,3).
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT c.charname, b.zone, b.pos_x, b.pos_y, b.pos_z, b.pos_rot FROM bot_pool b "
                                "JOIN chars c ON c.charid = b.charid WHERE b.charid = ? AND (b.pos_x <> 0 OR b.pos_z <> 0) LIMIT 1",
                                charId);
    }());
    if (!rset || !rset->next())
    {
        return;
    }
    position_t pos{};
    pos.x        = rset->get<float>("pos_x");
    pos.y        = rset->get<float>("pos_y");
    pos.z        = rset->get<float>("pos_z");
    pos.rotation = rset->get<uint8>("pos_rot");
    const auto zone = rset->get<uint16>("zone");
    if (!charsPosOk(pos))
    {
        const auto name = rset->isNull("charname") ? std::to_string(charId) : rset->get<std::string>("charname");
        noteSavePosition(name, charId, pos, zone, "placeAtHome");
        return;
    }
    // KAZHAM_RIDE: a bot that feature gave the pass logs in where it was, not over the sea.
    if (seaPlaceStopped(charId, static_cast<xi::ZoneId>(zone)))
    {
        return;
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("UPDATE chars SET pos_zone = ?, pos_prevzone = ?, pos_x = ?, pos_y = ?, pos_z = ?, pos_rot = ?, moghouse = 0, boundary = 0 "
                         "WHERE charid = ?",
                         zone, zone, pos.x, pos.y, pos.z, pos.rotation, charId);
    }
}

// Zones with real players in them, each with the highest of their levels.
auto playerZones(const std::set<uint32>& botIds) -> std::map<xi::ZoneId, PlayerZone>
{
    std::map<xi::ZoneId, PlayerZone> zones;

    for (auto& [zoneId, PZone] : g_PZoneList)
    {
        if (PZone == nullptr || (static_cast<uint16>(PZone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::Instanced)) != 0)
        {
            continue;
        }

        PZone->ForEachChar(
            [&](CCharEntity* PChar)
            {
                if (botIds.contains(PChar->id) || PChar->inMogHouse() || PChar->status != xi::Status::Normal)
                {
                    return;
                }

                auto& entry = zones[zoneId];
                if (PChar->GetMLevel() >= entry.level)
                {
                    entry.level = PChar->GetMLevel();
                    entry.pos   = PChar->loc.p;
                }
            });
    }

    return zones;
}

// Zones with any real player in them, Mog Houses included; bots elsewhere go idle.
// Read from the per-tick real-player list instead of a second walk of every zone's characters.
// The list holds every character for which !isPoolChar, per zone, from the same ForEachZone/ForEachChar walk.
// isPoolChar's set and the module's poolIds_ are filled together in one loop (bot_module.cpp) and
// never erased, so the old "!botIds.contains(id)" test picked the same characters.
// Invalidation: rebuilt fresh here (clearRealPlayers), so a list built early by zone AI between ticks
// is never read. The per-tick caller runs this right after setLootBots cleared it, so later
// realPlayerIds calls in the same tick reuse this walk instead of making their own.
auto occupiedZones() -> std::set<xi::ZoneId>
{
    clearRealPlayers();
    ensureRealPlayers();
    std::set<xi::ZoneId> zones;
    for (const auto& [zoneId, ids] : realByZone)
    {
        if (!ids.empty())
        {
            zones.insert(static_cast<xi::ZoneId>(zoneId));
        }
    }
    return zones;
}

namespace
{

std::array<std::string, 5> cohortDeeds{};

auto zoneLabel(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("zone {}", static_cast<uint16>(zone));
}

// Prefer the meeting zone. Any other zone of that city this process runs is the fallback.
auto placeIn(const uint16 id) -> std::optional<Place>
{
    const auto zone = static_cast<xi::ZoneId>(id);
    if (splitMode() && !zoneLocal(zone))
    {
        return std::nullopt;
    }
    if (zoneutils::GetZone(zone) == nullptr)
    {
        return std::nullopt;
    }
    if (const auto spot = homeSpot(zone))
    {
        return Place{ zone, *spot };
    }
    return std::nullopt;
}

} // namespace

auto cohortLoginPlace(const uint8 cohort) -> std::optional<Place>
{
    const auto* city = cohortCity(cohort);
    if (city == nullptr || !cohortOn(cohort))
    {
        return std::nullopt;
    }
    if (const auto place = placeIn(city->gather))
    {
        return place;
    }
    for (uint8 i = 0; i < city->count; ++i)
    {
        if (city->zones[i] == city->gather)
        {
            continue;
        }
        if (const auto place = placeIn(city->zones[i]))
        {
            return place;
        }
    }
    return std::nullopt;
}

// True when this idle bot should be standing in the meeting zone (or another zone of the city, if that zone is not here).
auto cohortGathered(const uint8 cohort, const xi::ZoneId zone) -> bool
{
    const auto* city = cohortCity(cohort);
    if (city == nullptr)
    {
        return false;
    }
    const auto gather = static_cast<xi::ZoneId>(city->gather);
    if (!splitMode() || zoneLocal(gather))
    {
        return zone == gather;
    }
    return inCohortCity(cohort, zone);
}

// A solo cohort member outside the meeting zone, before an errand has started. The home walk
// brings them to the zone where a party can start. A trip already under way keeps walking:
// pulling it home and letting the errand walk out again never finishes.
auto cohortMeetFirst(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty != nullptr || PChar->loc.zone == nullptr || bot.withPlayer || bot.citizen)
    {
        return false;
    }
    if (cohortErrand(bot))
    {
        return false;
    }
    const auto side = botCohort(bot);
    if (side == 0 || !cohortOn(side))
    {
        return false;
    }
    return !cohortGathered(side, PChar->getZone());
}

void noteCohortReturn(const Bot& bot, CCharEntity* PChar)
{
    const auto cohort = botCohort(bot);
    if (cohort == 0 || cohort >= cohortDeeds.size() || PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar ||
        PChar->PParty->members.size() < 2 || !inCohortCity(cohort, PChar->getZone()))
    {
        return;
    }
    const auto prev = PChar->loc.prevzone;
    if (prev == xi::ZoneId{} || prev == PChar->getZone() || inCohortCity(cohort, prev))
    {
        return;
    }
    cohortDeeds[cohort] = fmt::format("Their party just came back from {}.", zoneLabel(prev));
}

auto cityGroupLine(const xi::ZoneId zone) -> std::string
{
    for (const auto& row : cohortRows())
    {
        if (!row.on || !inCohortCity(row.id, zone))
        {
            continue;
        }
        const auto shell = row.shell.empty() ? row.title : row.shell;
        auto       line  = fmt::format("{} (linkshell {}) is this city's adventuring group.", row.title, shell);
        if (row.id < cohortDeeds.size() && !cohortDeeds[row.id].empty())
        {
            line += " ";
            line += cohortDeeds[row.id];
        }
        return line;
    }
    return {};
}

// Hourly, and only while CROWD is on. The first line is an hour after the switch is first seen.
void noteCrowdCensus(const timer::time_point now)
{
    if (!crowdOn())
    {
        return;
    }
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = now + std::chrono::hours(1);
        return;
    }
    if (now < next)
    {
        return;
    }
    next = now + std::chrono::hours(1);

    static constexpr std::array<const char*, 3> names{ "San d'Oria", "Bastok", "Windurst" };
    const auto count = [](const xi::ZoneId zone) -> int
    {
        auto* PZone = zoneutils::GetZone(zone);
        if (PZone == nullptr)
        {
            return 0;
        }
        int n = 0;
        PZone->ForEachChar(
            [&](CCharEntity* PChar)
            {
                if (PChar != nullptr && isPoolChar(PChar->id) && !PChar->inMogHouse())
                {
                    ++n;
                }
            });
        return n;
    };
    for (uint8 nation = 0; nation < kStartingAreas.size() && nation < names.size(); ++nation)
    {
        const auto z0 = kStartingAreas[nation][0];
        const auto z1 = kStartingAreas[nation][1];
        const int  n0 = count(z0);
        const int  n1 = count(z1);
        ShowInfoFmt("bots: crowd {}: {} in starter zones ({} {}, {} {})", names[nation], n0 + n1, zoneLabel(z0), n0, zoneLabel(z1), n1);
    }
}

namespace
{

// One target spawn used while a row is clustered. spread is how far a roam region reaches past its middle.
struct SpawnSample
{
    float x{};
    float y{};
    float z{};
    float spread{};
};

// Claims are CampClaims, on spotStore().claims. This file only resolves the owner and whether
// the spot currently answers campSpotById.
struct SpotStore
{
    std::vector<camps::Spot>                    spots;
    std::unordered_map<uint16, std::vector<std::size_t>> byRow;
    std::unordered_map<uint32, std::size_t>     byId;
    std::unordered_set<uint16>                  snapped;
    CampClaims                                  claims;
};

auto spotStore() -> SpotStore&
{
    static SpotStore store;
    return store;
}

constexpr float kGroupReach = 55.0f; // spawns this close in the horizontal plane are one cluster
constexpr float kFloorGap   = 12.0f; // a taller step than this is another floor, not the same camp
constexpr float kSpotMin    = 25.0f;
constexpr float kSpotMax    = 80.0f;
constexpr float kLineClear  = 30.0f; // a cluster this close to a zone line loses to one that is not
constexpr float kSnapReach  = 30.0f; // a navmesh point farther than this is not the cluster

auto campZoneLabel(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        const auto pretty = prettyName(PZone->getName());
        if (!pretty.empty())
        {
            return pretty;
        }
    }
    auto name = std::string(xi::data::EnumTraits<xi::ZoneId>::toName(zone));
    if (name.empty())
    {
        return fmt::format("zone {}", static_cast<uint16>(zone));
    }
    for (char& c : name)
    {
        if (c == '_')
        {
            c = ' ';
        }
    }
    return name;
}

auto realSpawn(const position_t& pos) -> bool
{
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
    {
        return false;
    }
    // (0,0,0) and the yaml placeholder (1,1,1) are not a place a mob stands.
    return std::fabs(pos.x) >= 2.0f || std::fabs(pos.z) >= 2.0f;
}

auto nameFits(const std::string_view name, std::string_view targets) -> bool
{
    if (name.empty())
    {
        return false;
    }
    while (!targets.empty())
    {
        const auto cut   = targets.find(',');
        const auto token = targets.substr(0, cut);
        if (name == token)
        {
            return true;
        }
        if (cut == std::string_view::npos)
        {
            break;
        }
        targets.remove_prefix(cut + 1);
    }
    return false;
}

auto xzAway(const float x0, const float z0, const float x1, const float z1) -> float
{
    const float dx = x0 - x1;
    const float dz = z0 - z1;
    return std::sqrt(dx * dx + dz * dz);
}

auto lineDistance(const float x, const float z, const std::vector<position_t>& lines) -> float
{
    float best = 1000.0f;
    for (const auto& line : lines)
    {
        best = std::min(best, xzAway(x, z, line.x, line.z));
    }
    return best;
}

// Pull a built center onto the navmesh once the zone is actually loaded. An unloaded zone is left for the next lookup.
void snapZone(SpotStore& store, const uint16 zone)
{
    if (store.snapped.contains(zone))
    {
        return;
    }
    auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(zone));
    if (PZone == nullptr || PZone->navMesh() == nullptr)
    {
        return;
    }
    store.snapped.insert(zone);
    auto* mesh = PZone->navMesh();
    for (auto& spot : store.spots)
    {
        if (spot.zone != zone)
        {
            continue;
        }
        if (mesh->validPosition(spot.center))
        {
            continue;
        }
        if (const auto near = mesh->findClosestValidPoint(spot.center))
        {
            if (distance(*near, spot.center) <= kSnapReach && charsPosOk(*near))
            {
                spot.center.x = near->x;
                spot.center.y = near->y;
                spot.center.z = near->z;
            }
        }
    }
}

} // namespace

auto campClaims() -> CampClaims&
{
    return spotStore().claims;
}

auto builtCampSpotIds() -> std::vector<std::pair<uint32, uint16>>
{
    const auto& spots = spotStore().spots;
    std::vector<std::pair<uint32, uint16>> out;
    out.reserve(spots.size());
    for (const auto& spot : spots)
    {
        out.emplace_back(spot.id, spot.zone);
    }
    return out;
}

namespace
{

// Both directions. The end-of-tick sweep calls this. A claim does not: on to off waits,
// so a think() in between does not see a mark as free while a stay still names it.
void noteCampFeature()
{
    if (campClaims().feature() == campSpotsOn())
    {
        return;
    }
    syncCampClaims();
}

// campSpotById already applied CAMP_SPOTS, the off list, and removal. A spot it returns can be claimed.
// A stale removed or off flag is cleared when that answer says the spot is live. An off built spot
// stays flagged while CAMP_SPOTS is off, because the off list is ignored and the flag is still true.
auto admitClaim(const uint32 spotId) -> bool
{
    // Off to on, this tick: the decision is Now. syncCampClaims reloads marks and the off
    // list, then flips the flag, so a claim sees the reloaded rows. Flipping first would
    // reconcile against stale off and removed flags and drop a claim the reload would keep.
    // On to off is Defer. The sweep at the end of the tick drops those claims after the
    // dead-mark walks have been mended.
    if (claimFeatureSync(campClaims(), campSpotsOn()) == FeatureSync::Now)
    {
        syncCampClaims();
    }
    const auto spot = campSpotById(spotId);
    if (!spot)
    {
        return false;
    }
    auto& claims = campClaims();
    claims.upsert(spot->id, spot->zone, campSpotIsGm(spot->id));
    if (!claims.resolvable(spotId))
    {
        claims.setRemovedFlag(spotId, false);
        if (claims.feature() || campSpotIsGm(spotId))
        {
            claims.setOffFlag(spotId, false);
        }
    }
    return claims.resolvable(spotId);
}

} // namespace

void buildCampSpots()
{
    const auto started = std::chrono::steady_clock::now();
    auto&      store   = spotStore();
    store.spots.clear();
    store.byRow.clear();
    store.byId.clear();
    store.snapped.clear();

    // CAMP_TABLE_WIKI at startup: the wiki rows get built spots too (kAllCamps past kCamps). Off: kCamps only, as before.
    // Turned on later, a wiki row has no built spots and its pick uses the live cluster.
    const bool wikiOn    = campTableWikiOn();
    const bool anchorsOn = wikiOn && campAnchorsOn();
    std::map<uint16, std::vector<uint16>> rowsByZone;
    for (uint16 index = 0; index < camps::kAllCamps.size(); ++index)
    {
        if (camps::wikiIndex(index) && !wikiOn)
        {
            continue;
        }
        // QUFIM_BAND_CAMPS / DELKFUTT_BAND_CAMPS / DELKFUTT_TOUGH_26: no spots for a hidden row. Turned on later, the row needs a restart.
        if (!bandcamps::rowOn(camps::kAllCamps[index], qufimBandCampsOn(), delkfuttBandCampsOn(), delkfuttTough26On()))
        {
            continue;
        }
        rowsByZone[camps::kAllCamps[index].zone].push_back(index);
    }

    for (const auto& [zoneId, rows] : rowsByZone)
    {
        const auto zone = static_cast<xi::ZoneId>(zoneId);
        const auto mobs = xi::data::loadZoneFile<xi::data::datasets::zones::mobs::Dataset>(zone);
        const auto regions = xi::data::loadZoneFile<xi::data::datasets::zones::regions::Dataset>(zone);
        const auto settings = xi::data::loadZoneFile<xi::data::datasets::zones::settings::Dataset>(zone);

        std::unordered_map<std::string, std::pair<position_t, float>> regionAt;
        if (regions)
        {
            for (const auto& region : *regions)
            {
                if (region.Outer.empty())
                {
                    continue;
                }
                float x = 0.0f;
                float y = 0.0f;
                float z = 0.0f;
                for (const auto& corner : region.Outer)
                {
                    x += corner[0];
                    y += corner[1];
                    z += corner[2];
                }
                const auto n = static_cast<float>(region.Outer.size());
                position_t mid{};
                mid.x = x / n;
                mid.y = y / n;
                mid.z = z / n;
                float spread = 0.0f;
                for (const auto& corner : region.Outer)
                {
                    const float dx = corner[0] - mid.x;
                    const float dy = corner[1] - mid.y;
                    const float dz = corner[2] - mid.z;
                    spread = std::max(spread, std::sqrt(dx * dx + dy * dy + dz * dz));
                }
                regionAt.emplace(region.Name, std::pair<position_t, float>{ mid, spread });
            }
        }

        std::vector<position_t> lines;
        if (settings)
        {
            lines.reserve(settings->ZoneLines.size());
            for (const auto& line : settings->ZoneLines)
            {
                if (realSpawn(line.Origin))
                {
                    lines.push_back(line.Origin);
                }
            }
        }

        int made = 0;
        for (const auto rowIndex : rows)
        {
            const auto&          row = camps::kAllCamps[rowIndex];
            std::vector<SpawnSample> samples;
            if (mobs)
            {
                samples.reserve(64);
                for (const auto& spawn : mobs->Spawns)
                {
                    if (!spawn.Placed || spawn.TemplateName.empty())
                    {
                        continue;
                    }
                    if (!nameFits(spawn.TemplateName, row.targets) && !nameFits(spawn.Script, row.targets))
                    {
                        continue;
                    }
                    if (!spawn.Regions.empty())
                    {
                        float x      = 0.0f;
                        float y      = 0.0f;
                        float z      = 0.0f;
                        float spread = 0.0f;
                        int   n      = 0;
                        for (const auto& name : spawn.Regions)
                        {
                            const auto it = regionAt.find(name);
                            if (it == regionAt.end())
                            {
                                continue;
                            }
                            x += it->second.first.x;
                            y += it->second.first.y;
                            z += it->second.first.z;
                            spread = std::max(spread, it->second.second);
                            ++n;
                        }
                        if (n > 0)
                        {
                            const auto count = static_cast<float>(n);
                            samples.push_back(SpawnSample{ x / count, y / count, z / count, spread });
                            continue;
                        }
                    }
                    if (!spawn.Route.empty())
                    {
                        float x = 0.0f;
                        float y = 0.0f;
                        float z = 0.0f;
                        for (const auto& point : spawn.Route)
                        {
                            x += point.x;
                            y += point.y;
                            z += point.z;
                        }
                        const auto count = static_cast<float>(spawn.Route.size());
                        const float cx   = x / count;
                        const float cy   = y / count;
                        const float cz   = z / count;
                        float       spread = 0.0f;
                        for (const auto& point : spawn.Route)
                        {
                            const float dx = point.x - cx;
                            const float dy = point.y - cy;
                            const float dz = point.z - cz;
                            spread = std::max(spread, std::sqrt(dx * dx + dy * dy + dz * dz));
                        }
                        samples.push_back(SpawnSample{ cx, cy, cz, spread });
                        continue;
                    }
                    if (realSpawn(spawn.Position))
                    {
                        samples.push_back(SpawnSample{ spawn.Position.x, spawn.Position.y, spawn.Position.z, 0.0f });
                    }
                }
            }

            if (const auto band = bandcamps::groupOf(row); band != bandcamps::Group::None)
            {
                std::erase_if(samples, [&](const SpawnSample& one) { return !bandcamps::spawnOk(band, one.x, one.y, one.z); });
            }

            std::vector<char> used(samples.size(), 0);
            uint8             spotIndex = 0;
            while (spotIndex < 4)
            {
                int   bestAt    = -1;
                int   bestCount = 0;
                float bestRange = 0.0f;
                float bestLine  = 0.0f;
                float bestX     = 0.0f;
                float bestZ     = 0.0f;
                bool  bestNear  = false;
                for (std::size_t i = 0; i < samples.size(); ++i)
                {
                    if (used[i] != 0)
                    {
                        continue;
                    }
                    int   count = 0;
                    float minY  = samples[i].y;
                    float maxY  = samples[i].y;
                    for (std::size_t j = 0; j < samples.size(); ++j)
                    {
                        if (used[j] != 0)
                        {
                            continue;
                        }
                        if (std::fabs(samples[j].y - samples[i].y) > kFloorGap)
                        {
                            continue;
                        }
                        if (xzAway(samples[j].x, samples[j].z, samples[i].x, samples[i].z) > kGroupReach)
                        {
                            continue;
                        }
                        ++count;
                        minY = std::min(minY, samples[j].y);
                        maxY = std::max(maxY, samples[j].y);
                    }
                    if (count <= 0)
                    {
                        continue;
                    }
                    const float range = maxY - minY;
                    const float line  = lineDistance(samples[i].x, samples[i].z, lines);
                    const bool  near  = line < kLineClear;
                    bool        better = bestAt < 0;
                    if (!better && count != bestCount)
                    {
                        better = count > bestCount;
                    }
                    else if (!better && near != bestNear)
                    {
                        better = !near;
                    }
                    else if (!better && std::fabs(range - bestRange) > 0.5f)
                    {
                        better = range < bestRange;
                    }
                    else if (!better && std::fabs(line - bestLine) > 1.0f)
                    {
                        better = line > bestLine;
                    }
                    else if (!better && samples[i].x != bestX)
                    {
                        better = samples[i].x < bestX;
                    }
                    else if (!better)
                    {
                        better = samples[i].z < bestZ;
                    }
                    if (better)
                    {
                        bestAt    = static_cast<int>(i);
                        bestCount = count;
                        bestRange = range;
                        bestLine  = line;
                        bestNear  = near;
                        bestX     = samples[i].x;
                        bestZ     = samples[i].z;
                    }
                }
                if (bestAt < 0)
                {
                    break;
                }

                const auto& seed = samples[static_cast<std::size_t>(bestAt)];
                float       sx   = 0.0f;
                float       sy   = 0.0f;
                float       sz   = 0.0f;
                int         n    = 0;
                for (std::size_t j = 0; j < samples.size(); ++j)
                {
                    if (used[j] != 0 || std::fabs(samples[j].y - seed.y) > kFloorGap)
                    {
                        continue;
                    }
                    if (xzAway(samples[j].x, samples[j].z, seed.x, seed.z) > kGroupReach)
                    {
                        continue;
                    }
                    sx += samples[j].x;
                    sy += samples[j].y;
                    sz += samples[j].z;
                    ++n;
                }
                if (n <= 0)
                {
                    used[static_cast<std::size_t>(bestAt)] = 1;
                    continue;
                }
                const float cx = sx / static_cast<float>(n);
                const float cy = sy / static_cast<float>(n);
                const float cz = sz / static_cast<float>(n);
                float       radius = kSpotMin;
                int         inside = 0;
                for (std::size_t j = 0; j < samples.size(); ++j)
                {
                    if (used[j] != 0 || std::fabs(samples[j].y - seed.y) > kFloorGap)
                    {
                        continue;
                    }
                    if (xzAway(samples[j].x, samples[j].z, seed.x, seed.z) > kGroupReach)
                    {
                        continue;
                    }
                    const float dx   = samples[j].x - cx;
                    const float dy   = samples[j].y - cy;
                    const float dz   = samples[j].z - cz;
                    const float need = std::sqrt(dx * dx + dy * dy + dz * dz) + samples[j].spread;
                    // A roam region wider than 80 still counts. The stand covers its middle, out to the cap.
                    radius = std::max(radius, std::min(need, kSpotMax));
                    used[j] = 1;
                    ++inside;
                }
                if (inside <= 0)
                {
                    used[static_cast<std::size_t>(bestAt)] = 1;
                    continue;
                }
                radius = std::clamp(radius, kSpotMin, kSpotMax);

                camps::Spot spot;
                spot.id       = camps::spotId(zoneId, rowIndex, spotIndex);
                spot.zone     = zoneId;
                spot.row      = rowIndex;
                spot.index    = spotIndex;
                spot.center.x = cx;
                spot.center.y = cy;
                spot.center.z = cz;
                spot.radius   = radius;
                spot.targets  = static_cast<uint16>(std::min(inside, 65535));
                store.byId.emplace(spot.id, store.spots.size());
                store.byRow[rowIndex].push_back(store.spots.size());
                store.spots.push_back(spot);
                ++made;
                ++spotIndex;
            }

            // CAMP_ANCHORS at startup: a wiki row with a Campsitarus anchor gets one spot per party the post supports
            // (at most 2). Slot 8 stands on the anchor; slot 9 on the post's second cluster (CAMPSPOTS2: at least 40
            // yalms away; a row with no second cluster gets one slot). Each boxes the row's spawns nearest it. The built
            // spots above are unchanged. Off: none. Snapped to the mesh like every built spot (snapZone).
            if (anchorsOn && camps::wikiIndex(rowIndex))
            {
                if (const auto anchor = camps::anchorFor(rowIndex - camps::kCamps.size()))
                {
                    auto* PAnchorZone = zoneutils::GetZone(zone);
                    auto* mesh        = PAnchorZone != nullptr ? PAnchorZone->navMesh() : nullptr;
                    std::vector<camps::SpawnAt> near;
                    near.reserve(samples.size());
                    for (const auto& sample : samples)
                    {
                        near.push_back(camps::SpawnAt{ sample.x, sample.y, sample.z, sample.spread });
                    }
                    for (uint8 slot = 0; slot < camps::anchorSlots(*anchor); ++slot)
                    {
                        const auto point = camps::anchorPoint(*anchor, slot);
                        // Fix round 1a: a point off the mesh with no mesh point within kSnapReach is skipped (slot 8
                        // skipped: the row has no anchor). A zone with no mesh here (not loaded on this process) keeps
                        // it; snapZone and the walk-failure ban cover it there.
                        position_t at{};
                        at.x = point.x;
                        at.y = point.y;
                        at.z = point.z;
                        if (mesh != nullptr && !mesh->validPosition(at))
                        {
                            const auto snap = mesh->findClosestValidPoint(at);
                            if (!snap || distance(*snap, at) > kSnapReach || !charsPosOk(*snap))
                            {
                                ShowInfoFmt("bots: camp anchor row {} slot {} zone {} skipped (off mesh)", rowIndex - camps::kCamps.size(),
                                            static_cast<int>(camps::kAnchorSpotBase + slot), campZoneLabel(zone));
                                if (slot == 0)
                                {
                                    break;
                                }
                                continue;
                            }
                        }
                        const auto  reach = camps::anchorReach(point, near, kFloorGap, kSpotMin, kSpotMax);
                        camps::Spot spot;
                        spot.index    = static_cast<uint8>(camps::kAnchorSpotBase + slot);
                        spot.id       = camps::spotId(zoneId, rowIndex, spot.index);
                        spot.zone     = zoneId;
                        spot.row      = rowIndex;
                        spot.center   = at;
                        spot.radius   = reach.radius;
                        spot.targets  = static_cast<uint16>(std::min(reach.inside, 65535));
                        store.byId.emplace(spot.id, store.spots.size());
                        store.byRow[rowIndex].push_back(store.spots.size());
                        store.spots.push_back(spot);
                        ++made;
                    }
                }
            }
        }
        ShowInfoFmt("bots: camp spots {}: {} spots", campZoneLabel(zone), made);
    }

    for (const auto& spot : store.spots)
    {
        store.claims.upsert(spot.id, spot.zone, false);
    }

    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    ShowInfoFmt("bots: camp spots ready in {:.3f}s", elapsed);
}

auto campSpotsForRow(const uint16 row) -> std::vector<camps::Spot>
{
    auto& store = spotStore();
    std::vector<camps::Spot> out;
    const auto it = store.byRow.find(row);
    if (it != store.byRow.end() && !it->second.empty())
    {
        snapZone(store, store.spots[it->second.front()].zone);
        out.reserve(it->second.size());
        for (const auto index : it->second)
        {
            if (index >= store.spots.size())
            {
                continue;
            }
            // Off is a GM override. With the switch off, the built list is the one startup built.
            if (builtSpotOff(store.spots[index].id))
            {
                continue;
            }
            // CAMP_ANCHORS turned off at runtime: no new pick takes an anchor spot. A stay already on one keeps it
            // (campSpotById still answers) until it moves or leaves.
            if (campAnchorSpot(store.spots[index]) && !campAnchorsOn())
            {
                continue;
            }
            out.push_back(store.spots[index]);
        }
    }
    if (campSpotsOn() && row < camps::kAllCamps.size())
    {
        const auto& band = camps::kAllCamps[row];
        auto marks = campMarkSpots(band.zone, row, band.lo, band.hi);
        // Marks take the spot ahead of a built one at this band. The picker still prefers them
        // when a built spot is closer: distance alone would not.
        marks.insert(marks.end(), out.begin(), out.end());
        return marks;
    }
    return out;
}

auto campAnchorSpot(const camps::Spot& spot) -> bool
{
    return !campSpotIsGm(spot.id) && camps::anchorSpotIndex(spot.index);
}

auto campSpotById(const uint32 id) -> std::optional<camps::Spot>
{
    if (campSpotIsGm(id))
    {
        return campMarkByRuntime(id);
    }
    auto& store = spotStore();
    const auto it = store.byId.find(id);
    if (it == store.byId.end() || it->second >= store.spots.size())
    {
        return std::nullopt;
    }
    // A switched-off built spot does not answer. CAMP_SPOTS off ignores the off list,
    // so those spots answer again and the built camps stay as they were at startup.
    if (builtSpotOff(store.spots[it->second].id))
    {
        return std::nullopt;
    }
    snapZone(store, store.spots[it->second].zone);
    return store.spots[it->second];
}

void releaseUnresolvedCampClaims()
{
    // The switch is read once a tick. A change pushes the mark and off lists through, which
    // drops claims that no longer resolve. The reconcile below is the same pass when it did not.
    noteCampFeature();
    campClaims().reconcile();
}

auto campBuiltSpots() -> std::vector<camps::Spot>
{
    auto& store = spotStore();
    std::unordered_set<uint16> zones;
    for (const auto& spot : store.spots)
    {
        zones.insert(spot.zone);
    }
    for (const auto zone : zones)
    {
        snapZone(store, zone);
    }
    return store.spots;
}

auto campSpotCrowd(const uint32 spotId) -> int
{
    if (spotId == 0)
    {
        return 0;
    }
    // Pending and confirmed claims both count, one per owner. A lookup does not release anyone.
    return campClaims().crowd(spotId);
}

void rememberCampSpot(camps::Spot spot)
{
    auto& store = spotStore();
    const auto it = store.byId.find(spot.id);
    if (it != store.byId.end() && it->second < store.spots.size())
    {
        store.claims.upsert(spot.id, spot.zone, false);
        store.spots[it->second] = std::move(spot);
        return;
    }
    store.claims.upsert(spot.id, spot.zone, false);
    store.byId.emplace(spot.id, store.spots.size());
    store.byRow[spot.row].push_back(store.spots.size());
    store.snapped.erase(spot.zone);
    store.spots.push_back(std::move(spot));
}

void releaseClaimsOnSpot(const uint32 spotId)
{
    if (spotId == 0)
    {
        return;
    }
    // A pending next on that id is cleared and the spot underfoot stays. The stood spot going
    // drops the whole claim, including a walk that had not arrived. The spot record is unchanged:
    // remove and off set that themselves.
    campClaims().releaseClaims(spotId);
}

auto soloBlockedByParty(const uint32 charId) -> bool
{
    if (charId == 0)
    {
        return false;
    }
    const auto key = campKeyForParty(ownerPartyId(charId));
    return key != 0 && campClaims().holds(CampClaims::Owner::party(key));
}

auto partySpotOpen(const uint32 charId, const uint32 spotId, const uint32 campKey) -> bool
{
    if (charId == 0 || spotId == 0 || !admitClaim(spotId))
    {
        return false;
    }
    // The caller's key. A second lookup can name a different party during a swap, and a
    // check against that other key would release the wrong owner and leave this claim up.
    const auto key = partyClaimOwner(campKey, 0);
    if (key == 0)
    {
        return false;
    }
    // The leader's own solo claim on this same spot would share it with the party.
    // Drop that one claim so the spot stays one party or solos. A solo claim elsewhere stays.
    // Other occupants still refuse the party claim, and then the solo claim stays.
    auto&       claims   = campClaims();
    const auto  self     = CampClaims::Owner::solo(charId);
    const auto  owner    = CampClaims::Owner::party(key);
    const bool  soloHere = claims.standing(self) == spotId || claims.next(self) == spotId;
    if (!claims.free(spotId, owner, soloHere ? charId : 0))
    {
        return false;
    }
    if (soloHere)
    {
        claims.wipe(self);
    }
    return true;
}

auto claimCampSpot(const uint32 charId, const uint32 spotId, const bool party, const bool pending, const uint32 campKey) -> bool
{
    if (charId == 0 || spotId == 0 || !admitClaim(spotId))
    {
        return false;
    }
    auto& claims = campClaims();
    if (!party)
    {
        // A party already holding a spot keeps it. A solo claim does not take that key.
        // Every solo spot is refused, so the caller must not walk to another one.
        if (soloBlockedByParty(charId))
        {
            return false;
        }
        const auto owner = CampClaims::Owner::solo(charId);
        if (pending)
        {
            return claims.commit(owner, spotId);
        }
        return claims.arrive(owner, spotId);
    }
    if (!partySpotOpen(charId, spotId, campKey))
    {
        return false;
    }
    const auto owner = CampClaims::Owner::party(partyClaimOwner(campKey, 0));
    if (pending)
    {
        return claims.commit(owner, spotId);
    }
    return claims.arrive(owner, spotId);
}

// The party keeps the spot it is standing on and holds nextId pending while it walks there.
// No confirmed spot yet: nextId is the pending claim, the same as claimCampSpot(..., true).
auto claimNextSpot(const uint32 charId, const uint32 nextId, const uint32 campKey) -> bool
{
    if (charId == 0 || nextId == 0 || !admitClaim(nextId))
    {
        return false;
    }
    const auto key = partyClaimOwner(campKey, 0);
    if (key == 0)
    {
        return false;
    }
    // The picker ignores the leader's own solo claim. Drop that claim when this walk takes the
    // spot, and refuse when anyone else is already on it. A claim this party already holds is
    // not refused: the walk is still theirs.
    auto&       claims   = campClaims();
    const auto  owner    = CampClaims::Owner::party(key);
    const auto  self     = CampClaims::Owner::solo(charId);
    const bool  soloHere = claims.standing(self) == nextId || claims.next(self) == nextId;
    const bool  already  = claims.standing(owner) == nextId || claims.next(owner) == nextId;
    if (!already && !claims.free(nextId, owner, soloHere ? charId : 0))
    {
        return false;
    }
    if (soloHere)
    {
        claims.wipe(self);
    }
    return claims.dryMove(owner, nextId);
}

// The walk to the next spot was dropped. The pending claim goes. The spot underfoot stays.
void clearCampNext(const uint32 campKey)
{
    if (campKey == 0)
    {
        return;
    }
    campClaims().walkCut(CampClaims::Owner::party(campKey));
}

void releaseSoloSpot(const uint32 charId)
{
    campClaims().wipe(CampClaims::Owner::solo(charId));
}

void releaseCampClaim(const uint32 campKey)
{
    if (campKey == 0)
    {
        return;
    }
    campClaims().wipe(CampClaims::Owner::party(campKey));
}

void releasePartyClaim(const uint32 partyId)
{
    releaseCampClaim(campKeyForParty(partyId));
}

void releasePartySpot(const uint32 charId)
{
    if (!leadsItsParty(charId))
    {
        return;
    }
    releasePartyClaim(ownerPartyId(charId));
}

void releaseCampSpot(const uint32 charId)
{
    releaseSoloSpot(charId);
    releasePartySpot(charId);
}

void sweepCampClaims(const std::unordered_set<uint32>& campKeys, const std::unordered_set<uint32>& solos)
{
    campClaims().ownerGoneWhere([&](const CampClaims::Owner& owner)
                                {
                                    if (owner.kind == CampClaims::Owner::Kind::Party)
                                    {
                                        return !campKeys.contains(owner.id);
                                    }
                                    return !solos.contains(owner.id);
                                });
    campClaims().sweep();
}

auto campSpotFree(const uint32 spotId, const uint32 selfId, const bool party) -> bool
{
    if (spotId == 0)
    {
        return false;
    }
    // A camp key starts at 1, so a missing key excludes nobody. The leader's own solo claim
    // does not hide the spot from the party that is about to take it.
    const auto self = party ? CampClaims::Owner::party(campKeyForParty(ownerPartyId(selfId))) : CampClaims::Owner::solo(selfId);
    return campClaims().free(spotId, self, party ? selfId : 0);
}

} // namespace bots
