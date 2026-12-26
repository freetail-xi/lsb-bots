// Zone presence: which low field zones are short of hunters, and who may be sent.
// Header only, so tests/presence_test.cc can run it without the server.
// The switch stays off unless the caller sets PlanIn::enabled. An off plan is empty.
#pragma once

#include "bot_no_jugner.h"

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

// A send this check refused (or a walk that failed) is not tried again on that bot and zone for this long.
inline constexpr int kHoldMinutes = 15;
// A login placed in a short zone whose arm failed counts as inbound there for this long.
inline constexpr int kLandedMinutes = 10;
// At most this many uncached on-foot searches (footReach) per check, sends and pre-warm together.
inline constexpr int kColdPerCheck = 2;

// The check runs only when both switches are on. Without ACTIVITIES nothing runs or ends the Solo a send starts.
inline auto switchOn(const bool zonePresence, const bool activities) -> bool
{
    return zonePresence && activities;
}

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

static_assert(kFloors.size() <= 16, "BotFact::held is a 16-bit mask over kFloors");

// 0 for a zone that is not a floor.
inline auto floorBit(const uint16_t zone) -> uint16_t
{
    const int idx = floorIndex(zone);
    return idx < 0 ? static_cast<uint16_t>(0) : static_cast<uint16_t>(1u << static_cast<unsigned>(idx));
}

// Per bot and zone, until a time. The server keeps two: refused or failed sends (skipped by the planner)
// and logins placed in a zone whose arm failed (counted as inbound there). Time is the caller's clock.
template <class Time>
class ZoneHolds
{
public:
    void add(const uint32_t id, const uint16_t zone, const Time until)
    {
        for (auto& row : rows_)
        {
            if (row.id == id && row.zone == zone)
            {
                row.until = std::max(row.until, until);
                return;
            }
        }
        rows_.push_back(Row{ id, zone, until });
    }

    auto has(const uint32_t id, const uint16_t zone, const Time now) const -> bool
    {
        for (const auto& row : rows_)
        {
            if (row.id == id && row.zone == zone && now < row.until)
            {
                return true;
            }
        }
        return false;
    }

    // floorBit of every zone held for this bot.
    auto mask(const uint32_t id, const Time now) const -> uint16_t
    {
        uint16_t out = 0;
        for (const auto& row : rows_)
        {
            if (row.id == id && now < row.until)
            {
                out = static_cast<uint16_t>(out | floorBit(row.zone));
            }
        }
        return out;
    }

    void prune(const Time now)
    {
        rows_.erase(std::remove_if(rows_.begin(), rows_.end(), [&](const Row& row) { return !(now < row.until); }), rows_.end());
    }

    auto size() const -> std::size_t
    {
        return rows_.size();
    }

private:
    struct Row
    {
        uint32_t id{};
        uint16_t zone{};
        Time     until{};
    };
    std::vector<Row> rows_;
};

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

// NO_JUGNER_PARTY_CAMPS: noJugnerParty clears Jugner Forest's party floor (no party seed is sent there); its solo
// floor stays. False: the table as before.
inline auto floorTable(const std::string_view overrideText = {}, const bool noJugnerParty = false) -> std::vector<Floor>
{
    std::vector<Floor> floors(kFloors.begin(), kFloors.end());
    applySoloOverride(floors, overrideText);
    if (noJugnerParty)
    {
        for (auto& floor : floors)
        {
            if (floor.zone == nojugner::kJugnerForest)
            {
                floor.party = 0;
            }
        }
    }
    return floors;
}

// Hunters already in the zone, plus anyone the caller is counting as already sent.
// claimRefused: a camp claim or a party already camping the zone. Solos are not sent there.
// remote: split mode hosts this zone on another map. It is not planned (it would always look short).
// shut: a send there was refused for the whole zone this check (no place to stand). Not planned at all.
struct ZoneHave
{
    uint16_t zone{};
    int      solo{};
    int      parties{};
    bool     claimRefused{};
    bool     remote{};
    bool     shut{};
};

