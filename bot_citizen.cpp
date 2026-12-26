//
// Townsfolk cut from the pool. They live in one city, walk between its NPCs, and talk in /say.
//
//   Adventuring stays in the other files and is skipped for these bots. CITIZENS 0 marks nobody,
//   and then none of this runs. CITIZEN_TRAVEL lets one visit another city the way a player walks,
//   then come home. Later this moves onto real NPC entities.
//

#include "bots.h"

#include "bot_route.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "data/enums/key_item.h"

#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/item_container.h"
#include "map/items/item.h"
#include "map/packets/c2s/0x074_group_solicit_res.h"
#include "map/party.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

namespace
{

// {name} is the NPC they are stopped at. Skipped at home, and when that stop has no name.
constexpr std::array<const char*, 40> kLines = {
    "The cathedral bells carry over the square.",
    "An Elvaan's word is not given lightly.",
    "The knights keep the watch, as ever.",
    "Prices in the market have crept up again.",
    "Fine weather for the old stone to dry.",
    "Orcs on the plains, or so the gate says.",
    "San d'Oria stands, as it always has.",
    "These cobbles have outlasted kingdoms.",
    "Glory to the kingdom, and to the king.",
    "I have no errand beyond these walls.",
    "The west gate was busy at dawn.",
    "Rain on the ramparts, and the banners heavy.",
    "Clear skies over the castle today.",
    "Keep a hand on your purse in the market.",
    "The Orcs will find us ready, if they come.",
    "Light's blessing on this city.",
    "A knight rode out while the street was quiet.",
    "The shops open early. So do I.",
    "The cathedral marks the hour, and I with it.",
    "Our walls have never fallen. I like that.",
    "The auction house wants too much for iron.",
    "A cool wind off the mountains this morning.",
    "I saw the watch change at the gate.",
    "Elvaan steel, Elvaan stone, Elvaan pride.",
    "Better a quiet street than a loud field.",
    "My place is here, among our own.",
    "The king would call this a proper morning.",
    "Fresh bread, and the smell reaches the square.",
    "Mind the wagons if you cross the plaza.",
    "A copper saved is a copper the Orcs don't take.",
    "Good morning, {name}.",
    "Fair day to your stall, {name}.",
    "You are open early, {name}.",
    "Busy day for you, {name}?",
    "Save me a fair price, {name}.",
    "The usual, when you have a moment, {name}.",
    "Still the finest shop on the street, {name}.",
    "Morning, {name}. The knights are out in numbers.",
    "How is trade, {name}?",
    "Mind the cobbles, {name}. They are slick today.",
};

// Said on a visit. {group} is that city's adventuring group, and is skipped when the city has none.
constexpr std::array<const char*, 12> kVisit = {
    "I am only visiting. Home is still home.",
    "A fine city, though the streets are not mine.",
    "I came for the market, and the market is busy.",
    "The road here was long enough.",
    "I shall go home before long.",
    "One hears stories of the adventurers here.",
    "I will not stay. My own city is waiting.",
    "The shops are worth the walk.",
    "{group} keeps the adventurers of this city.",
    "I have heard the name {group}.",
    "They say {group} sets out from here.",
    "A short visit, then home. {group} can have the wilds.",
};

constexpr float kArrive = 3.0f;
constexpr auto  kWalkCap = std::chrono::minutes(2);
constexpr auto  kSayMemory = std::chrono::minutes(1);
constexpr float kSayHear = 15.0f;
// Walks home that fail this many times end the trip, so one bad route does not hold a travel slot.
constexpr uint8 kBackGiveUp = 3;

// Machines, objects, and later-era systems. One list, matched as whole words, ignoring case.
// "Home Point" is the phrase, so a pretty name ("Home_Point" -> "Home Point") hits it.
constexpr const char* kSkipNpc[] = {
    "Synergy",
    "Furnace",
    "Ambuscade",
    "Eminence",
    "Unity",
    "Survival",
    "Guide",
    "Geomagnetic",
    "Fount",
    "Ethereal",
    "Junction",
    "Waypoint",
    "Door",
    "Gate",
    "Counter",
    "Board",
    "Tome",
    "Point",
    "Crystal",
    "Moogle",
    "Station",
    "Home Point",
    "Rift",
    "Spatial",
    "Displacement",
    "Book",
    "Statue",
    "Plaque",
    "Chest",
    "Coffer",
    "Tape",
    "???",
};

struct Routine
{
    enum class Phase : uint8
    {
        Wait,
        Walk,
        Linger,
    };

