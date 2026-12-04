// Zone presence: which low field zones are short of hunters, and who may be sent.
// Header only, so tests/presence_test.cc can run it without the server.
// The switch stays off unless the caller sets PlanIn::enabled. An off plan is empty.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::presence
{

// A floor with no nation of its own. Same-nation ranking does not prefer anyone.
inline constexpr uint8_t kAnyNation = 255;

// At most this many sends on one check, so a short table does not empty a city in one pass.
inline constexpr int kAssignCap = 8;

// What the bot is doing. StandIdle counts only in a city: an empty field is not a town park.
enum class Post : uint8_t
{
    Idle,
    Seeking,
    StandIdle,
    JustLogged,
    Other,
};

// One low field zone. Bands are the camp row (bot_camps_data.h) or 1-10 for a starter field.
// party is 0 where a party is not allowed to camp (starter fields, and the three solo plateaus).
// Everywhere else in the 10-25 rows the party floor is 1, and only while BOT_PARTIES is on.
struct Floor
{
    uint16_t    zone{};
    const char* name{};
    uint8_t     lo{};
    uint8_t     hi{};
    uint8_t     solo{};
    uint8_t     party{};
    uint8_t     nation{}; // 0 San d'Oria, 1 Bastok, 2 Windurst, kAnyNation shared
};

inline constexpr std::array<Floor, 15> kFloors{ {
    { 100, "West Ronfaure", 1, 10, 6, 0, 0 },
    { 101, "East Ronfaure", 1, 10, 6, 0, 0 },
    { 106, "North Gustaberg", 1, 10, 6, 0, 1 },
    { 107, "South Gustaberg", 1, 10, 6, 0, 1 },
    { 115, "West Sarutabaruta", 1, 10, 6, 0, 2 },
    { 116, "East Sarutabaruta", 1, 10, 6, 0, 2 },
    { 102, "La Theine Plateau", 6, 15, 3, 0, 0 },
    { 108, "Konschtat Highlands", 6, 15, 3, 0, 1 },
    { 117, "Tahrongi Canyon", 6, 15, 3, 0, 2 },
    { 103, "Valkurm Dunes", 10, 18, 3, 1, kAnyNation },
    { 118, "Buburimu Peninsula", 12, 19, 3, 1, 2 },
    { 104, "Jugner Forest", 18, 25, 3, 1, 0 },
    { 109, "Pashhow Marshlands", 18, 25, 3, 1, 1 },
    { 119, "Meriphataud Mountains", 18, 25, 3, 1, 2 },
    { 126, "Qufim Island", 18, 25, 3, 1, kAnyNation },
} };

// Cities and a few roads, so a log line can name the zone a bot was standing in.
inline constexpr std::array<std::pair<uint16_t, const char*>, 16> kPlaces{ {
    { 230, "Southern San d'Oria" },
    { 231, "Northern San d'Oria" },
    { 232, "Port San d'Oria" },
    { 233, "Chateau d'Oraguille" },
    { 234, "Bastok Mines" },
    { 235, "Bastok Markets" },
    { 236, "Port Bastok" },
    { 237, "Metalworks" },
    { 238, "Windurst Waters" },
    { 239, "Windurst Walls" },
    { 240, "Port Windurst" },
    { 241, "Windurst Woods" },
    { 243, "Ru'Lude Gardens" },
    { 244, "Upper Jeuno" },
    { 245, "Lower Jeuno" },
    { 246, "Port Jeuno" },
} };

// On-foot minutes between two zones. A city link is short. A field line is 6 minutes.
// The Selbina-Mhaura ferry is 16, which puts a cross-nation walk past the hop offer.
// King Ranperre's Tomb is not a road: its doors sit on top of each other and the walk ping-pongs.
struct Road
{
    uint16_t a{};
    uint16_t b{};
    int      minutes{};
};

// Zone lines from data/zones/*/zone.yaml (the Selbina-Mhaura ferry is the one boat). Chateau d'Oraguille
// and Heavens Tower are doors, not lines. Cities are 2 minutes, a field 6, the ferry 16.
inline constexpr std::array<Road, 47> kRoads{ {
    { 230, 231, 2 }, { 231, 232, 2 }, { 231, 233, 2 },
    { 234, 235, 2 }, { 235, 236, 2 }, { 235, 237, 2 },
    { 238, 239, 2 }, { 238, 240, 2 }, { 239, 241, 2 }, { 240, 241, 2 }, { 239, 242, 2 },
    { 243, 244, 2 }, { 244, 245, 2 }, { 245, 246, 2 },
    { 230, 100, 6 }, { 231, 100, 6 }, { 230, 101, 6 }, { 100, 101, 6 }, { 100, 102, 6 },
    { 102, 103, 6 }, { 102, 104, 6 }, { 103, 108, 6 }, { 103, 248, 6 },
    { 236, 106, 6 }, { 234, 107, 6 }, { 235, 107, 6 }, { 106, 107, 6 }, { 106, 108, 6 }, { 108, 109, 6 },
    { 238, 115, 6 }, { 240, 115, 6 }, { 241, 116, 6 }, { 115, 116, 6 }, { 116, 117, 6 },
    { 117, 118, 6 }, { 117, 119, 6 }, { 118, 249, 6 }, { 248, 249, 16 },
    { 104, 105, 6 }, { 105, 244, 6 }, { 105, 110, 6 }, { 110, 245, 6 }, { 110, 109, 6 },
    { 110, 120, 6 }, { 120, 119, 6 }, { 120, 246, 6 }, { 126, 246, 6 },
} };

inline auto zoneName(const uint16_t zone) -> const char*
{
    for (const auto& floor : kFloors)
    {
        if (floor.zone == zone)
        {
            return floor.name;
        }
    }
    for (const auto& place : kPlaces)
    {
        if (place.first == zone)
        {
            return place.second;
        }
    }
    return "zone";
}

inline auto floorIndex(const uint16_t zone) -> int
{
    for (std::size_t i = 0; i < kFloors.size(); ++i)
    {
        if (kFloors[i].zone == zone)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// Last fifth of MOVE_HOP_MINUTES is not offered. 30 minutes offers a walk of 24, and withholds 25.
inline auto hopOffer(const int hopMinutes) -> int
{
    const int minutes = hopMinutes < 1 ? 1 : hopMinutes;
    return minutes * 4 / 5;
}

inline auto homeCity(const uint8_t nation) -> uint16_t
{
    switch (nation)
    {
        case 0: return 230;
        case 1: return 235;
        case 2: return 241;
        default: return 245;
    }
}

// Shortest on-foot price. Negative when no road in this table reaches `to`.
inline auto routeMinutes(const uint16_t from, const uint16_t to) -> int
{
    if (from == 0 || to == 0)
    {
        return -1;
    }
    if (from == to)
    {
        return 0;
    }
    // The road table does not change. A check asks this for every bot and every short zone.
    static std::map<uint32_t, int> cached;
    const auto key = (static_cast<uint32_t>(from) << 16) | static_cast<uint32_t>(to);
    if (const auto found = cached.find(key); found != cached.end())
    {
        return found->second;
    }
    // Zones that appear on a road, plus the two ends. A zone with no road stays unreachable.
    std::vector<uint16_t> nodes;
    nodes.push_back(from);
    nodes.push_back(to);
    for (const auto& road : kRoads)
    {
        nodes.push_back(road.a);
        nodes.push_back(road.b);
    }
    std::sort(nodes.begin(), nodes.end());
    nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
    const auto at = [&](const uint16_t zone) -> int
    {
        const auto found = std::lower_bound(nodes.begin(), nodes.end(), zone);
        if (found == nodes.end() || *found != zone)
        {
            return -1;
        }
        return static_cast<int>(found - nodes.begin());
    };
    const int src = at(from);
    const int dst = at(to);
    if (src < 0 || dst < 0)
    {
        cached.emplace(key, -1);
        return -1;
    }
    constexpr int kFar = 100000;
    std::vector<int> dist(nodes.size(), kFar);
    dist[static_cast<std::size_t>(src)] = 0;
    const int hops = static_cast<int>(nodes.size());
    for (int pass = 0; pass < hops; ++pass)
    {
        bool changed = false;
        for (const auto& road : kRoads)
        {
            const int a = at(road.a);
            const int b = at(road.b);
            if (a < 0 || b < 0 || road.minutes < 0)
            {
                continue;
            }
            if (dist[static_cast<std::size_t>(a)] < kFar && dist[static_cast<std::size_t>(a)] + road.minutes < dist[static_cast<std::size_t>(b)])
            {
                dist[static_cast<std::size_t>(b)] = dist[static_cast<std::size_t>(a)] + road.minutes;
                changed                           = true;
            }
            if (dist[static_cast<std::size_t>(b)] < kFar && dist[static_cast<std::size_t>(b)] + road.minutes < dist[static_cast<std::size_t>(a)])
            {
                dist[static_cast<std::size_t>(a)] = dist[static_cast<std::size_t>(b)] + road.minutes;
                changed                           = true;
            }
        }
        if (!changed)
        {
            break;
        }
    }
    const int price = dist[static_cast<std::size_t>(dst)];
    const int answer = price >= kFar ? -1 : price;
    cached.emplace(key, answer);
    return answer;
}

// "zone=solo" pairs, comma separated. A zone that is not in the table is ignored.
// The party floor stays the built-in one: a lua line cannot turn a plateau into a party camp.
inline auto applySoloOverride(std::vector<Floor>& floors, const std::string_view text) -> void
{
    std::size_t i = 0;
    while (i < text.size())
    {
        while (i < text.size() && (text[i] == ' ' || text[i] == ','))
        {
            ++i;
        }
        int  zone = 0;
        bool saw  = false;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9' && zone < 100000)
        {
            saw  = true;
            zone = zone * 10 + (text[i] - '0');
            ++i;
        }
        if (!saw || i >= text.size() || text[i] != '=')
        {
            while (i < text.size() && text[i] != ',')
            {
                ++i;
            }
            continue;
        }
        ++i;
        int solo = 0;
        saw      = false;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9' && solo < 1000)
        {
            saw  = true;
            solo = solo * 10 + (text[i] - '0');
            ++i;
        }
        if (!saw)
        {
            continue;
        }
        if (solo > 255)
        {
            solo = 255;
        }
        for (auto& floor : floors)
        {
            if (floor.zone == static_cast<uint16_t>(zone))
            {
                floor.solo = static_cast<uint8_t>(solo);
            }
        }
    }
}

inline auto floorTable(const std::string_view overrideText = {}) -> std::vector<Floor>
{
    std::vector<Floor> floors(kFloors.begin(), kFloors.end());
    applySoloOverride(floors, overrideText);
    return floors;
}

// Hunters already in the zone, plus anyone the caller is counting as already sent.
// claimRefused: a camp claim or a party already camping the zone. Solos are not sent there.
struct ZoneHave
{
    uint16_t zone{};
    int      solo{};
    int      parties{};
    bool     claimRefused{};
};

// One online bot, as the check saw it. The server fills this. The tests set the flags directly.
struct BotFact
{
    uint32_t id{};
    uint8_t  level{};
    uint8_t  nation{};
    uint16_t zone{};
    bool     online{ true };
    bool     partied{};
    bool     realParty{};
    bool     withPlayer{};
    bool     mission{};
    bool     errand{};
    bool     shop{};
    bool     crowdHeld{};
    bool     onMeet{};
    Post     post{ Post::Other };
    bool     inCity{};
};

// A route the caller measured. When one is present it replaces the road table for that pair.
// closed: hop-cap deny, or a closed trip the walker will not finish.
struct RouteFact
{
    uint32_t id{};
    uint16_t zone{};
    int      minutes{};
    bool     closed{};
};

struct Assign
{
    uint32_t id{};
    uint16_t zone{};
    uint16_t from{};
    uint8_t  level{};
    bool     party{};
    int      have{};
    int      floor{};
};

struct PlanIn
{
    bool              enabled{ false };
    bool              botParties{ false };
    bool              meetFix{ false };
    int               hopMinutes{ 30 };
    int               cap{ kAssignCap };
    std::string_view  floorOverride{};
    const ZoneHave*   have{ nullptr };
    std::size_t       haveN{ 0 };
    const BotFact*    bots{ nullptr };
    std::size_t       botN{ 0 };
    const RouteFact*  routes{ nullptr };
    std::size_t       routeN{ 0 };
};

// A zone the caller did not count is left alone. The runtime counts every floor;
// a test lists only the zones that case cares about.
inline auto findHave(const PlanIn& in, const uint16_t zone) -> std::pair<ZoneHave, bool>
{
    for (std::size_t i = 0; i < in.haveN; ++i)
    {
        if (in.have[i].zone == zone)
        {
            return { in.have[i], true };
        }
    }
    return { ZoneHave{ zone, 0, 0, false }, false };
}

// True when this bot may be picked for this floor. Each flag the job names is its own check.
// meetFix (MEET_FIX on): any meet assignment is left alone, in a city or not. MEET_FIX moves those bots itself.
inline auto eligible(const BotFact& bot, const Floor& floor, const bool meetFix = false) -> bool
{
    if (!bot.online || bot.partied || bot.realParty || bot.withPlayer || bot.mission || bot.errand || bot.shop || bot.crowdHeld)
    {
        return false;
    }
    // Already walking a meet out of the city. A meet that has not left the city can still be sent,
    // unless MEET_FIX owns it.
    if (bot.onMeet && (meetFix || !bot.inCity))
    {
        return false;
    }
    if (bot.level < floor.lo || bot.level > floor.hi)
    {
        return false;
    }
    switch (bot.post)
    {
        case Post::Idle:
        case Post::Seeking:
        case Post::JustLogged:
            return true;
        case Post::StandIdle:
            return bot.inCity;
        case Post::Other:
            return false;
    }
    return false;
}

inline auto quoteRoute(const PlanIn& in, const BotFact& bot, const uint16_t zone) -> std::pair<int, bool>
{
    for (std::size_t i = 0; i < in.routeN; ++i)
    {
        if (in.routes[i].id == bot.id && in.routes[i].zone == zone)
        {
            return { in.routes[i].minutes, in.routes[i].closed };
        }
    }
    if (bot.zone == zone)
    {
        return { 0, false };
    }
    return { routeMinutes(bot.zone, zone), false };
}

// A walk the hop cap would withhold, or a closed trip, is not a send.
inline auto routeUsable(const int minutes, const bool closed, const int hopMinutes) -> bool
{
    if (closed || minutes < 0)
    {
        return false;
    }
    return minutes <= hopOffer(hopMinutes);
}

inline auto sameNation(const Floor& floor, const BotFact& bot) -> bool
{
    return floor.nation == kAnyNation || floor.nation == bot.nation;
}

inline auto plan(const PlanIn& in) -> std::vector<Assign>
{
    std::vector<Assign> out;
    if (!in.enabled || in.cap <= 0 || in.bots == nullptr)
    {
        return out;
    }
    const auto floors = floorTable(in.floorOverride);
    struct Need
    {
        std::size_t index{};
        int         soloShort{};
        int         partyShort{};
        int         deficit{};
    };
    std::vector<Need> needs;
    for (std::size_t i = 0; i < floors.size(); ++i)
    {
        const auto [have, known] = findHave(in, floors[i].zone);
        if (!known)
        {
            continue;
        }
        const int soloShort  = std::max(0, static_cast<int>(floors[i].solo) - have.solo);
        const int partyShort = (in.botParties && floors[i].party > 0) ? std::max(0, static_cast<int>(floors[i].party) - have.parties) : 0;
        const int  deficit    = soloShort + partyShort;
        if (deficit > 0)
        {
            needs.push_back(Need{ i, soloShort, partyShort, deficit });
        }
    }
    std::sort(needs.begin(), needs.end(), [&](const Need& a, const Need& b)
              {
                  if (a.deficit != b.deficit)
                  {
                      return a.deficit > b.deficit;
                  }
                  return floors[a.index].zone < floors[b.index].zone;
              });

    std::vector<uint8_t> used(in.botN, 0);
    for (auto& need : needs)
    {
        const auto& floor          = floors[need.index];
        const auto [have, known]   = findHave(in, floor.zone);
        if (!known)
        {
            continue;
        }
        int         soloSeen  = have.solo;
        int         partySeen = have.parties;
        while (static_cast<int>(out.size()) < in.cap && (need.soloShort > 0 || need.partyShort > 0))
        {
            const bool wantParty = need.partyShort > 0;
            if (!wantParty && have.claimRefused)
            {
                break;
            }
            int best = -1;
            int bestNation = 2;
            int bestMinutes = 0;
            for (std::size_t b = 0; b < in.botN; ++b)
            {
                if (used[b] != 0 || !eligible(in.bots[b], floor, in.meetFix))
                {
                    continue;
                }
                const auto [minutes, closed] = quoteRoute(in, in.bots[b], floor.zone);
                if (!routeUsable(minutes, closed, in.hopMinutes))
                {
                    continue;
                }
                const int nation = sameNation(floor, in.bots[b]) ? 0 : 1;
                const bool better = best < 0 || nation < bestNation || (nation == bestNation && minutes < bestMinutes) ||
                                    (nation == bestNation && minutes == bestMinutes && in.bots[b].id < in.bots[static_cast<std::size_t>(best)].id);
                if (better)
                {
                    best        = static_cast<int>(b);
                    bestNation  = nation;
                    bestMinutes = minutes;
                }
            }
            if (best < 0)
            {
                break;
            }
            used[static_cast<std::size_t>(best)] = 1;
            const auto& bot = in.bots[static_cast<std::size_t>(best)];
            Assign      row;
            row.id    = bot.id;
            row.zone  = floor.zone;
            row.from  = bot.zone;
            row.level = bot.level;
            row.party = wantParty;
            if (wantParty)
            {
                row.have        = partySeen;
                row.floor       = static_cast<int>(floor.party);
                need.partyShort = 0;
                ++partySeen;
            }
            else
            {
                row.have  = soloSeen;
                row.floor = static_cast<int>(floor.solo);
                --need.soloShort;
                ++soloSeen;
            }
            out.push_back(row);
        }
    }
    return out;
}

// Where a CAMP_CHANCE login should stand. The bot is treated as just logged in, in its home city.
// Empty id when the switch is off or no under-floor zone fits.
inline auto loginPick(const uint8_t level, const uint8_t nation, const PlanIn& world) -> Assign
{
    if (!world.enabled)
    {
        return {};
    }
    BotFact bot;
    bot.id     = 1;
    bot.level  = level;
    bot.nation = nation;
    bot.zone   = homeCity(nation);
    bot.post   = Post::JustLogged;
    bot.inCity = true;
    bot.online = true;
    PlanIn in  = world;
    in.cap     = 1;
    in.bots    = &bot;
    in.botN    = 1;
    const auto rows = plan(in);
    if (rows.empty())
    {
        return {};
    }
    return rows.front();
}

} // namespace bots::presence