// The cohort a pool row logs in as, the same rule botCohort applies to the flags login copies from the row
// (jpBot = cohort 2, keyBot, windyBot = cohort 3, haremBot = cohort 4). A switch that is off makes the row a pool bot.
inline auto entryCohort(const uint8_t cohort, const bool keyBot, const bool jpOn, const bool keyOn, const bool windyOn, const bool haremOn) -> uint8_t
{
    if (jpOn && cohort == 2)
    {
        return 2;
    }
    if (keyOn && keyBot)
    {
        return 1;
    }
    if (windyOn && cohort == 3)
    {
        return 3;
    }
    if (haremOn && cohort == 4)
    {
        return 4;
    }
    return 0;
}

// A presence walk whose 30-minute solo ran out before it reached its zone. Held like a failed walk.
inline auto holdOnTimeStop(const uint16_t presenceZone, const uint16_t here) -> bool
{
    return presenceZone != 0 && here != presenceZone;
}

// S415 R1 (A). A fill stays in its zone from the send until it has held it this long after arriving.
inline constexpr int kStayMinutes = 20;

// What the server knows about one fill's stay. holdZone is the zone the send aimed at (kept after the solo ends);
// sentZone is the live presenceZone (0 once the activity stopped). arrived: the fill reached holdZone.
struct StayIn
{
    uint16_t holdZone{};
    uint16_t sentZone{};
    uint16_t here{};
    bool     arrived{};
    bool     expired{};   // arrived and the stay is over
    uint8_t  level{};
    bool     realParty{}; // with a real player, or in a party that has one
};

// The zone this fill is pinned to, or 0. Pinned: still walking there on the send (sentZone unchanged), or arrived,
// still standing there and inside the stay. Never: a real player's company, a level out of the floor's band,
// a walk that ended short of the zone (route failed, time, a re-pick), or a fill that has left the zone (died).
inline auto stayZone(const StayIn& in) -> uint16_t
{
    if (in.holdZone == 0 || in.realParty)
    {
        return 0;
    }
    const int idx = floorIndex(in.holdZone);
    if (idx < 0)
    {
        return 0;
    }
    const auto& floor = kFloors[static_cast<std::size_t>(idx)];
    if (in.level < floor.lo || in.level > floor.hi)
    {
        return 0;
    }
    if (!in.arrived)
    {
        return in.sentZone == in.holdZone ? in.holdZone : 0;
    }
    if (in.expired || in.here != in.holdZone)
    {
        return 0;
    }
    return in.holdZone;
}

// A bot leader's invite (or a recruit pick) for a pinned fill. A real player's invite is never refused. A bot
// party is let in only when it forms inside the fill's zone with the fill standing there: that party keeps the floor.
inline auto stayRefuses(const uint16_t pinned, const bool fromReal, const uint16_t botZone, const uint16_t partyZone) -> bool
{
    if (pinned == 0 || fromReal)
    {
        return false;
    }
    return !(botZone == pinned && partyZone == pinned);
}

// One check's summary: zones planned (not remote), zones short of a floor, sends. Party floors only with BOT_PARTIES.
struct CheckSummary
{
    int zones{};
    int shortZones{};
};

inline auto summarize(const std::vector<Floor>& floors, const std::vector<ZoneHave>& have, const bool botParties) -> CheckSummary
{
    CheckSummary out;
    for (const auto& row : have)
    {
        if (row.remote)
        {
            continue;
        }
        for (const auto& floor : floors)
        {
            if (floor.zone != row.zone)
            {
                continue;
            }
            ++out.zones;
            const bool soloShort  = row.solo < static_cast<int>(floor.solo);
            const bool partyShort = botParties && row.parties < static_cast<int>(floor.party);
            if (soloShort || partyShort)
            {
                ++out.shortZones;
            }
            break;
        }
    }
    return out;
}

enum class RouteGate : uint8_t
{
    Go,
    Refused,
    Cold,
};