    Phase             phase{ Phase::Wait };
    bool              live{};
    bool              held{}; // Wait is a pause in a walk already chosen, not a new stop
    uint32            stopId{};
    bool              home{};
    std::string       name;
    position_t        pos{};
    timer::time_point waitUntil{};
    timer::time_point walkFrom{};
    timer::time_point lingerUntil{};
    timer::time_point emoteAt{};
    timer::time_point sitAt{};
    timer::time_point sitUntil{};
    float             lastDistance{};
    int               lastLine{ -1 };
    timer::time_point nextSay{};
    timer::time_point nextReply{};
};

struct Said
{
    timer::time_point when{};
    xi::ZoneId        zone{};
    position_t        pos{};
    int               line{};
    uint32            charId{};
};

std::map<uint32, Routine>   routines;
std::map<uint32, xi::ZoneId> citizenHomes;
std::vector<Said>         recentSays;

auto hasLetter(const std::string& name) -> bool
{
    return std::ranges::any_of(name, [](const char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; });
}

auto wantsName(const char* line) -> bool
{
    return std::string_view(line).find("{name}") != std::string_view::npos;
}

auto wantsGroup(const char* line) -> bool
{
    return std::string_view(line).find("{group}") != std::string_view::npos;
}

// {name} is for a stall keeper: one or two words. Spaces split; an apostrophe does not.
auto shortName(const std::string& name) -> bool
{
    int  words  = 0;
    bool inWord = false;
    for (const unsigned char c : name)
    {
        if (std::isspace(c) != 0)
        {
            inWord = false;
        }
        else if (!inWord)
        {
            inWord = true;
            ++words;
        }
    }
    return words == 1 || words == 2;
}

auto greetsNpc(const Routine& routine) -> bool
{
    return !routine.home && !routine.name.empty() && routine.name != "home" && shortName(routine.name) && !skippedNpc(routine.name);
}

// Same half-to-one-and-a-half spread chatter uses, so "about every N minutes" stays about that.
auto sayJitter(const uint32 minutes) -> std::chrono::seconds
{
    return std::chrono::seconds(xirand::GetRandomNumber<uint32>(minutes * 30, minutes * 90 + 1));
}

auto playerWithin(CCharEntity* PChar, const float range) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (near || POther == PChar || isPoolChar(POther->id) || POther->inMogHouse())
            {
                return;
            }
            if (distance(PChar->loc.p, POther->loc.p) <= range)
            {
                near = true;
            }
        });
    return near;
}

// A visible named NPC, the same status and name-hidden test wander uses. No distance cap: the city is the whole walk.
auto pickStop(Bot& bot, Routine& routine) -> bool
{
    auto*                   PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    std::vector<CNpcEntity*> npcs;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            const auto name = prettyName(PNpc->getName());
            if (PNpc->status != xi::Status::Normal || PNpc->IsNameHidden() || !hasLetter(name) || skippedNpc(name))
            {
                return;
            }
            if (!routine.home && PNpc->id == routine.stopId)
            {
                return;
            }
            npcs.push_back(PNpc);
        });

    // Sometimes home. Never the stop they just left, NPC or home.
    // bot.home is a spot in the home city. A visit must not walk toward those coordinates.
    const bool atHome = !citizenTravelOn() || PChar->getZone() == citizenHomeZone(bot.charId);
    if (atHome && !routine.home && (npcs.empty() || xirand::GetRandomNumber<uint32>(100) < 25))
    {
        routine.stopId = 0;
        routine.home   = true;
        routine.name   = "home";
        routine.pos    = bot.home;
        return true;
    }
    if (npcs.empty())
    {
        return false;
    }

    auto* PNpc     = npcs[xirand::GetRandomNumber<std::size_t>(npcs.size())];
    routine.stopId = PNpc->id;
    routine.home   = false;
    routine.name   = prettyName(PNpc->getName());
    routine.pos    = PNpc->loc.p;
    return true;
}

void beginLinger(Routine& routine, const timer::time_point tick, const bool away)
{
    routine.phase        = Routine::Phase::Linger;
    routine.lingerUntil  = tick + std::chrono::seconds(xirand::GetRandomNumber<uint32>(30, 121));
    routine.emoteAt      = xirand::GetRandomNumber<uint32>(100) < 50 ? tick + std::chrono::seconds(xirand::GetRandomNumber<uint32>(4, 18)) : timer::time_point{};
    routine.sitAt        = {};
    routine.sitUntil     = {};
    if ((routine.home || away) && xirand::GetRandomNumber<uint32>(100) < 40)
    {
        routine.sitAt    = tick + std::chrono::seconds(xirand::GetRandomNumber<uint32>(5, 16));
        routine.sitUntil = routine.sitAt + std::chrono::seconds(xirand::GetRandomNumber<uint32>(15, 36));
    }
}

// The cohort whose city this zone is in, when that cohort is on. A title that is off is not spoken.
// Same zone test as cityGroupLine. Other towns have no group line.
auto adventurerGroup(const xi::ZoneId zone) -> const char*
{
    for (const auto& row : cohortRows())
    {
        if (row.on && inCohortCity(row.id, zone))
        {
            return row.title;
        }
    }
    return nullptr;
}

