//
// Where bots go: level-appropriate camps, and spots near real players.
//
//   A camp is the spawn point of an ordinary monster close to the bot's level,
//   in an outdoor zone or dungeon. Read from the live zones, so it follows
//   whatever content the server has enabled.
//

#include "bots.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/utils.h"
#include "common/xirand.h"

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
#include <map>
#include <optional>
#include <unordered_map>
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
                if (PMob->m_Type == xi::MobType::Normal && PMob->m_minLevel >= floor && PMob->m_minLevel <= level + 1 && hasSpawnPoint(PMob))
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

auto findCamps(const uint8 level) -> std::vector<Place>
{
    static std::array<CachedCamps, 256> cache{};
    auto&                               row = cache[level];
    const auto                          now = timer::now();
    if (row.when != timer::time_point{} && now >= row.when && now - row.when < kCampCache)
    {
        return row.camps;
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
                         if (PMob->m_Type == xi::MobType::Normal && PMob->m_minLevel + 1 >= level && PMob->m_maxLevel <= level + 2 && hasSpawnPoint(PMob))
                         {
                             camps.push_back(Place{ zoneId, PMob->m_SpawnPoint });
                         }
                     });
    }

    row.when  = now;
    row.camps = camps;
    return row.camps;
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
    {
        bots::BotDbTimer t;
        db::preparedStmt("UPDATE chars SET pos_zone = ?, pos_prevzone = ?, pos_x = ?, pos_y = ?, pos_z = ?, pos_rot = ?, moghouse = 0, boundary = 0 "
                         "WHERE charid = ?",
                         place.zone, place.zone, place.pos.x, place.pos.y, place.pos.z, place.pos.rotation, charId);
    }
}

// Every bot_pool home was seeded at (0,0,0). A random NPC in town, else a random mob spawn, then a navmesh point near it.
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

} // namespace bots