// The live route check before a walk. A closed trip (hopHeld) is refused before any search, so it costs no
// budget. An uncached on-foot search needs one unit of the check's budget; only then does withinCap() run.
template <class WithinCap>
auto routeGate(const bool cached, const bool hopHeld, int& budget, WithinCap&& withinCap) -> RouteGate
{
    if (hopHeld)
    {
        return RouteGate::Refused;
    }
    if (!cached)
    {
        if (budget <= 0)
        {
            return RouteGate::Cold;
        }
        --budget;
    }
    return withinCap() ? RouteGate::Go : RouteGate::Refused;
}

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
    bool     leaving{};       // logging out
    bool     citizen{};
    bool     cohort{};        // any cohort bot (cohort != 0). The tally does not count them, so a send would never fill
    bool     coolingLeader{}; // ended a recruit lately (leaderCooling). Not a party pick: it would arrive and stay solo
    uint16_t held{};          // bit i: kFloors[i] refused or failed for this bot lately (ZoneHolds)
    bool     invited{};       // S415 R1: a pending party invite, or named on a bot leader's invite list. Never sent
};

// What the bot is doing, from the flags the server reads. busy is every other trip, fight or state that is not idle.
// starterWalk, bagSeek and egFarm are their own flags: the idle checks in think treat each as busy.
struct PostIn
{
    bool busy{};
    bool starterWalk{};
    bool bagSeek{};
    bool egFarm{};
    bool seeking{};
    bool justLogged{};
    bool inCity{};
    bool occupied{}; // a real player is in this zone
};