void speak(Bot& bot, Routine& routine, CCharEntity* PChar, const timer::time_point tick)
{
    const auto minutes = settingOr<uint32>("bots.CITIZEN_SAY_MINUTES", 4);
    if (minutes == 0 || routine.nextSay == timer::time_point{} || tick < routine.nextSay || !playerWithin(PChar, 30.0f))
    {
        return;
    }

    std::erase_if(recentSays, [&](const Said& said) { return tick - said.when >= kSayMemory; });

    const bool  visiting = citizenTravelOn() && PChar->getZone() != citizenHomeZone(bot.charId);
    const char* group    = visiting ? adventurerGroup(PChar->getZone()) : nullptr;
    const auto* lines    = visiting ? kVisit.data() : kLines.data();
    const int   count    = visiting ? static_cast<int>(kVisit.size()) : static_cast<int>(kLines.size());
    const int   base     = visiting ? 100 : 0;

    std::vector<int> choices;
    for (int i = 0; i < count; ++i)
    {
        if (base + i == routine.lastLine)
        {
            continue;
        }
        if (visiting)
        {
            if (wantsGroup(lines[i]) && group == nullptr)
            {
                continue;
            }
        }
        else if (wantsName(lines[i]) && !greetsNpc(routine))
        {
            continue;
        }
        const bool heard = std::ranges::any_of(recentSays, [&](const Said& said)
                                               {
                                                   return said.line == base + i && said.charId != bot.charId && said.zone == PChar->getZone() &&
                                                          distance(said.pos, PChar->loc.p) <= kSayHear;
                                               });
        if (!heard)
        {
            choices.push_back(i);
        }
    }
    if (choices.empty())
    {
        routine.nextSay = tick + std::chrono::seconds(20);
        return;
    }

    const int   index = choices[xirand::GetRandomNumber<std::size_t>(choices.size())];
    std::string text  = lines[index];
    if (const auto at = text.find("{name}"); at != std::string::npos)
    {
        text.replace(at, 6, routine.name);
    }
    if (const auto at = text.find("{group}"); at != std::string::npos && group != nullptr)
    {
        text.replace(at, 7, group);
    }
    if (!sayCanned(bot, text))
    {
        routine.nextSay = tick + std::chrono::seconds(30);
        return;
    }

    routine.lastLine = base + index;
    routine.nextSay  = tick + sayJitter(minutes);
    recentSays.push_back(Said{ tick, PChar->getZone(), PChar->loc.p, base + index, bot.charId });
}

// One visit. The decision to leave is checked every few seconds. The walk itself is the shared route.
struct Trip
{
    enum class Phase : uint8
    {
        None,
        Go,
        Stay,
        Back,
    };

    Phase             phase{ Phase::None };
    xi::ZoneId        dest{};
    std::string       city;
    bool              left{};
    bool              visitLogged{}; // set only once the destination zone is reached
    std::string       turnReason;    // why a trip ended before the city, empty after a real visit
    uint8             backFails{};
    timer::time_point due{};
    timer::time_point nextThink{};
    timer::time_point stayUntil{};
    timer::time_point retryAt{};
};

struct Town
{
    xi::ZoneId  zone;
    const char* name;
    uint8       gate; // 0 any citizen, 1 Aht Urhgan, 2 Adoulin
};

// Capitals, Jeuno, and the towns a player actually visits. Whitegate and Adoulin stay behind their gates.
constexpr Town kTowns[] = {
    { xi::ZoneId::SouthernSanDoria, "San d'Oria", 0 },
    { xi::ZoneId::BastokMarkets, "Bastok", 0 },
    { xi::ZoneId::WindurstWoods, "Windurst", 0 },
    { xi::ZoneId::LowerJeuno, "Jeuno", 0 },
    { xi::ZoneId::Selbina, "Selbina", 0 },
    { xi::ZoneId::Mhaura, "Mhaura", 0 },
    { xi::ZoneId::Kazham, "Kazham", 0 },
    { xi::ZoneId::Norg, "Norg", 0 },
    { xi::ZoneId::Rabao, "Rabao", 0 },
    { xi::ZoneId::AhtUrhganWhitegate, "Aht Urhgan", 1 },
    { xi::ZoneId::WesternAdoulin, "Adoulin", 2 },
};

std::map<uint32, Trip> trips;

// homepoint.lua index bit, the same layout route warps read.
auto homeBit(const CCharEntity* PChar, const uint8 index) -> bool
{
    if (PChar == nullptr || index >= 122)
    {
        return false;
    }
    const auto* access = PChar->teleport.homepoint.access;
    const auto  bit    = static_cast<uint8>(index % 32);
    const auto  set    = static_cast<uint8>(index / 32);
    if (set > 3 || access == nullptr)
    {
        return false;
    }
    return (access[set] & (1u << bit)) != 0;
}

// A Whitegate crystal already registered (indexes 65, 106, 107, 108). A boarding permit is not
// enough: the route graph has no airship edge, and the warp is only taken while MOVE_WARPS is on.
auto ahtAccess(const CCharEntity* PChar) -> bool
{
    if (!moveWarpsOn())
    {
        return false;
    }
    return homeBit(PChar, 65) || homeBit(PChar, 106) || homeBit(PChar, 107) || homeBit(PChar, 108);
}

// An Adoulin crystal already registered (44, 45, 109, 110). A charter permit does not board a ship.
auto adoulinAccess(const CCharEntity* PChar) -> bool
{
    if (!moveWarpsOn())
    {
        return false;
    }
    return homeBit(PChar, 44) || homeBit(PChar, 45) || homeBit(PChar, 109) || homeBit(PChar, 110);
}

// The city's travel anchor. Northern San d'Oria, Port Bastok, Windurst Waters and the
// other zones of a city walk the same roads as the zone landNeighbor lists.
auto visitHome(const xi::ZoneId zone) -> xi::ZoneId
{
    switch (zone)
    {
        case xi::ZoneId::NorthernSanDoria:
        case xi::ZoneId::PortSanDoria:
        case xi::ZoneId::ChateauDoraguille:
            return xi::ZoneId::SouthernSanDoria;
        case xi::ZoneId::BastokMines:
        case xi::ZoneId::PortBastok:
        case xi::ZoneId::Metalworks:
            return xi::ZoneId::BastokMarkets;
        case xi::ZoneId::WindurstWaters:
        case xi::ZoneId::WindurstWalls:
        case xi::ZoneId::PortWindurst:
        case xi::ZoneId::HeavensTower:
            return xi::ZoneId::WindurstWoods;
        case xi::ZoneId::RuludeGardens:
        case xi::ZoneId::UpperJeuno:
        case xi::ZoneId::PortJeuno:
            return xi::ZoneId::LowerJeuno;
        default:
            return zone;
    }
}

// Homes landNeighbor knows. Anything else keeps the old offer: every loaded gate-0 town.
auto listedHome(const xi::ZoneId zone) -> bool
{
    switch (zone)
    {
        case xi::ZoneId::SouthernSanDoria:
        case xi::ZoneId::BastokMarkets:
        case xi::ZoneId::WindurstWoods:
        case xi::ZoneId::LowerJeuno:
        case xi::ZoneId::Selbina:
        case xi::ZoneId::Mhaura:
        case xi::ZoneId::Kazham:
        case xi::ZoneId::Norg:
        case xi::ZoneId::Rabao:
            return true;
        default:
            return false;
    }
}

// FERRY_TICKET covers one boarding. A silver sea ticket does not board these ships.
// Each leg there and back is another 100 gil once that ticket is spent.
auto ferryFare(const CCharEntity* PChar, const int legs) -> bool
{
    if (PChar == nullptr || legs <= 0)
    {
        return false;
    }
    int uncovered = legs;
    if (charutils::hasKeyItem(PChar, xi::KeyItem::FerryTicket))
    {
        --uncovered;
    }
    if (uncovered <= 0)
    {
        return true;
    }
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return false;
    }
    auto* item = bag->GetItem(0);
    return item != nullptr && item->isType(ITEM_CURRENCY) && item->getQuantity() >= static_cast<uint32>(uncovered) * 100u;
}

// The old land-neighbour list. Both ways, except Rabao, which walks to Bastok and not back
// (the desert the other way is the trip the walker does not finish).
auto landNeighbor(const xi::ZoneId from, const xi::ZoneId to) -> bool
{
    const auto both = [&](const xi::ZoneId a, const xi::ZoneId b)
    {
        return (from == a && to == b) || (from == b && to == a);
    };
    if (both(xi::ZoneId::SouthernSanDoria, xi::ZoneId::BastokMarkets) || both(xi::ZoneId::SouthernSanDoria, xi::ZoneId::LowerJeuno) ||
        both(xi::ZoneId::BastokMarkets, xi::ZoneId::LowerJeuno) || both(xi::ZoneId::WindurstWoods, xi::ZoneId::LowerJeuno) ||
        both(xi::ZoneId::WindurstWoods, xi::ZoneId::Mhaura) || both(xi::ZoneId::Selbina, xi::ZoneId::SouthernSanDoria) ||
        both(xi::ZoneId::Selbina, xi::ZoneId::BastokMarkets) || both(xi::ZoneId::Kazham, xi::ZoneId::Norg))
    {
        return true;
    }
    return from == xi::ZoneId::Rabao && to == xi::ZoneId::BastokMarkets;
}

// A town the citizen can reach the way a player would. A city with no route is not offered.
auto canVisit(const CCharEntity* PChar, const xi::ZoneId home, const Town& town) -> bool
{
    if (PChar == nullptr || town.zone == home || zoneutils::GetZone(town.zone) == nullptr || !zoneLocal(town.zone))
    {
        return false;
    }
    const auto from = visitHome(home);
    // A home outside the city list used to be offered every loaded town. Keep that, so they still travel.
    if (!listedHome(from))
    {
        if (town.gate == 1)
        {
            return ahtAccess(PChar);
        }
        if (town.gate == 2)
        {
            return adoulinAccess(PChar);
        }
        return true;
    }
    // A land neighbour, and only when the planner's own search says the walk fits.
    // Bastok does not pick Rabao: that direction is not a neighbour.
    if (landNeighbor(from, town.zone) && onFootWithinCap(from, town.zone))
    {
        return true;
    }
    if (town.gate == 2)
    {
        return adoulinAccess(PChar);
    }
    const bool pass        = charutils::hasKeyItem(PChar, xi::KeyItem::AirshipPassForKazham);
    const bool elshimoHome = from == xi::ZoneId::Kazham || from == xi::ZoneId::Norg;
    const bool elshimoDest = town.zone == xi::ZoneId::Kazham || town.zone == xi::ZoneId::Norg;
    const bool nation      = town.zone == xi::ZoneId::SouthernSanDoria || town.zone == xi::ZoneId::BastokMarkets ||
                             town.zone == xi::ZoneId::WindurstWoods || town.zone == xi::ZoneId::LowerJeuno;
    // The planner only adds the airship while ships are on. Offering the town otherwise is a turn-back.
    if (moveShipsOn() && pass && elshimoHome && nation)
    {
        return true;
    }
    if (moveShipsOn() && pass && !elshimoHome && elshimoDest && !seaRefused(PChar, from, town.zone, "citizen"))
    {
        return true;
    }
    if (moveShipsOn() && ferryFare(PChar, 2) &&
        ((from == xi::ZoneId::Mhaura && town.zone == xi::ZoneId::Selbina) || (from == xi::ZoneId::Selbina && town.zone == xi::ZoneId::Mhaura)))
    {
        return true;
    }
    if (town.zone == xi::ZoneId::AhtUrhganWhitegate)
    {
        if (ahtAccess(PChar))
        {
            return true;
        }
        const bool nearFerry = from == xi::ZoneId::Mhaura || from == xi::ZoneId::WindurstWoods || from == xi::ZoneId::Selbina;
        // Selbina crosses two boats each way. Mhaura and Windurst cross one.
        const int legs = from == xi::ZoneId::Selbina ? 4 : 2;
        if (moveShipsOn() && ferryFare(PChar, legs) && nearFerry && charutils::hasKeyItem(PChar, xi::KeyItem::BoardingPermit))
        {
            return true;
        }
    }
    return false;
}