inline auto postFor(const PostIn& in) -> Post
{
    if (in.busy || in.starterWalk || in.bagSeek || in.egFarm)
    {
        return Post::Other;
    }
    if (in.seeking)
    {
        return Post::Seeking;
    }
    if (in.justLogged)
    {
        return Post::JustLogged;
    }
    if (!in.inCity && !in.occupied)
    {
        return Post::StandIdle;
    }
    return Post::Idle;
}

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
    int               hopMinutes{ 30 };
    int               cap{ kAssignCap };
    std::string_view  floorOverride{};
    bool              noJugnerParty{ false }; // NO_JUGNER_PARTY_CAMPS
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
inline auto eligible(const BotFact& bot, const Floor& floor) -> bool
{
    if (!bot.online || bot.partied || bot.realParty || bot.withPlayer || bot.mission || bot.errand || bot.shop || bot.crowdHeld)
    {
        return false;
    }
    // Picked by a leader already (the send-then-invite race): the invite would pull the fill away on arrival.
    if (bot.invited)
    {
        return false;
    }
    if (bot.leaving || bot.citizen || bot.cohort)
    {
        return false;
    }
    // A party meet is never taken, wherever the bot stands.
    if (bot.onMeet)
    {
        return false;
    }
    // This bot was refused for this zone lately, or its walk there failed.
    if ((bot.held & floorBit(floor.zone)) != 0)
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
    const auto floors = floorTable(in.floorOverride, in.noJugnerParty);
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
        if (!known || have.remote || have.shut)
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
                if (used[b] != 0 || !eligible(in.bots[b], floor))
                {
                    continue;
                }
                if (wantParty && in.bots[b].coolingLeader)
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
                // No party pick (cooling leaders are not one). The solo floor can still take a bot.
                if (wantParty)
                {
                    need.partyShort = 0;
                    continue;
                }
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

// What arming one row did. Bot: this bot can't go there (route, its own claim, cold search, no place to stand
// at its level); the bot is held for that zone for the rest of the call. Zone: nobody can go there now (every
// built spot taken, a party camping, the zone not running on this map); the zone is closed for that kind of
// send for the rest of the call, no bot held.
enum class ArmResult : uint8_t
{
    Sent,
    Bot,
    Zone,
};

inline auto armResult(const bool sent) -> ArmResult
{
    return sent ? ArmResult::Sent : ArmResult::Bot;
}

inline auto armResult(const ArmResult result) -> ArmResult
{
    return result;
}

// A zone-wide refusal. A solo refusal closes the zone to solos (a party seed may still stand there);
// a party refusal is zone-wide only when nobody can stand there (zone not running here), so the zone is shut.
// A party seed refused for its own level is ArmResult::Bot and leaves the zone open to solos.
inline void closeZone(ZoneHave& zone, const bool party)
{
    if (party)
    {
        zone.shut = true;
    }
    else
    {
        zone.claimRefused = true;
    }
}

// presencePoint found no place to stand. The stand depends on the bot's level (the kCamps row for that level,
// else findCamps(level), which keeps only mobs near that level), so an unsuitable level - an L10 for a 1-10
// starter field, a floor with no kCamps row, a party row with no built spots - is that bot's refusal: it is
// held and the next bot is tried. Only a zone not running on this map is nobody's. Solo and party alike.
inline auto noPlaceResult(const bool zoneLoaded) -> ArmResult
{
    return zoneLoaded ? ArmResult::Bot : ArmResult::Zone;
}

inline auto zoneClosed(const ZoneHave& zone, const bool party) -> bool
{
    return zone.shut || zone.remote || (!party && zone.claimRefused);
}

// plan, then arm each row. A refused row marks that bot and zone (BotFact::held) for the rest of this call and
// the plan runs again with the sends still left, so one unsendable bot does not spend the zone's slot.
// A zone-wide refusal (ArmResult::Zone) closes the zone instead, so the next bots are not tried there.
// arm(row) returns bool (true: sent, false: Bot) or ArmResult. Returns the rows that were sent.
template <class Arm>
auto planSends(PlanIn in, Arm&& arm) -> std::vector<Assign>
{
    std::vector<Assign> sent;
    if (!in.enabled || in.cap <= 0 || in.bots == nullptr)
    {
        return sent;
    }
    std::vector<BotFact>  bots(in.bots, in.bots + in.botN);
    std::vector<ZoneHave> have;
    if (in.have != nullptr)
    {
        have.assign(in.have, in.have + in.haveN);
    }
    const int cap      = in.cap;
    int       attempts = 0;
    const int maxTries = cap * 3;
    for (int round = 0; round <= cap && static_cast<int>(sent.size()) < cap && attempts < maxTries; ++round)
    {
        in.bots  = bots.data();
        in.botN  = bots.size();
        in.have  = have.data();
        in.haveN = have.size();
        in.cap   = cap - static_cast<int>(sent.size());
        const auto rows = plan(in);
        if (rows.empty())
        {
            break;
        }
        bool refused = false;
        for (const auto& row : rows)
        {
            if (attempts >= maxTries)
            {
                break;
            }
            ++attempts;
            BotFact* fact = nullptr;
            for (auto& bot : bots)
            {
                if (bot.id == row.id)
                {
                    fact = &bot;
                    break;
                }
            }
            if (fact == nullptr)
            {
                continue;
            }
            ZoneHave* zoneRow = nullptr;
            for (auto& zone : have)
            {
                if (zone.zone == row.zone)
                {
                    zoneRow = &zone;
                    break;
                }
            }
            // An earlier row of this plan closed the zone. Re-plan without arming this bot there.
            if (zoneRow != nullptr && zoneClosed(*zoneRow, row.party))
            {
                --attempts;
                refused = true;
                continue;
            }
            const auto result = armResult(arm(row));
            if (result == ArmResult::Sent)
            {
                sent.push_back(row);
                fact->post = Post::Other;
                for (auto& zone : have)
                {
                    if (zone.zone == row.zone)
                    {
                        if (row.party)
                        {
                            ++zone.parties;
                        }
                        else
                        {
                            ++zone.solo;
                        }
                    }
                }
            }
            else if (result == ArmResult::Zone && zoneRow != nullptr)
            {
                closeZone(*zoneRow, row.party);
                refused = true;
            }
            else
            {
                fact->held = static_cast<uint16_t>(fact->held | floorBit(row.zone));
                refused    = true;
            }
        }
        if (!refused)
        {
            break;
        }
    }
    return sent;
}

// The order presenceArm keeps. Every refusal is asked first, then the camp claim, and only after both
// the bot's current activity is dropped. A refused send leaves the bot as it was.
// Ops: allowed(), claim(), dropCurrent(), begin(). Each returns bool except dropCurrent.
template <class Ops>
auto armSequence(Ops& ops) -> bool
{
    if (!ops.allowed())
    {
        return false;
    }
    if (!ops.claim())
    {
        return false;
    }
    ops.dropCurrent();
    return ops.begin();
}

// Where a CAMP_CHANCE login should stand. The bot is treated as just logged in, in its home city.
// Empty id when the switch is off or no under-floor zone fits.
inline auto loginPick(const uint8_t level, const uint8_t nation, const PlanIn& world, const bool coolingLeader = false, const uint16_t held = 0) -> Assign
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
    bot.coolingLeader = coolingLeader;
    bot.held          = held;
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