auto awayFrom(const xi::ZoneId home) -> uint32
{
    uint32 n = 0;
    for (const auto& [id, trip] : trips)
    {
        if (trip.phase != Trip::Phase::None && citizenHomeZone(id) == home)
        {
            ++n;
        }
    }
    return n;
}

auto pickTown(const CCharEntity* PChar, const xi::ZoneId home) -> const Town*
{
    std::vector<const Town*> open;
    for (const auto& town : kTowns)
    {
        if (!canVisit(PChar, home, town))
        {
            continue;
        }
        open.push_back(&town);
    }
    if (open.empty())
    {
        return nullptr;
    }
    return open[xirand::GetRandomNumber<std::size_t>(open.size())];
}

auto tripPeriod() -> std::chrono::seconds
{
    return std::chrono::seconds(static_cast<std::chrono::seconds::rep>(citizenTravelHours()) * 3600);
}

void armDue(Trip& trip, const uint32 charId, const timer::time_point tick)
{
    if (trip.due != timer::time_point{})
    {
        return;
    }
    const auto period = tripPeriod();
    const auto slot   = static_cast<std::chrono::seconds::rep>((charId % 48) + 1);
    trip.due          = tick + (period / 48) * slot;
}

void resetWalk(Routine& routine, const timer::time_point tick, const uint32 charId)
{
    routine.phase     = Routine::Phase::Wait;
    routine.held      = false;
    routine.stopId    = 0;
    routine.home      = false;
    routine.name.clear();
    routine.waitUntil = tick + std::chrono::seconds(charId % 5);
}

void clearPath(CCharEntity* PChar)
{
    if (PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

// True while this tick is spent changing zones. False means the city routine (home or the visit) should run.
auto citizenTravelTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, Routine& routine, const timer::time_point tick) -> bool
{
    const auto home = citizenHomeZone(bot.charId);
    if (!citizenTravelOn())
    {
        const auto it   = trips.find(bot.charId);
        const bool away = it != trips.end() && it->second.phase != Trip::Phase::None && PChar->getZone() != home;
        if (!away)
        {
            // Home, or no trip: drop it. A new one does not start while the switch is off.
            if (it != trips.end() && it->second.phase != Trip::Phase::None)
            {
                endRoute(bot.charId);
                const auto due = it->second.due;
                it->second     = Trip{};
                it->second.due = due;
            }
            return false;
        }
        // Still out. Walk home, then drop the trip. Turning the switch off must not strand them.
        if (it->second.phase != Trip::Phase::Back)
        {
            if (it->second.phase == Trip::Phase::Go && !it->second.visitLogged && it->second.turnReason.empty())
            {
                it->second.turnReason = "travel off";
            }
            it->second.phase   = Trip::Phase::Back;
            it->second.retryAt = {};
        }
    }

    auto& trip = trips[bot.charId];
    if (citizenTravelOn() && trip.phase == Trip::Phase::None)
    {
        armDue(trip, bot.charId, tick);
        if (PChar->getZone() != home || tick < trip.due)
        {
            return false;
        }
        // The choice itself is the new work. A few seconds is enough; the walk is the shared route.
        if (trip.nextThink != timer::time_point{} && tick < trip.nextThink)
        {
            return false;
        }
        trip.nextThink = tick + std::chrono::seconds(5);
        if (PChar->isDead() || PChar->isInEvent() || PChar->requestedZoneChange || PChar->status != xi::Status::Normal)
        {
            return false;
        }
        if (awayFrom(home) >= citizenTravelMax())
        {
            return false;
        }
        const auto* town = pickTown(PChar, home);
        if (town == nullptr)
        {
            trip.due = tick + std::chrono::minutes(10);
            return false;
        }
        trip.phase       = Trip::Phase::Go;
        trip.dest        = town->zone;
        trip.city        = town->name;
        trip.left        = false;
        trip.visitLogged = false;
        trip.turnReason.clear();
        trip.backFails   = 0;
        trip.retryAt     = {};
    }

    if (trip.phase == Trip::Phase::Go && PChar->getZone() != home)
    {
        trip.left = true;
    }

    if (trip.phase == Trip::Phase::Stay)
    {
        if (PChar->getZone() == trip.dest && tick < trip.stayUntil)
        {
            return false;
        }
        trip.phase   = Trip::Phase::Back;
        trip.retryAt = {};
    }

    if (trip.phase != Trip::Phase::Go && trip.phase != Trip::Phase::Back)
    {
        return false;
    }

    if (trip.retryAt != timer::time_point{} && tick < trip.retryAt)
    {
        clearPath(PChar);
        return true;
    }

    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }

    // Zone lines, a ferry or airship when that is the crossing, and a home point or guide when the bot has it.
    // doFallback refuses an instant teleport while the trip name is "citizen".
    const auto goal = trip.phase == Trip::Phase::Back ? home : trip.dest;
    const auto step = routeToZone(PChar, goal, tick, "citizen", &bot, &packets);
    if (step == RouteMove::Arrived)
    {
        endRoute(bot.charId);
        clearPath(PChar);
        if (trip.phase == Trip::Phase::Go)
        {
            trip.phase     = Trip::Phase::Stay;
            trip.stayUntil = tick + std::chrono::seconds(xirand::GetRandomNumber<uint32>(10 * 60, 20 * 60 + 1));
            trip.left      = true;
            if (!trip.visitLogged)
            {
                trip.visitLogged = true;
                ShowInfoFmt("bots: {} (citizen) visits {}", bot.name, trip.city);
            }
            resetWalk(routine, tick, bot.charId);
            return false;
        }
        if (trip.visitLogged)
        {
            ShowInfoFmt("bots: {} (citizen) returns home", bot.name);
        }
        else
        {
            const auto why = trip.turnReason.empty() ? std::string("did not arrive") : trip.turnReason;
            ShowInfoFmt("bots: {} (citizen) turns back from {} ({})", bot.name, trip.city, why);
        }
        const auto due = tick + tripPeriod();
        trip           = Trip{};
        trip.due       = due;
        resetWalk(routine, tick, bot.charId);
        return false;
    }
    if (step == RouteMove::Failed)
    {
        endRoute(bot.charId);
        clearPath(PChar);
        if (trip.phase == Trip::Phase::Go && !trip.left && PChar->getZone() == home)
        {
            trip.phase = Trip::Phase::None;
            trip.dest  = {};
            trip.city.clear();
            trip.left        = false;
            trip.visitLogged = false;
            trip.turnReason.clear();
            trip.backFails   = 0;
            trip.due         = tick + std::chrono::minutes(20);
            return false;
        }
        if (trip.phase == Trip::Phase::Back)
        {
            if (trip.backFails < 255)
            {
                ++trip.backFails;
            }
            if (trip.backFails >= kBackGiveUp)
            {
                const auto where = PChar->loc.zone != nullptr ? prettyName(PChar->loc.zone->getName()) : std::string("somewhere");
                if (!trip.visitLogged)
                {
                    ShowInfoFmt("bots: {} (citizen) turns back from {} (stuck in {})", bot.name, trip.city, where);
                }
                else
                {
                    ShowInfoFmt("bots: {} (citizen) stuck in {} after {} failed walks home; ending the trip", bot.name, where, trip.backFails);
                }
                const auto due = tick + tripPeriod();
                trip           = Trip{};
                trip.due       = due;
                return false;
            }
        }
        if (trip.phase == Trip::Phase::Go && trip.turnReason.empty())
        {
            trip.turnReason = "no path";
        }
        trip.phase   = Trip::Phase::Back;
        trip.retryAt = tick + std::chrono::minutes(5);
        return true;
    }
    return true;
}

} // namespace

void citizenSkip(Bot& bot)
{
    auto& routine      = routines[bot.charId];
    routine.phase      = Routine::Phase::Wait;
    routine.held       = false;
    routine.waitUntil  = timer::now() + std::chrono::seconds(bot.charId % 5);
}

auto skippedNpc(const std::string& name) -> bool
{
    const auto hay = lowerCase(name);
    for (const char* word : kSkipNpc)
    {
        const auto needle = lowerCase(word);
        if (saysPhrase(hay, { needle }))
        {
            return true;
        }
    }
    return false;
}

auto citizenIds(const std::vector<PoolEntry>& pool) -> std::set<uint32>
{
    const auto          count = settingOr<uint32>("bots.CITIZENS", 0);
    std::set<uint32>    ids;
    if (count == 0 || pool.empty())
    {
        return ids;
    }

    std::vector<uint32> sorted;
    sorted.reserve(pool.size());
    for (const auto& entry : pool)
    {
        sorted.push_back(entry.charId);
    }
    std::ranges::sort(sorted);

    const auto keep = std::min<std::size_t>(count, sorted.size());
    for (std::size_t i = 0; i < keep; ++i)
    {
        ids.insert(sorted[i]);
    }
    return ids;
}

void bindCitizenHomes(const std::vector<PoolEntry>& pool)
{
    citizenHomes.clear();
    const auto ids   = citizenIds(pool);
    const auto city  = static_cast<xi::ZoneId>(settingOr<uint32>("bots.CITIZEN_ZONE", 230));
    const auto jeuno = static_cast<xi::ZoneId>(245);
    std::vector<uint32> sorted(ids.begin(), ids.end());
    std::ranges::sort(sorted);
    const auto jeunoN = std::min<std::size_t>(citizenJeuno(), sorted.size());
    const auto split  = sorted.size() - jeunoN;
    for (std::size_t i = 0; i < sorted.size(); ++i)
    {
        citizenHomes[sorted[i]] = i >= split ? jeuno : city;
    }
}

auto citizenHomeZone(const uint32 charId) -> xi::ZoneId
{
    if (const auto it = citizenHomes.find(charId); it != citizenHomes.end())
    {
        return it->second;
    }
    return static_cast<xi::ZoneId>(settingOr<uint32>("bots.CITIZEN_ZONE", 230));
}

void placeCitizen(const uint32 charId)
{
    const auto zone  = citizenHomeZone(charId);
    auto*      PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        ShowWarningFmt("bots: citizen zone {} is not on this map", zone);
        return;
    }

    std::vector<position_t> spots;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc->status == xi::Status::Normal && !PNpc->IsNameHidden() && hasLetter(prettyName(PNpc->getName())))
            {
                spots.push_back(PNpc->loc.p);
            }
        });

    position_t around{};
    if (!spots.empty())
    {
        around = spots[xirand::GetRandomNumber<std::size_t>(spots.size())];
    }
    else
    {
        ShowWarningFmt("bots: citizen zone {} has no named NPC; using a spot near the origin", zone);
    }

    // Beside the NPC. The wider ring in loginNext is for camps.
    const auto pos = spots.empty() ? spotNear(zone, around, 0.0f, 30.0f, true).point : spotNear(zone, around, 1.0f, 3.0f, true).point;
    placeAt(charId, Place{ zone, pos });
}

void noteCitizenLogin(const uint32 charId)
{
    const auto keep = routines[charId].nextReply;
    routines[charId] = Routine{};
    routines[charId].nextReply = keep;
    endRoute(charId);
    trips.erase(charId);
}

void noteCitizenLogout(const uint32 charId)
{
    endRoute(charId);
    trips.erase(charId);
}

auto citizenTripPhase(const uint32 charId) -> CitizenTrip
{
    const auto it = trips.find(charId);
    if (it == trips.end())
    {
        return CitizenTrip::None;
    }
    switch (it->second.phase)
    {
        case Trip::Phase::Go:
            return CitizenTrip::Go;
        case Trip::Phase::Stay:
            return CitizenTrip::Stay;
        case Trip::Phase::Back:
            return CitizenTrip::Back;
        default:
            return CitizenTrip::None;
    }
}

auto citizenTripActive(const uint32 charId) -> bool
{
    return citizenTripPhase(charId) != CitizenTrip::None;
}

auto citizenVisitNote(const Bot& bot) -> std::string
{
    if (!bot.citizen || !citizenTravelOn())
    {
        return {};
    }
    const auto it = trips.find(bot.charId);
    if (it == trips.end() || it->second.phase == Trip::Phase::None || it->second.city.empty())
    {
        return {};
    }
    const auto& trip = it->second;
    if (trip.phase == Trip::Phase::Back)
    {
        // visitLogged is set only on arrival. A walk that turned around early did not visit.
        if (!trip.visitLogged)
        {
            return "You are on your way home. You did not reach " + trip.city + ".";
        }
        return "You are on your way home from a visit.";
    }
    if (trip.phase == Trip::Phase::Go)
    {
        return "You are on your way to visit " + trip.city + ".";
    }
    // The group sentence is cityGroupLine, so this note does not repeat it.
    return "You are visiting " + trip.city + ". You will go home again.";
}

void citizenPause(Bot& bot)
{
    if (const auto it = routines.find(bot.charId); it != routines.end())
    {
        it->second.live = false;
    }
}

void declineInvite(Bot& bot, PacketSystem& packets)
{
    // S415 R17: a declined invite ends the inviter's invite origin row (PARTY_LOCAL_FIRST's far count). The row of the
    // party this bot is in now, if any, stays.
    if (const auto* PChar = bot.entity(); PChar != nullptr)
    {
        const auto* PLead = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
        partylocal::forgetOriginsOfMember(PChar->id, PLead != nullptr ? PLead->id : 0);
    }
    auto packet                                         = makePacket<GP_CLI_COMMAND_GROUP_SOLICIT_RES>();
    packet->as<GP_CLI_COMMAND_GROUP_SOLICIT_RES>()->Res = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_SOLICIT_RES_RES::Decline);
    send(bot, packets, *packet);
}

auto citizenReplyAllowed(const Bot& bot) -> bool
{
    const auto it = routines.find(bot.charId);
    return it == routines.end() || it->second.nextReply == timer::time_point{} || timer::now() >= it->second.nextReply;
}

void citizenReplyUsed(const Bot& bot)
{
    routines[bot.charId].nextReply = timer::now() + std::chrono::seconds(20);
}

auto sayAddressedToOther(CCharEntity* PSpeaker, const std::string& text) -> bool
{
    if (PSpeaker == nullptr || PSpeaker->loc.zone == nullptr)
    {
        return false;
    }

    const auto hay = lowerCase(text);
    auto       hit = [&](const std::string& name)
    {
        const auto pretty = prettyName(name);
        // Short names ("A", "To") would match ordinary sentences.
        return pretty.size() >= 3 && saysPhrase(hay, { lowerCase(pretty) });
    };

    bool found = false;
    PSpeaker->loc.zone->ForEachChar(
        [&](CCharEntity* PChar)
        {
            if (!found && PChar != PSpeaker && hit(PChar->getName()))
            {
                found = true;
            }
        });
    if (found)
    {
        return true;
    }

    PSpeaker->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (!found && PNpc->status == xi::Status::Normal && !PNpc->IsNameHidden() && hit(PNpc->getName()))
            {
                found = true;
            }
        });
    return found;
}

void citizenAct(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return;
    }

    auto& routine = routines[bot.charId];
    if (!routine.live)
    {
        routine.live = true;
        const auto gap = std::chrono::seconds((bot.charId % 23) + xirand::GetRandomNumber<uint32>(13));
        if (routine.phase == Routine::Phase::Walk)
        {
            routine.held = true;
        }
        else
        {
            routine.held = false;
        }
        routine.phase     = Routine::Phase::Wait;
        routine.waitUntil = tick + gap;
        if (routine.nextSay != timer::time_point{} && routine.nextSay <= tick)
        {
            routine.nextSay = tick + std::chrono::seconds(bot.charId % 40);
        }
    }
    if (routine.nextSay == timer::time_point{})
    {
        if (const auto minutes = settingOr<uint32>("bots.CITIZEN_SAY_MINUTES", 4); minutes > 0)
        {
            routine.nextSay = tick + std::chrono::seconds(xirand::GetRandomNumber<uint32>(20, minutes * 60 + 1) + (bot.charId % 47));
        }
    }

    if (citizenTravelTick(bot, packets, PChar, routine, tick))
    {
        return;
    }

    const auto home = citizenHomeZone(bot.charId);
    auto       ground = home;
    if (citizenTravelOn())
    {
        if (const auto it = trips.find(bot.charId); it != trips.end() && it->second.phase == Trip::Phase::Stay)
        {
            ground = it->second.dest;
        }
    }
    if (PChar->getZone() != ground)
    {
        // Outside home, and not on a visit: stand. A trip uses the route above instead of a teleport.
        PChar->PAI->PathFind->Clear();
        return;
    }

    speak(bot, routine, PChar, tick);

    if (routine.phase == Routine::Phase::Wait)
    {
        if (tick < routine.waitUntil)
        {
            return;
        }
        if (!routine.held && !pickStop(bot, routine))
        {
            routine.waitUntil = tick + std::chrono::seconds(10);
            return;
        }
        if (!routine.held)
        {
            ShowInfoFmt("bots: {} (citizen) walks to {}", bot.name, routine.name);
        }
        routine.held         = false;
        routine.phase        = Routine::Phase::Walk;
        routine.walkFrom     = tick;
        routine.lastDistance = 1.0e9f;
    }

    if (routine.phase == Routine::Phase::Walk)
    {
        if (bot.sitting)
        {
            setSitting(bot, packets, false);
        }

        const float dist = distance(PChar->loc.p, routine.pos);
        walkTo(PChar, routine.pos, kArrive, tick, routine.name);
        if (dist <= kArrive)
        {
            PChar->PAI->PathFind->Clear();
            PChar->PAI->PathFind->LookAt(routine.pos);
            beginLinger(routine, tick, PChar->getZone() != citizenHomeZone(bot.charId));
            return;
        }

        const bool timedOut = tick - routine.walkFrom >= kWalkCap;
        const bool stuck    = tick - routine.walkFrom >= std::chrono::seconds(10) && !PChar->PAI->PathFind->IsFollowingPath() &&
                           routine.lastDistance - dist < 0.4f;
        routine.lastDistance = dist;
        if (timedOut || stuck)
        {
            routine.phase     = Routine::Phase::Wait;
            routine.held      = false;
            routine.waitUntil = tick + std::chrono::seconds(bot.charId % 5);
        }
        return;
    }

    if (tick >= routine.lingerUntil)
    {
        if (bot.sitting)
        {
            setSitting(bot, packets, false);
        }
        routine.phase     = Routine::Phase::Wait;
        routine.held      = false;
        routine.waitUntil = tick + std::chrono::seconds(bot.charId % 5);
        return;
    }

    if (!bot.sitting)
    {
        PChar->PAI->PathFind->LookAt(routine.pos);
    }
    if (bot.sitting && (routine.sitUntil == timer::time_point{} || tick >= routine.sitUntil))
    {
        setSitting(bot, packets, false);
    }
    else if (!bot.sitting && routine.sitAt != timer::time_point{} && tick >= routine.sitAt && tick < routine.sitUntil)
    {
        setSitting(bot, packets, true);
    }
    else if (!bot.sitting && routine.emoteAt != timer::time_point{} && tick >= routine.emoteAt)
    {
        static constexpr std::array<xi::Emote, 8> idle = { xi::Emote::Wave, xi::Emote::Think, xi::Emote::Doze, xi::Emote::Laugh,
                                                           xi::Emote::Yes,  xi::Emote::Sigh,  xi::Emote::Cheer, xi::Emote::Stare };
        emote(bot, packets, idle[xirand::GetRandomNumber<std::size_t>(idle.size())]);
        routine.emoteAt = {};
    }
    else if (routine.emoteAt != timer::time_point{} && tick >= routine.emoteAt)
    {
        routine.emoteAt = {};
    }
}

} // namespace bots
