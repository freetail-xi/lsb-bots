//
// A real player asks for help with a notorious monster. Hunt members in the zone
// (and, for a shout or yell, in a neighbouring zone) party up, walk to the
// placeholders, and fight the pop with them. HUNT_HELP false does none of this.
//

#include "bots.h"

#include "bot_harem_data.h"
#include "bot_hunt_scan.h"
#include "bot_order_help.h"
#include "bot_route.h"

#include "common/logging.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/packets/c2s/0x042_trophy_absence.h"
#include "map/utils/itemutils.h"
#include "map/party.h"
#include "map/spawn_slot.h"
#include "map/treasure_pool.h"
#include "map/utils/zoneutils.h"

#include <limits>
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <ranges>
#include <string>
#include <unordered_map>
#include <vector>

namespace bots
{

namespace
{

constexpr auto kHelpFor = std::chrono::minutes(90);
constexpr auto kSageFor = std::chrono::hours(2); // SG: a Sage leaves after 2 hours
constexpr float kTogether = 40.0f;
constexpr float kEngage  = 25.0f;

struct Target
{
    std::string name;
    uint16      zone{};
    uint32      nmId{};
    uint8       minLevel{};
    uint8       maxLevel{};
    uint8       bandLo{};
    uint8       bandHi{};
    bool        lottery{};
};

struct Help
{
    uint32            playerId{};
    std::string       playerName;
    std::string       nmName;
    uint16            zone{};
    uint32            nmId{};
    uint8             minLevel{};
    uint8             maxLevel{};
    uint8             bandLo{};
    uint8             bandHi{};
    bool              lottery{};
    bool              lead{};
    bool              spoken{};
    bool              paused{};
    bool              joined{};
    bool              fullSaid{};
    bool              popSaid{}; // the NM-is-up callout for this pop; cleared once it is gone
    bool              bye{};
    bool              sage{};   // SG: a Sage's row. It runs while SAGE_BOTS is on, whatever HUNT_HELP says
    bool              follow{}; // SG: walk with the player and fight their target (quest, mission, escort), no camp
    timer::time_point askedAt{};
    timer::time_point routeAfter{};
    uint32            brought[2]{};
    timer::time_point leftAt{};
    timer::time_point until{};
};

struct Pending
{
    uint32      playerId{};
    std::string playerName;
    uint8                kind{};
    uint16               zone{};
    std::string          line;
    std::vector<uint32>  heard;
};

std::unordered_map<uint32, Help>             gHelp;
std::unordered_map<uint32, Pending>          gPending;
std::unordered_map<std::string, timer::time_point> gSorry;
std::unordered_map<std::string, timer::time_point> gAskedModel;

// HH rows run under HUNT_HELP. A Sage's row runs under SAGE_BOTS.
auto helpOn(const Help& help) -> bool
{
    return help.sage ? sageBotsOn() : huntHelpOn();
}

auto fold(std::string_view text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
    {
        if (c == '_' || std::isspace(c))
        {
            if (!out.empty() && out.back() != ' ')
            {
                out.push_back(' ');
            }
            continue;
        }
        if (std::ispunct(c) && c != '\'')
        {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    while (!out.empty() && out.back() == ' ')
    {
        out.pop_back();
    }
    return out;
}

auto hasWord(const std::string& line, const std::string_view word) -> bool
{
    std::size_t at = 0;
    while ((at = line.find(word, at)) != std::string::npos)
    {
        const bool left  = at == 0 || line[at - 1] == ' ';
        const auto end   = at + word.size();
        const bool right = end == line.size() || line[end] == ' ';
        if (left && right)
        {
            return true;
        }
        at = end;
    }
    return false;
}

auto containsPhrase(const std::string& line, const std::string_view phrase) -> bool
{
    return line.find(phrase) != std::string::npos;
}

auto helpIntent(const std::string& line) -> bool
{
    static constexpr std::array<std::string_view, 16> keys = {
        "help farm",     "help me farm",      "help with",       "help me with",
        "help killing",  "help kill",         "help me kill",    "need help",
        "lf help",       "lfh",               "looking for help", "anyone help",
        "somebody help", "someone help",      "anybody help",    "help on",
    };
    return std::ranges::any_of(keys, [&](const std::string_view key) { return containsPhrase(line, key); });
}

// "help me find the guild" is not a camp. A kill or a farm in the same line still is.
auto notAHunt(const std::string& line) -> bool
{
    if (containsPhrase(line, "help me find") || containsPhrase(line, "help find"))
    {
        return true;
    }
    if (containsPhrase(line, "guild") && !containsPhrase(line, "kill") && !containsPhrase(line, "farm"))
    {
        return true;
    }
    return false;
}

auto saysThanks(const std::string& line) -> bool
{
    if (line == "ty" || line == "done" || line == "bye" || line == "goodbye" || line == "stop" || line == "thanks")
    {
        return true;
    }
    static constexpr std::array<std::string_view, 8> phrases = {
        "thank you", "thankyou", "all done", "thats it", "that's it", "were good", "we're good", "goodbye",
    };
    // "ok thanks", "thanks guys", "ty all", "thx": a thanks word anywhere ends the help. "done"/"bye"
    // stay whole-line only, so "done yet?" or "bye the way" don't.
    if (hasWord(line, "thanks") || hasWord(line, "thx") || hasWord(line, "ty") || hasWord(line, "tyvm") || hasWord(line, "thanx"))
    {
        return true;
    }
    return std::ranges::any_of(phrases, [&](const std::string_view phrase) { return hasWord(line, phrase); });
}

auto wantsHere(const std::string& line) -> bool
{
    // "this nm" / "this one" count; "help with this quest" or "this mission" is not an NM hunt.
    if (hasWord(line, "nm") || containsPhrase(line, "the nm") || hasWord(line, "notorious"))
    {
        return true;
    }
    return containsPhrase(line, "this one") || containsPhrase(line, "kill this") || containsPhrase(line, "farm this");
}

auto isSayKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_SAY || kind == MESSAGE_NS_SAY;
}

auto isShoutKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_SHOUT || kind == MESSAGE_NS_SHOUT || kind == MESSAGE_YELL;
}

auto isTellKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_TELL;
}

auto isPartyKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_PARTY || kind == MESSAGE_NS_PARTY;
}

auto eventPlace(const xi::ZoneId zone) -> bool
{
    return zone == xi::ZoneId::HallOfTheGods || zone == xi::ZoneId::RuaunGardens || zone == xi::ZoneId::TheShrineOfRuavitau ||
           zone == xi::ZoneId::Altaieu || zone == xi::ZoneId::GrandPalaceOfHuxzoi || zone == xi::ZoneId::TheGardenOfRuhmet ||
           dynamisZone(zone);
}

// Job ES owns the clock. Until that schedule says a duty is due, "now" is standing in one.
auto cohortEventNow(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    return eventPlace(PChar->getZone()) || PChar->isInEvent() || PChar->PBattlefield != nullptr;
}

auto huntMember(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (bot.citizen || bot.leaving)
    {
        return false;
    }
    if (haremOn() && bot.haremBot)
    {
        return true;
    }
    // Keystone, Yamato, Famiglia. A duty that is happening now keeps them.
    return endgameBot(bot) && !cohortEventNow(PChar);
}

auto spotReal(const position_t& pos) -> bool
{
    return pos.x != 0.0f || pos.z != 0.0f;
}

auto spotOf(const CMobEntity* mob) -> position_t
{
    if (mob == nullptr)
    {
        return {};
    }
    if (spotReal(mob->m_SpawnPoint))
    {
        return mob->m_SpawnPoint;
    }
    if (spotReal(mob->loc.p))
    {
        return mob->loc.p;
    }
    return {};
}

struct NmRow
{
    std::string     name;
    std::string     zoneName;
    const harem::Nm* nm{};
};

auto nmRows() -> const std::vector<NmRow>&
{
    static std::vector<NmRow> rows;
    if (rows.empty())
    {
        rows.reserve(harem::kNms.size());
        for (const auto& nm : harem::kNms)
        {
            rows.push_back(NmRow{ fold(nm.name), fold(nm.zoneName), &nm });
        }
    }
    return rows;
}

auto longestName(const std::string& line) -> const harem::Nm*
{
    const harem::Nm* best = nullptr;
    std::size_t      len  = 0;
    for (const auto& row : nmRows())
    {
        if (row.name.size() < 3 || row.name.size() <= len)
        {
            continue;
        }
        if (hasWord(line, row.name))
        {
            best = row.nm;
            len  = row.name.size();
        }
    }
    return best;
}

auto namedZone(const std::string& line) -> uint16
{
    uint16      zone = 0;
    std::size_t len  = 0;
    for (const auto& row : nmRows())
    {
        if (row.zoneName.size() < 4 || row.zoneName.size() <= len)
        {
            continue;
        }
        if (hasWord(line, row.zoneName))
        {
            zone = row.nm->zone;
            len  = row.zoneName.size();
        }
    }
    return zone;
}

auto liveMob(const CMobEntity* mob) -> bool
{
    return mob != nullptr && mob->PAI != nullptr && !mob->isDead() && mob->PAI->IsSpawned();
}

auto applyLive(Target& target) -> void
{
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(target.zone));
    if (zone == nullptr)
    {
        return;
    }
    const auto folded = fold(target.name);
    snapshotMobs(zone, [&](CMobEntity* mob)
    {
        if (mob == nullptr)
        {
            return;
        }
        const auto shown = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
        const auto script = fold(mob->getName());
        if (shown != folded && script != folded)
        {
            return;
        }
        target.nmId     = mob->id;
        target.minLevel = mob->m_minLevel;
        target.maxLevel = mob->m_maxLevel;
        if (const auto* slot = mob->GetSpawnSlot())
        {
            for (const auto& entry : slot->GetEntries())
            {
                if (entry.spawnChance > 0)
                {
                    target.lottery = true;
                }
            }
        }
    });
}

auto fromTable(const harem::Nm& nm) -> Target
{
    Target target;
    target.name     = nm.name;
    target.zone     = nm.zone;
    target.minLevel = nm.lo;
    target.maxLevel = nm.hi;
    target.bandLo   = nm.lo;
    target.bandHi   = nm.hi;
    target.lottery  = nm.kind == 0;
    applyLive(target);
    if (target.minLevel == 0)
    {
        target.minLevel = nm.lo;
    }
    return target;
}

auto nearestInZone(const CCharEntity* player, const uint16 zone) -> const harem::Nm*
{
    const harem::Nm* only    = nullptr;
    const harem::Nm* nearest = nullptr;
    float            dist    = 0.0f;
    int              count   = 0;
    const bool       here    = player != nullptr && player->loc.zone != nullptr && static_cast<uint16>(player->getZone()) == zone;
    auto*            field   = here ? zoneutils::GetZone(static_cast<xi::ZoneId>(zone)) : nullptr;
    for (const auto& row : nmRows())
    {
        if (row.nm->zone != zone)
        {
            continue;
        }
        ++count;
        only = row.nm;
        if (field == nullptr)
        {
            continue;
        }
        snapshotMobs(field, [&](CMobEntity* mob)
        {
            if (!liveMob(mob))
            {
                return;
            }
            const auto shown = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
            if (shown != row.name && fold(mob->getName()) != row.name)
            {
                return;
            }
            const float away = distance(player->loc.p, mob->loc.p);
            if (nearest == nullptr || away < dist)
            {
                nearest = row.nm;
                dist    = away;
            }
        });
    }
    if (count == 1)
    {
        return only;
    }
    return nearest != nullptr ? nearest : only;
}

struct Parsed
{
    std::optional<Target> target;
    std::string           ask;
};

auto ownerZone(const CCharEntity* player) -> uint16
{
    if (player == nullptr || player->loc.zone == nullptr)
    {
        return 0;
    }
    return static_cast<uint16>(player->getZone());
}

auto nmViews() -> const std::vector<HuntNmView>&
{
    static const auto views = []
    {
        std::vector<HuntNmView> out;
        out.reserve(harem::kNms.size());
        for (const auto& nm : harem::kNms)
        {
            out.push_back(HuntNmView{ nm.name, nm.zone });
        }
        return out;
    }();
    return views;
}

// HUNTHELP_FIX. The caller's switch check decides whether this result is used.
auto matchSpoken(const std::string& line, const CCharEntity* player) -> Parsed
{
    const auto hit = huntNmMatch(line, ownerZone(player), nmViews());
    if (hit.kind == HuntNmKind::Ask)
    {
        return Parsed{ std::nullopt, hit.ask };
    }
    if (hit.kind == HuntNmKind::One && hit.index >= 0 && static_cast<std::size_t>(hit.index) < harem::kNms.size())
    {
        return Parsed{ fromTable(harem::kNms[static_cast<std::size_t>(hit.index)]), {} };
    }
    return {};
}

auto parseTarget(const std::string& line, const CCharEntity* player) -> Parsed
{
    if (!helpIntent(line) || notAHunt(line))
    {
        return {};
    }
    if (huntHelpFixOn())
    {
        const auto spoken = matchSpoken(line, player);
        if (spoken.target.has_value() || !spoken.ask.empty())
        {
            return spoken;
        }
    }
    else if (const auto* named = longestName(line))
    {
        return Parsed{ fromTable(*named), {} };
    }
    const auto here = player != nullptr && player->loc.zone != nullptr ? static_cast<uint16>(player->getZone()) : uint16{ 0 };
    const auto said = namedZone(line);
    const auto zone = said != 0 ? said : here;
    if (wantsHere(line) && zone != 0)
    {
        if (player != nullptr && player->loc.zone != nullptr && static_cast<uint16>(player->getZone()) == zone)
        {
            if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob))
            {
                const auto shown = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
                for (const auto& row : nmRows())
                {
                    if (row.name == shown || fold(mob->getName()) == row.name)
                    {
                        return Parsed{ fromTable(*row.nm), {} };
                    }
                }
                if ((mob->m_Type & xi::MobType::Notorious) != xi::MobType::Normal)
                {
                    Target target;
                    target.name     = mob->packetName.empty() ? prettyName(mob->getName()) : prettyName(mob->packetName);
                    target.zone     = zone;
                    target.nmId     = mob->id;
                    target.minLevel = mob->m_minLevel;
                    target.maxLevel = mob->m_maxLevel;
                    target.bandLo   = mob->m_minLevel;
                    target.bandHi   = mob->m_maxLevel;
                    if (const auto* slot = mob->GetSpawnSlot())
                    {
                        for (const auto& entry : slot->GetEntries())
                        {
                            if (entry.spawnChance > 0)
                            {
                                target.lottery = true;
                            }
                        }
                    }
                    return Parsed{ std::move(target), {} };
                }
            }
        }
        if (const auto* nm = nearestInZone(player, zone))
        {
            return Parsed{ fromTable(*nm), {} };
        }
    }
    return {};
}

auto usefulLevel(const int level, const Target& target) -> bool
{
    if (level >= static_cast<int>(target.minLevel) && target.minLevel > 0)
    {
        return true;
    }
    return target.lottery && target.bandLo > 0 && level >= static_cast<int>(target.bandLo) && level <= static_cast<int>(target.bandHi);
}

auto touches(const xi::ZoneId from, const xi::ZoneId to) -> bool
{
    if (from == to || from == xi::ZoneId::Unknown || to == xi::ZoneId::Unknown)
    {
        return false;
    }
    const auto key = (static_cast<uint32>(from) << 16) | static_cast<uint32>(to);
    static std::unordered_map<uint32, bool> cache;
    if (const auto it = cache.find(key); it != cache.end())
    {
        return it->second;
    }
    bool yes = false;
    if (const auto reach = zoneReach(from, to); reach && reach->hops == 1)
    {
        yes = true;
    }
    cache.emplace(key, yes);
    return yes;
}

auto realInParty(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
        {
            return true;
        }
    }
    return false;
}

auto partyWith(const CCharEntity* PChar, const uint32 id) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || id == 0)
    {
        return false;
    }
    return std::ranges::any_of(PChar->PParty->members, [&](const CBattleEntity* member) { return member != nullptr && member->id == id; });
}

auto freeHelper(const Bot& bot, const CCharEntity* PChar, const Target& target, const xi::ZoneId playerZone, const bool wide, const bool told) -> bool
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar) || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (PChar->status != xi::Status::Normal || PChar->isInEvent() || PChar->PBattlefield != nullptr)
    {
        return false;
    }
    if (eventPlace(PChar->getZone()) || bot.mission || bot.hourglass)
    {
        return false;
    }
    if (realInParty(PChar))
    {
        return false;
    }
    if (PChar->PAI->IsEngaged())
    {
        if (const auto* current = PChar->GetBattleTarget(); current != nullptr && !current->isDead())
        {
            return false;
        }
    }
    if (!usefulLevel(static_cast<int>(PChar->GetMLevel()), target))
    {
        return false;
    }
    if (told)
    {
        return true;
    }
    if (PChar->getZone() == playerZone || PChar->getZone() == static_cast<xi::ZoneId>(target.zone))
    {
        return true;
    }
    return wide && (touches(playerZone, PChar->getZone()) || touches(static_cast<xi::ZoneId>(target.zone), PChar->getZone()));
}

auto helpingPlayer(const uint32 playerId) -> int
{
    int n = 0;
    for (const auto& [id, help] : gHelp)
    {
        (void)id;
        if (help.playerId == playerId)
        {
            ++n;
        }
    }
    return n;
}

auto speak(const Bot& bot, const CCharEntity* player, const uint8 kind, const std::string& text) -> void
{
    if (player == nullptr || text.empty())
    {
        return;
    }
    if (isSayKind(kind) && bot.entity() != nullptr && player->loc.zone != nullptr && bot.entity()->getZone() == player->getZone())
    {
        sayCanned(bot, text);
        return;
    }
    tell(bot, player->getName(), text);
}

// The lead follow helper for this player, or any follow helper, or 0.
auto huntFollowFor(const uint32 playerId) -> uint32
{
    if (!huntHelpFixOn() || playerId == 0)
    {
        return 0;
    }
    uint32 any = 0;
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId != playerId || !help.follow || !helpOn(help))
        {
            continue;
        }
        if (help.lead)
        {
            return id;
        }
        if (any == 0)
        {
            any = id;
        }
    }
    return any;
}

auto endHelp(Bot& bot, PacketSystem* packets, CCharEntity* PChar, const char* why) -> void
{
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end())
    {
        return;
    }
    const auto help = it->second;
    gHelp.erase(it);
    ShowInfoFmt("bots: {} stops helping {} ({})", bot.name, help.playerName, why);
    // The switch may already be off. A follow camp this bot leads or pulls still has to go.
    endFollowCamp(PChar != nullptr ? PChar->id : bot.charId);
    if (PChar != nullptr && packets != nullptr && PChar->PParty != nullptr && partyWith(PChar, help.playerId))
    {
        leaveParty(bot, *packets);
    }
    if (const auto at = std::ranges::find(bot.invites, help.playerName); at != bot.invites.end())
    {
        bot.invites.erase(at);
        noteInvitesChanged();
    }
    bot.focusTarget = 0;
}

auto sorryOnce(std::vector<Bot>& online, const CCharEntity* player, const uint8 kind, const std::string& text, const std::vector<uint32>& heard) -> void
{
    if (player == nullptr)
    {
        return;
    }
    const auto key = fmt::format("{}:{}", player->id, fold(text));
    const auto now = timer::now();
    if (const auto it = gSorry.find(key); it != gSorry.end() && now < it->second)
    {
        return;
    }
    if (gSorry.size() > 64)
    {
        std::erase_if(gSorry, [&](const auto& row) { return now >= row.second; });
    }
    Bot* pick = nullptr;
    for (auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (!huntMember(bot, PChar) || PChar == nullptr || PChar->PAI == nullptr || PChar->isDead())
        {
            continue;
        }
        if (PChar->loc.zone != nullptr && PChar->getZone() == player->getZone())
        {
            pick = &bot;
            break;
        }
        if (pick == nullptr && std::ranges::find(heard, bot.charId) != heard.end())
        {
            pick = &bot;
        }
    }
    if (pick == nullptr)
    {
        return;
    }
    gSorry[key] = now + std::chrono::minutes(30);
    speak(*pick, player, kind, "sorry, no one around");
    ShowInfoFmt("bots: {} tells {} no one can help", pick->name, player->getName());
}

auto startHelp(std::vector<Bot>& online, CCharEntity* player, const uint8 kind, const Target& target, const std::vector<uint32>& told) -> void
{
    if (player == nullptr || isPoolChar(player->id))
    {
        return;
    }
    if (helpingPlayer(player->id) > 0)
    {
        for (auto& [id, help] : gHelp)
        {
            if (help.playerId != player->id)
            {
                continue;
            }
            // Same name, already on the NM path: nothing to change. A follow row of that name still switches.
            if (help.nmName == target.name && !(huntHelpFixOn() && help.follow))
            {
                continue;
            }
            const bool wasFollow = help.follow;
            help.nmName   = target.name;
            help.zone     = target.zone;
            help.nmId     = target.nmId;
            help.minLevel = target.minLevel;
            help.maxLevel = target.maxLevel;
            help.bandLo   = target.bandLo;
            help.bandHi   = target.bandHi;
            help.lottery  = target.lottery;
            help.follow   = false;
            help.until    = timer::now() + (help.sage ? kSageFor : kHelpFor);
            if (wasFollow && huntHelpFixOn())
            {
                const auto who = std::ranges::find(online, id, &Bot::charId);
                if (who != online.end())
                {
                    ShowInfoFmt("bots: {} now camps {} for {}", who->name, help.nmName, help.playerName);
                    if (auto* PHelper = who->entity(); PHelper != nullptr && PHelper->PParty != nullptr)
                    {
                        if (auto* leader = PHelper->PParty->GetLeader(); leader != nullptr && followCampLeashed(leader))
                        {
                            breakCamp(leader);
                        }
                    }
                }
            }
        }
        return;
    }

    const bool wide = isShoutKind(kind);
    struct Cand
    {
        Bot* bot{};
        int  rank{ 9 };
        int  side{ 1 };
        int  gap{ 99 };
    };
    std::vector<Cand> cands;
    for (auto& bot : online)
    {
        if (gHelp.contains(bot.charId))
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr || !huntMember(bot, PChar))
        {
            continue;
        }
        const bool wasTold = std::ranges::find(told, bot.charId) != told.end();
        const bool near    = PChar->loc.zone != nullptr && (PChar->getZone() == player->getZone() || PChar->getZone() == static_cast<xi::ZoneId>(target.zone));
        // A say is only the bots who heard it. A shout also takes a neighbour. A tell also takes the zone.
        if (!wasTold && !wide && !(isTellKind(kind) && near))
        {
            continue;
        }
        if (!freeHelper(bot, PChar, target, player->getZone(), wide, wasTold && isTellKind(kind)))
        {
            continue;
        }
        Cand cand;
        cand.bot  = &bot;
        cand.side = bot.haremBot ? 0 : 1;
        cand.gap  = std::abs(static_cast<int>(PChar->GetMLevel()) - static_cast<int>(target.minLevel));
        if (PChar->getZone() == player->getZone() || PChar->getZone() == static_cast<xi::ZoneId>(target.zone))
        {
            cand.rank = 0;
        }
        else if (wasTold)
        {
            cand.rank = 1;
        }
        else
        {
            cand.rank = 2;
        }
        cands.push_back(cand);
    }
    std::ranges::sort(cands, [](const Cand& a, const Cand& b)
    {
        if (a.rank != b.rank)
        {
            return a.rank < b.rank;
        }
        if (a.side != b.side)
        {
            return a.side < b.side;
        }
        return a.gap < b.gap;
    });
    if (cands.empty())
    {
        return;
    }
    // One city group per help: a pool bot declines a party invite from another group's bot, and a helper
    // left outside the party would stand at the camp and never fight.
    {
        const auto group = botCohort(*cands.front().bot);
        std::erase_if(cands, [&](const Cand& cand) { return botCohort(*cand.bot) != group; });
    }
    if (cands.size() > 3)
    {
        cands.resize(3);
    }

    const bool invite = player->PParty == nullptr && !invitesRefused(player->id);
    const auto line   = invite ? fmt::format("I can help with {}, inviting you", target.name)
                               : fmt::format("I can help with {}, on my way", target.name);
    bool       first  = true;
    for (const auto& cand : cands)
    {
        Help help;
        help.playerId   = player->id;
        help.playerName = player->getName();
        help.nmName     = target.name;
        help.zone       = target.zone;
        help.nmId       = target.nmId;
        help.minLevel   = target.minLevel;
        help.maxLevel   = target.maxLevel;
        help.bandLo     = target.bandLo;
        help.bandHi     = target.bandHi;
        help.lottery    = target.lottery;
        help.lead       = first;
        help.until      = timer::now() + kHelpFor;
        if (first)
        {
            speak(*cand.bot, player, kind, line);
            help.spoken = true;
            first       = false;
        }
        ShowInfoFmt("bots: {} helps {} with {}", cand.bot->name, help.playerName, help.nmName);
        gHelp.emplace(cand.bot->charId, std::move(help));
    }
}

// True when a model question was queued. A repeat inside the quiet window, or a full queue, is false.
auto tryModel(const Bot& bot, CCharEntity* player, const uint8 kind, const std::string& text, const std::string& folded, const std::vector<uint32>& heard) -> bool
{
    if (player == nullptr || !helpIntent(folded) || notAHunt(folded))
    {
        return false;
    }
    const auto key = fmt::format("{}:{}", player->id, folded);
    const auto now = timer::now();
    if (const auto it = gAskedModel.find(key); it != gAskedModel.end() && now < it->second)
    {
        return false;
    }
    if (gAskedModel.size() > 64)
    {
        std::erase_if(gAskedModel, [&](const auto& row) { return now >= row.second; });
    }
    const auto stamp = askHuntParse(bot, text);
    if (stamp == 0)
    {
        return false;
    }
    gAskedModel[key] = now + std::chrono::minutes(10);
    Pending pending;
    pending.playerId   = player->id;
    pending.playerName = player->getName();
    pending.kind       = kind;
    pending.zone       = player->loc.zone != nullptr ? static_cast<uint16>(player->getZone()) : 0;
    pending.line       = text;
    pending.heard      = heard;
    gPending.emplace(stamp, std::move(pending));
    return true;
}

auto withCaller(const CCharEntity* who, const CCharEntity* caller) -> bool
{
    if (who == nullptr || caller == nullptr)
    {
        return false;
    }
    if (who->id == caller->id)
    {
        return true;
    }
    return caller->PParty != nullptr && who->PParty == caller->PParty;
}

auto otherCamper(const CCharEntity* self, const CMobEntity* mob, const CCharEntity* caller) -> bool
{
    if (self == nullptr || mob == nullptr || self->loc.zone == nullptr)
    {
        return false;
    }
    auto* zone = zoneutils::GetZone(self->getZone());
    if (zone == nullptr)
    {
        return false;
    }
    const float leeway = std::max(15.0f, static_cast<float>(settingOr<uint32>("bots.PLAYER_LEEWAY", 40)));
    for (const auto id : realPlayerIds(self->getZone()))
    {
        auto* other = zone->GetCharByID(id);
        if (other == nullptr || other->inMogHouse() || withCaller(other, caller) || other == self)
        {
            continue;
        }
        const bool claimed = mob->m_OwnerID.isSet() && mob->m_OwnerID.UniqueNo == other->id;
        const bool fighting = other->PAI != nullptr &&
                              ((other->PAI->IsEngaged() && other->GetBattleTarget() == mob) ||
                               (mob->PAI != nullptr && mob->PAI->IsEngaged() && mob->GetBattleTarget() == other));
        if (claimed || fighting)
        {
            return true;
        }
        if (distance(mob->loc.p, other->loc.p) < leeway)
        {
            return true;
        }
    }
    return false;
}

struct Camp
{
    position_t pos{};
    uint32     fight{};
    bool       have{};
    bool       blocked{};
    bool       nm{};       // camp.fight is the NM itself
    float      fightAway{}; // camp.fight's distance from the player
};

// Two helpers on one NM camp: the lead stays by the player and takes what spawns within this of them; the
// other takes the placeholders further out (owner idea, 2026-11-29).
constexpr float kGuardNear = 15.0f;

auto survey(const Help& help, const CCharEntity* self, const CCharEntity* caller, const float minAway = 0.0f) -> Camp
{
    Camp camp;
    uint32     farFight = 0;
    float      farDist  = std::numeric_limits<float>::max();
    position_t farPos{};
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(help.zone));
    if (zone == nullptr)
    {
        return camp;
    }
    const auto folded = fold(help.nmName);
    std::vector<std::string> names;
    names.push_back(folded);
    for (const auto& row : nmRows())
    {
        if (row.name != folded || row.nm->placeholders == nullptr)
        {
            continue;
        }
        std::string holder;
        const auto push = [&]()
        {
            const auto token = fold(holder);
            if (!token.empty())
            {
                names.push_back(token);
            }
            holder.clear();
        };
        for (const char c : std::string(row.nm->placeholders))
        {
            if (c == ',')
            {
                push();
            }
            else
            {
                holder.push_back(c);
            }
        }
        push();
        break;
    }

    const auto named = [&](const CMobEntity* mob) -> bool
    {
        const auto shown  = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
        const auto script = fold(mob->getName());
        return std::ranges::find(names, shown) != names.end() || std::ranges::find(names, script) != names.end();
    };

    // A placeholder near the player, not the first in the zone list: helpers camp where the player is.
    float      fightDist = std::numeric_limits<float>::max();
    bool       fightNm   = false;
    snapshotMobs(zone, [&](CMobEntity* mob)
    {
        if (mob == nullptr || !named(mob))
        {
            return;
        }
        const auto at = spotOf(mob);
        if (!camp.have && spotReal(at))
        {
            camp.pos  = at;
            camp.have = true;
        }
        if (!liveMob(mob))
        {
            return;
        }
        const bool isNm = fold(mob->packetName.empty() ? mob->getName() : mob->packetName) == folded || fold(mob->getName()) == folded;
        if (isNm && spotReal(mob->loc.p))
        {
            camp.pos  = mob->loc.p;
            camp.have = true;
        }
        const bool blocked = otherCamper(self, mob, caller);
        if (blocked)
        {
            if (camp.fight == 0)
            {
                camp.blocked = true;
            }
            return;
        }
        const float away = caller != nullptr && caller->loc.zone != nullptr ? distance(caller->loc.p, mob->loc.p) : 0.0f;
        if (!isNm && minAway > 0.0f && away >= minAway && away < farDist && spotReal(mob->loc.p))
        {
            farFight = mob->id;
            farDist  = away;
            farPos   = mob->loc.p;
        }
        // The NM always wins; among placeholders, the one nearest the player.
        if (isNm || (!fightNm && (camp.fight == 0 || away < fightDist)))
        {
            camp.fight     = mob->id;
            camp.blocked   = false;
            camp.nm        = camp.nm || isNm;
            camp.fightAway = away;
            fightDist      = away;
            fightNm        = fightNm || isNm;
            if (spotReal(mob->loc.p))
            {
                camp.pos  = mob->loc.p;
                camp.have = true;
            }
        }
    });
    // The far helper: the nearest placeholder past the guard's ring, when there is one. The NM still wins.
    if (minAway > 0.0f && !camp.nm && farFight != 0)
    {
        camp.fight     = farFight;
        camp.fightAway = farDist;
        camp.pos       = farPos;
        camp.have      = true;
        camp.blocked   = false;
    }
    return camp;
}

// SG: a quest, a mission, or an escort. Walk with the player and fight what they fight; no camp, no NPC trade.
auto followHelp(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* player, Help& help, const bool together, const timer::time_point tick) -> void
{
    if (player->loc.zone == nullptr || PChar->loc.zone == nullptr || charZoning(player))
    {
        return;
    }
    const bool here = player->getZone() == PChar->getZone();
    if (together && here && player->PAI != nullptr && player->PAI->IsEngaged())
    {
        if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob) && !otherCamper(PChar, mob, player))
        {
            bot.focusTarget = mob->id;
            return;
        }
    }
    if (!here)
    {
        if (help.routeAfter != timer::time_point{} && timer::now() < help.routeAfter)
        {
            return;
        }
        if (routeToZone(PChar, player->getZone(), tick, "hunt help", &bot, &packets, player->loc.p) == RouteMove::Failed)
        {
            help.routeAfter = timer::now() + std::chrono::seconds(60);
        }
        return;
    }
    if (routeNamed(PChar->id, "hunt help"))
    {
        endRoute(PChar->id);
    }
    bot.focusTarget = 0;
    if (distance(PChar->loc.p, player->loc.p) > 8.0f)
    {
        walkTo(PChar, player->loc.p, 5.0f, timer::now(), "hunt help", &bot, &packets);
    }
}

// SG: HH's free test without the zone and level parts. A Sage answers the shell from anywhere.
auto sageFree(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (bot.leaving || PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar) || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (PChar->status != xi::Status::Normal || PChar->isInEvent() || PChar->PBattlefield != nullptr)
    {
        return false;
    }
    if (eventPlace(PChar->getZone()) || bot.mission || bot.hourglass || realInParty(PChar))
    {
        return false;
    }
    if (PChar->PAI->IsEngaged())
    {
        if (const auto* current = PChar->GetBattleTarget(); current != nullptr && !current->isDead())
        {
            return false;
        }
    }
    return true;
}

} // namespace

auto huntFold(const std::string_view text) -> std::string
{
    return fold(text);
}

auto huntAsk(const std::string& folded) -> bool
{
    return helpIntent(folded) && !notAHunt(folded);
}

auto huntThanks(const std::string& folded) -> bool
{
    return saysThanks(folded);
}

auto sageOffer(std::vector<Bot>& online, CCharEntity* player, const std::string& folded, const std::vector<uint32>& sages, const bool follow,
               const std::string& what) -> SageOffer
{
    SageOffer offer;
    if (player == nullptr || isPoolChar(player->id) || player->loc.zone == nullptr)
    {
        return offer;
    }
    if (helpingPlayer(player->id) > 0)
    {
        offer.already = true;
        return offer;
    }

    // An NM goes through HH's parser: its name table, "this nm", the speaker's target. Anything else walks with them.
    Target target;
    bool   nm = false;
    if (!follow)
    {
        const auto parsed = parseTarget(std::string("help with ") + folded, player);
        if (!parsed.ask.empty())
        {
            offer.ask = parsed.ask;
            return offer;
        }
        if (parsed.target.has_value())
        {
            target = *parsed.target;
            nm     = true;
        }
    }
    if (!nm)
    {
        target      = Target{};
        target.name = what;
        target.zone = static_cast<uint16>(player->getZone());
    }
    offer.what = target.name;

    // An NM needs only the NM's level (owner, Dec 1): a Sage helps with any fight its level can carry.
    // A quest, mission or escort still needs the player's level.
    const int need = nm ? static_cast<int>(target.minLevel) : static_cast<int>(player->GetMLevel());
    struct Cand
    {
        Bot* bot{};
        int  rank{};
        int  level{};
    };
    std::vector<Cand> cands;
    Bot*              low = nullptr;
    for (auto& bot : online)
    {
        if (std::ranges::find(sages, bot.charId) == sages.end() || !sageBot(bot) || gHelp.contains(bot.charId))
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (!sageFree(bot, PChar))
        {
            continue;
        }
        const int level = static_cast<int>(PChar->GetMLevel());
        if (level < need)
        {
            if (low == nullptr)
            {
                low = &bot;
            }
            continue;
        }
        Cand cand;
        cand.bot   = &bot;
        cand.level = level;
        cand.rank  = PChar->getZone() == player->getZone() ? 0 : PChar->getZone() == static_cast<xi::ZoneId>(target.zone) ? 1 : 2;
        cands.push_back(cand);
    }
    if (cands.empty())
    {
        offer.lead   = low;
        offer.tooLow = low != nullptr;
        return offer;
    }
    std::ranges::sort(cands, [](const Cand& a, const Cand& b)
    {
        if (a.rank != b.rank)
        {
            return a.rank < b.rank;
        }
        return a.level > b.level;
    });
    // At most two Sages on one player's request.
    if (cands.size() > 2)
    {
        cands.resize(2);
    }

    offer.invite = player->PParty == nullptr && !invitesRefused(player->id);
    bool first   = true;
    for (const auto& cand : cands)
    {
        Help help;
        help.playerId   = player->id;
        help.playerName = player->getName();
        help.nmName     = target.name;
        help.zone       = target.zone;
        help.nmId       = target.nmId;
        help.minLevel   = target.minLevel;
        help.maxLevel   = target.maxLevel;
        help.bandLo     = target.bandLo;
        help.bandHi     = target.bandHi;
        help.lottery    = target.lottery;
        help.lead       = first;
        help.spoken     = first; // the caller says the first line on the channel that asked
        help.sage       = true;
        help.follow     = !nm;
        help.until      = timer::now() + kSageFor;
        if (first)
        {
            offer.lead = cand.bot;
            first      = false;
        }
        ShowInfoFmt("bots: sage {} helps {} with {}", cand.bot->name, help.playerName, help.nmName);
        gHelp.emplace(cand.bot->charId, std::move(help));
    }
    offer.taken = true;
    return offer;
}

auto thankHelpers(std::vector<Bot>& online, CCharEntity* player, const uint8 kind) -> bool
{
    if (player == nullptr)
    {
        return false;
    }
    std::vector<uint32> ids;
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId == player->id)
        {
            ids.push_back(id);
        }
    }
    for (const auto id : ids)
    {
        const auto bot = std::ranges::find(online, id, &Bot::charId);
        if (bot == online.end())
        {
            endFollowCamp(id);
            gHelp.erase(id);
            continue;
        }
        auto* PChar = bot->entity();
        if (PChar != nullptr && PChar->PParty != nullptr && partyWith(PChar, player->id))
        {
            Help leftover = gHelp[id];
            leftover.until  = timer::now();
            leftover.joined = true;
            leftover.bye    = true;
            leftover.lead   = false;
            gHelp[id]       = std::move(leftover);
            endFollowCamp(id);
        }
        else
        {
            if (gHelp[id].spoken)
            {
                speak(*bot, player, kind, "goodbye");
            }
            ShowInfoFmt("bots: {} stops helping {} (thanks)", bot->name, player->getName());
            endFollowCamp(id);
            gHelp.erase(id);
        }
    }
    return !ids.empty();
}

void forgetOfflineHelpers(const std::vector<Bot>& online)
{
    std::vector<uint32> gone;
    for (const auto& [id, help] : gHelp)
    {
        (void)help;
        if (std::ranges::find(online, id, &Bot::charId) == online.end())
        {
            gone.push_back(id);
        }
    }
    for (const auto id : gone)
    {
        endFollowCamp(id);
        gHelp.erase(id);
    }
}

void askWhichNm(std::vector<Bot>& online, CCharEntity* player, const uint8 kind, const std::vector<uint32>& heard, const std::string& ask)
{
    if (player == nullptr || ask.empty())
    {
        return;
    }
    Bot* who = nullptr;
    for (const auto id : heard)
    {
        const auto it = std::ranges::find(online, id, &Bot::charId);
        if (it != online.end())
        {
            who = &*it;
            break;
        }
    }
    if (who == nullptr)
    {
        const auto it = std::ranges::find(online, huntFollowFor(player->id), &Bot::charId);
        if (it != online.end())
        {
            who = &*it;
        }
    }
    if (who == nullptr)
    {
        return;
    }
    if (partyWith(who->entity(), player->id))
    {
        partySay(*who, ask);
    }
    else
    {
        speak(*who, player, kind, ask);
    }
    ShowInfoFmt("bots: {} asks {} which nm ({})", who->name, player->getName(), ask);
}

// Help or a camp, and not a guild errand. Ordinary party chat does not switch a follow helper onto an NM.
auto followNmIntent(const std::string& line) -> bool
{
    if (notAHunt(line))
    {
        return false;
    }
    if (helpIntent(line))
    {
        return true;
    }
    return hasWord(line, "camp") || hasWord(line, "camping") || hasWord(line, "camps") || hasWord(line, "nm") || hasWord(line, "notorious");
}

// A follow helper's party line that names an NM, and asks for that camp, switches onto it.
// The line is taken only when the switch happens. A question, or ordinary chat, stays for the brain.
void noteFollowNm(std::vector<Bot>& online)
{
    std::vector<uint32> helpers;
    for (const auto& [id, help] : gHelp)
    {
        if (help.follow && helpOn(help))
        {
            helpers.push_back(id);
        }
    }
    if (helpers.empty())
    {
        return;
    }
    struct Row
    {
        uint8       kind{};
        std::string from;
        std::string text;
    };
    std::vector<Row>         rows;
    std::vector<std::string> seen;
    for (const auto id : helpers)
    {
        const auto bot = std::ranges::find(online, id, &Bot::charId);
        if (bot == online.end())
        {
            continue;
        }
        for (const auto& heard : bot->heard)
        {
            if (!isPartyKind(heard.kind) || heard.from.empty())
            {
                continue;
            }
            const auto key = heard.from + "|" + heard.text;
            if (std::ranges::find(seen, key) != seen.end())
            {
                continue;
            }
            seen.push_back(key);
            rows.push_back(Row{ heard.kind, heard.from, heard.text });
        }
    }
    std::vector<std::string> taken;
    for (const auto& row : rows)
    {
        auto* player = zoneutils::GetCharByName(row.from);
        if (player == nullptr || isPoolChar(player->id) || player->loc.zone == nullptr || huntFollowFor(player->id) == 0)
        {
            continue;
        }
        const auto folded = fold(row.text);
        if (huntThanks(folded) || !followNmIntent(folded))
        {
            continue;
        }
        const auto spoken = matchSpoken(row.text, player);
        if (!spoken.ask.empty())
        {
            askWhichNm(online, player, row.kind, {}, spoken.ask);
            continue;
        }
        if (!spoken.target.has_value())
        {
            continue;
        }
        startHelp(online, player, row.kind, *spoken.target, {});
        // followNmTakesHeard: a switch takes the line. The "which NM?" ask above leaves it in heard.
        taken.push_back(row.from + "|" + row.text);
    }
    if (taken.empty())
    {
        return;
    }
    for (auto& bot : online)
    {
        std::erase_if(bot.heard, [&](const Heard& heard)
        {
            return std::ranges::find(taken, heard.from + "|" + heard.text) != taken.end();
        });
    }
}

void noteHuntChat(std::vector<Bot>& online)
{
    if (huntHelpFixOn())
    {
        noteFollowNm(online);
    }
    if (!huntHelpOn())
    {
        gPending.clear();
        return;
    }

    forgetOfflineHelpers(online);

    for (const auto& [stamp, text] : takeHuntParses())
    {
        const auto pending = gPending.find(stamp);
        if (pending == gPending.end())
        {
            continue;
        }
        const auto saved = pending->second;
        gPending.erase(pending);
        const auto folded = fold(text);
        if (folded.empty() || folded == "none")
        {
            continue;
        }
        auto* player = zoneutils::GetChar(saved.playerId);
        if (player == nullptr || isPoolChar(player->id))
        {
            continue;
        }
        const auto parsed = parseTarget(fold(std::string("help farm ") + text), player);
        if (!parsed.ask.empty())
        {
            askWhichNm(online, player, saved.kind, saved.heard, parsed.ask);
        }
        else if (parsed.target.has_value())
        {
            startHelp(online, player, saved.kind, *parsed.target, saved.heard);
        }
    }

    struct Line
    {
        uint8                kind{};
        std::string          from;
        std::string          text;
        std::vector<uint32>  heard;
    };
    std::unordered_map<std::string, Line> lines;
    for (auto& bot : online)
    {
        for (const auto& heard : bot.heard)
        {
            if (heard.from.empty() || heard.from == bot.name)
            {
                continue;
            }
            const bool channel = isSayKind(heard.kind) || isShoutKind(heard.kind) || isTellKind(heard.kind) || isPartyKind(heard.kind);
            if (!channel)
            {
                continue;
            }
            const auto key = fmt::format("{}|{}|{}", heard.kind, heard.from, heard.text);
            auto&      row = lines[key];
            if (row.text.empty())
            {
                row.kind = heard.kind;
                row.from = heard.from;
                row.text = heard.text;
            }
            row.heard.push_back(bot.charId);
        }
    }

    std::vector<std::string> taken;
    for (const auto& [key, row] : lines)
    {
        auto* player = zoneutils::GetCharByName(row.from);
        if (player == nullptr || isPoolChar(player->id) || player->loc.zone == nullptr)
        {
            continue;
        }
        const auto folded = fold(row.text);
        if (helpingPlayer(player->id) > 0 && saysThanks(folded))
        {
            thankHelpers(online, player, row.kind);
            taken.push_back(key);
            continue;
        }
        // Party "help me" stays an attack for planOrder. A hunt or quest request is handled here
        // first (handleChat calls noteHuntChat before planOrder). Taken lines are pulled off heard.
        if (isPartyKind(row.kind) && !orderHelpRequest(folded))
        {
            continue;
        }
        const auto parsed = parseTarget(folded, player);
        if (!parsed.ask.empty())
        {
            askWhichNm(online, player, row.kind, row.heard, parsed.ask);
            taken.push_back(key);
            continue;
        }
        if (parsed.target.has_value())
        {
            startHelp(online, player, row.kind, *parsed.target, row.heard);
            if (helpingPlayer(player->id) == 0)
            {
                sorryOnce(online, player, row.kind, row.text, row.heard);
            }
            taken.push_back(key);
            continue;
        }
        // A request with no parsed target may still be a hunt the model can name. Party chat is
        // also parsed by planOrder, so the line is taken after the model ask and is not answered twice.
        // An attack plea ("help me kill it") is not a request and does not open that ask.
        // Only party lines pass through orderHelpRequest: say, shout and tell help asks go to the model as before.
        if ((!isPartyKind(row.kind) || orderHelpRequest(folded)) && helpIntent(folded) && !notAHunt(folded) && !row.heard.empty())
        {
            if (const auto bot = std::ranges::find(online, row.heard.front(), &Bot::charId); bot != online.end())
            {
                // Party chat is parsed again by planOrder. Take the line only once the model
                // was actually asked, so a full queue does not swallow it with no reply.
                if (tryModel(*bot, player, row.kind, row.text, folded, row.heard) && isPartyKind(row.kind))
                {
                    taken.push_back(key);
                }
            }
        }
    }

    if (taken.empty())
    {
        return;
    }
    for (auto& bot : online)
    {
        std::erase_if(bot.heard, [&](const Heard& heard)
        {
            const auto key = fmt::format("{}|{}|{}", heard.kind, heard.from, heard.text);
            return std::ranges::find(taken, key) != taken.end();
        });
    }
}

auto huntHelpActive(const uint32 charId) -> bool
{
    const auto it = gHelp.find(charId);
    return it != gHelp.end() && helpOn(it->second);
}

auto huntHelpRow(const uint32 charId) -> std::optional<HuntHelpRow>
{
    const auto it = gHelp.find(charId);
    if (it == gHelp.end() || !helpOn(it->second))
    {
        return std::nullopt;
    }
    HuntHelpRow row;
    row.player = it->second.playerName;
    row.what   = it->second.nmName;
    return row;
}

auto sageHelping(const uint32 charId) -> bool
{
    const auto it = gHelp.find(charId);
    return it != gHelp.end() && it->second.sage;
}

void huntHelpSteer(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end())
    {
        return;
    }
    if (!helpOn(it->second))
    {
        endHelp(bot, &packets, PChar, "switch off");
        return;
    }
    auto& help = it->second;
    if (PChar == nullptr || PChar->PAI == nullptr)
    {
        return;
    }
    auto* player = zoneutils::GetChar(help.playerId);
    if (player == nullptr || isPoolChar(player->id))
    {
        endHelp(bot, &packets, PChar, "player left");
        return;
    }
    // isDead() is also true while status is Disappear, which is a zone change. HP is the death.
    // Switch off leaves the row, as before this check existed.
    if (huntHelpFixOn() && (player->PAI == nullptr || player->health.hp <= 0))
    {
        endHelp(bot, &packets, PChar, "player died");
        return;
    }
    if (timer::now() >= help.until)
    {
        if (help.spoken)
        {
            speak(bot, player, MESSAGE_TELL, "goodbye");
        }
        endHelp(bot, &packets, PChar, help.bye ? "thanks" : "time");
        return;
    }
    if (PChar->isDead() || charZoning(PChar) || PChar->status == xi::Status::Disappear)
    {
        return;
    }

    const bool together = partyWith(PChar, player->id);
    if (together)
    {
        help.joined = true;
    }
    else if (help.joined)
    {
        if (help.spoken)
        {
            speak(bot, player, MESSAGE_TELL, "goodbye");
        }
        endHelp(bot, &packets, PChar, "left the party");
        return;
    }

    if (!help.paused)
    {
        endRoute(PChar->id);
        help.paused = true;
    }
    pauseForHunt(bot, packets, PChar, timer::now());

    if (!together && realInParty(PChar))
    {
        endHelp(bot, &packets, PChar, "with another player");
        return;
    }

    if (!together)
    {
        const bool full = player->PParty != nullptr && (player->PParty->IsFull() || player->PParty->members.size() >= 6);
        if (full)
        {
            if (help.lead && !help.fullSaid)
            {
                speak(bot, player, MESSAGE_TELL, "your party is full");
                help.fullSaid = true;
            }
            endHelp(bot, &packets, PChar, "party full");
            return;
        }
        // S415 R26: a lead zoning or just zoned in sends no invite (invitesHeld); it neither leaves its party nor marks
        // the ask until it can (the follow below still runs).
        const bool held = help.lead && invitesHeld(bot);
        // Leave a bot-only party first, so the player is not pulled into it and the rest of the crew is not walked off.
        if (!held && PChar->PParty != nullptr)
        {
            if (help.leftAt == timer::time_point{} || timer::now() > help.leftAt + std::chrono::seconds(5))
            {
                help.leftAt = timer::now();
                leaveParty(bot, packets);
            }
            return;
        }
        if (!held && player->PParty == nullptr && !invitesRefused(player->id) && help.lead && !charZoning(PChar) && !charZoning(player) &&
            (help.askedAt == timer::time_point{} || timer::now() > help.askedAt + std::chrono::seconds(15)))
        {
            // The ordinary invite list refuses a gap wider than PARTY_LEVEL_SPREAD. A level 75 helping
            // on a level 29 NM is the point of this, so the packet goes out here.
            // S415 R26: the zoning hold is checked above (held); another refusal is retried after 15 s as before.
            inviteChar(bot, packets, player->id, player->getZone() == PChar->getZone() ? player->targid : 0);
            help.askedAt = timer::now();
        }
    }
    else if (help.lead && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && !PChar->PParty->IsFull() && PChar->PParty->members.size() < 6 &&
             !invitesHeld(bot)) // S415 R26
    {
        for (const auto& [id, other] : gHelp)
        {
            // Two slots. A third invite used to overwrite brought[1], and that helper was asked again.
            if (huntBringFull(help.brought[0], help.brought[1]))
            {
                break;
            }
            if (id == bot.charId || other.playerId != help.playerId || partyWith(PChar, id))
            {
                continue;
            }
            if (help.brought[0] == id || help.brought[1] == id)
            {
                continue;
            }
            auto* who = zoneutils::GetChar(id);
            if (who == nullptr || charZoning(who) || charZoning(PChar))
            {
                continue;
            }
            // S415 R26: marked as brought only when the invite went out (the zoning hold retries it on a later tick).
            // A miss is this helper. Later helpers are still asked (a break here left them out).
            if (huntBringStep(inviteChar(bot, packets, who->id, who->getZone() == PChar->getZone() ? who->targid : 0)) != HuntBringStep::Take)
            {
                continue;
            }
            if (help.brought[0] == 0)
            {
                help.brought[0] = id;
            }
            else if (help.brought[1] == 0)
            {
                help.brought[1] = id;
            }
        }
    }

    if (help.follow)
    {
        const bool here = player->loc.zone != nullptr && PChar->loc.zone != nullptr && player->getZone() == PChar->getZone();
        const bool camped = huntHelpFixOn() && here && PChar->PParty != nullptr && pullerOf(PChar) == PChar->id && PChar->PParty->GetLeader() != nullptr &&
                            followCampLeashed(PChar->PParty->GetLeader());
        if (camped)
        {
            // pull() owns the walk. Gluing the puller to the player's feet cancelled every pull.
            shiftFollowCamp(PChar->PParty->GetLeader(), player->loc.p);
            if (player->PAI != nullptr && player->PAI->IsEngaged())
            {
                if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob) && !otherCamper(PChar, mob, player))
                {
                    bot.focusTarget = mob->id;
                }
            }
            else
            {
                bot.focusTarget = 0;
                // Waiting at camp: stay with the player. An outbound pull is left to pull(), which walks later this tick.
                if (!pullerOut(PChar) && distance(PChar->loc.p, player->loc.p) > 8.0f)
                {
                    walkTo(PChar, player->loc.p, 5.0f, timer::now(), "hunt help", &bot, &packets);
                }
            }
            return;
        }
        followHelp(bot, packets, PChar, player, help, together, tick);
        return;
    }

    // Two helpers on one camp split it: the lead guards the player, the other works the far placeholders.
    const auto helpers = std::ranges::count_if(gHelp, [&](const auto& row) { return row.second.playerId == help.playerId && !row.second.follow; });
    const bool pair    = helpers >= 2;
    const bool guard   = pair && help.lead;
    const auto camp    = survey(help, PChar, player, pair && !help.lead ? kGuardNear : 0.0f);
    // The lead calls the pop, once, the way a player would: party chat when grouped, else a tell.
    if (help.lead && camp.nm && !help.popSaid)
    {
        help.popSaid    = true;
        const auto line = fmt::format("{} is up!", prettyName(help.nmName));
        if (together)
        {
            partySay(bot, line);
        }
        else
        {
            tell(bot, help.playerName, line);
        }
        ShowInfoFmt("bots: {} calls the pop of {} for {}", bot.name, help.nmName, help.playerName);
    }
    else if (!camp.nm && camp.have)
    {
        help.popSaid = false;
    }
    if (together && player->PAI != nullptr && player->PAI->IsEngaged() && player->loc.zone != nullptr && player->getZone() == PChar->getZone())
    {
        if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob) && !otherCamper(PChar, mob, player))
        {
            bot.focusTarget = mob->id;
            return;
        }
    }
    if (guard && together && player->loc.zone != nullptr && PChar->loc.zone != nullptr && player->getZone() == PChar->getZone() &&
        player->getZone() == static_cast<xi::ZoneId>(help.zone))
    {
        if (camp.fight != 0 && !camp.blocked && (camp.nm || camp.fightAway <= kGuardNear))
        {
            bot.focusTarget = camp.fight;
            return;
        }
        if (PChar->PAI->IsEngaged())
        {
            return; // a mob on the guard: the ordinary fight finishes it
        }
        if (distance(PChar->loc.p, player->loc.p) > 6.0f)
        {
            walkTo(PChar, player->loc.p, 4.0f, timer::now(), "hunt help", &bot, &packets);
        }
        return;
    }
    const auto walkZone = [&](const position_t& at) -> void
    {
        if (help.routeAfter != timer::time_point{} && timer::now() < help.routeAfter)
        {
            return;
        }
        const auto step = routeToZone(PChar, static_cast<xi::ZoneId>(help.zone), tick, "hunt help", &bot, &packets, at);
        if (step == RouteMove::Failed)
        {
            help.routeAfter = timer::now() + std::chrono::seconds(60);
        }
    };
    if (!camp.have)
    {
        if (PChar->loc.zone != nullptr && PChar->getZone() != static_cast<xi::ZoneId>(help.zone))
        {
            walkZone({});
        }
        return;
    }
    if (PChar->loc.zone == nullptr || PChar->getZone() != static_cast<xi::ZoneId>(help.zone))
    {
        walkZone(camp.pos);
        return;
    }
    if (routeNamed(PChar->id, "hunt help"))
    {
        endRoute(PChar->id);
    }

    const bool playerHere = player->loc.zone != nullptr && player->getZone() == PChar->getZone();
    const bool close      = together && playerHere && (distance(player->loc.p, camp.pos) < kTogether || distance(PChar->loc.p, player->loc.p) < kTogether);
    if (camp.fight != 0 && close && distance(PChar->loc.p, camp.pos) < kEngage)
    {
        bot.focusTarget = camp.fight;
        return;
    }
    if (camp.blocked)
    {
        bot.focusTarget = 0;
        if (PChar->PAI->IsEngaged())
        {
            disengage(bot, packets);
        }
        const float leeway = std::max(15.0f, static_cast<float>(settingOr<uint32>("bots.PLAYER_LEEWAY", 40)));
        if (distance(PChar->loc.p, camp.pos) < leeway)
        {
            float dx = PChar->loc.p.x - camp.pos.x;
            float dz = PChar->loc.p.z - camp.pos.z;
            if (std::fabs(dx) < 0.5f && std::fabs(dz) < 0.5f)
            {
                dx = 1.0f;
                dz = 0.0f;
            }
            const float len = std::sqrt(dx * dx + dz * dz);
            position_t  out = PChar->loc.p;
            out.x           = camp.pos.x + dx / len * (leeway + 2.0f);
            out.z           = camp.pos.z + dz / len * (leeway + 2.0f);
            walkTo(PChar, out, 4.0f, timer::now(), "hunt help", &bot, &packets);
        }
        return;
    }
    if (distance(PChar->loc.p, camp.pos) > 8.0f)
    {
        walkTo(PChar, camp.pos, 6.0f, timer::now(), "hunt help", &bot, &packets);
    }
}

void passHuntLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (!huntHelpActive(bot.charId) || PChar == nullptr || PChar->PTreasurePool == nullptr || PChar->isInEvent())
    {
        return;
    }
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end())
    {
        return;
    }
    auto* pool = PChar->PTreasurePool;
    bool  real = false;
    for (const auto* member : pool->getMembers())
    {
        if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
        {
            real = true;
            break;
        }
    }
    if (!real)
    {
        return;
    }
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        // One loot answer a tick (PX3): stop if something already answered this think, and record this one.
        if (answeredLoot(PChar->id))
        {
            return;
        }
        auto packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
        packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
        send(bot, packets, *packet);
        markLootAnswered(PChar->id);
        if (!pool->hasPassedItem(PChar, slot) && items[slot].ID == id)
        {
            return;
        }
        const auto* item = xi::items::lookup(id);
        const auto  name = item != nullptr && !item->getName().empty() ? prettyName(item->getName()) : std::to_string(id);
        ShowInfoFmt("bots: {} passes {} for {}", bot.name, name, it->second.playerName);
        return;
    }
}

auto huntFollowRelevant(const std::vector<OrderPlan>& plans) -> bool
{
    for (const auto& plan : plans)
    {
        if (plan.order && (plan.order->kind == OrderKind::Camp || plan.order->kind == OrderKind::Pull || plan.order->kind == OrderKind::StopPull ||
                           plan.order->kind == OrderKind::Follow))
        {
            return true;
        }
        if (plan.note.find("told to pull only") != std::string::npos || plan.note.find("pull monsters back to camp") != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

auto lineNames(const std::string& text, const std::string& name) -> bool
{
    if (name.empty())
    {
        return false;
    }
    return hasWord(fold(text), fold(name));
}

auto onlyBotInParty(const CCharEntity* helper) -> bool
{
    if (helper == nullptr || helper->PParty == nullptr)
    {
        return false;
    }
    int bots = 0;
    for (const auto* member : helper->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && isPoolChar(member->id))
        {
            ++bots;
        }
    }
    return bots == 1;
}

auto helperLabel(const std::vector<OrderPlan>& plans, const uint32 id, const CCharEntity* helper) -> std::string
{
    if (helper != nullptr)
    {
        return helper->getName();
    }
    if (const auto* bot = missionBot(id); bot != nullptr)
    {
        return bot->name;
    }
    for (const auto& plan : plans)
    {
        if (plan.bot != nullptr && plan.bot->charId == id)
        {
            return plan.bot->name;
        }
    }
    return {};
}

auto otherPoolBots(const CCharEntity* player, const uint32 helperId) -> bool
{
    if (player == nullptr || player->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : player->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && isPoolChar(member->id) && member->id != helperId)
        {
            return true;
        }
    }
    return false;
}

// The player's own party keeps the order unless it names this helper, or this helper is the only bot.
// A zoning helper (no entity) is still named from the bot, and is the only bot when the party has no other.
auto orderAddressesHelper(const CCharEntity* helper, const std::string& helperName, const std::string& text, const CCharEntity* player, const uint32 helperId) -> bool
{
    const bool names = !helperName.empty() && lineNames(text, helperName);
    if (helper != nullptr)
    {
        return orderAddressesFollowHelper(onlyBotInParty(helper), names);
    }
    const bool onlyBot = player != nullptr && player->PParty != nullptr && !otherPoolBots(player, helperId);
    return orderAddressesFollowHelper(onlyBot, names);
}

// "Kost pull" names Kost. The follow helper does not take that job.
auto namedOtherPuller(const std::vector<OrderPlan>& plans, const uint32 helperId, const std::string& text) -> bool
{
    for (const auto& plan : plans)
    {
        if (plan.bot == nullptr || plan.bot->charId == helperId || !plan.order || plan.order->kind != OrderKind::Pull)
        {
            continue;
        }
        if (lineNames(text, plan.bot->name))
        {
            return true;
        }
    }
    return false;
}

auto huntFollowGate(const std::vector<OrderPlan>& plans, const Heard& heard) -> std::optional<std::string>
{
    if (!huntHelpFixOn() || !huntFollowRelevant(plans))
    {
        commitPullChoice();
        return std::nullopt;
    }
    auto* player = zoneutils::GetCharByName(heard.from);
    if (player == nullptr || isPoolChar(player->id))
    {
        commitPullChoice();
        return std::nullopt;
    }
    auto pullerId = huntFollowFor(player->id);
    for (const auto& plan : plans)
    {
        if (!plan.order || plan.order->kind != OrderKind::Pull || plan.bot == nullptr)
        {
            continue;
        }
        const auto it = gHelp.find(plan.bot->charId);
        if (it != gHelp.end() && it->second.follow && it->second.playerId == player->id && helpOn(it->second))
        {
            pullerId = plan.bot->charId;
        }
    }
    if (pullerId == 0)
    {
        commitPullChoice();
        return std::nullopt;
    }
    auto* helper = zoneutils::GetChar(pullerId);
    const auto name = helperLabel(plans, pullerId, helper);
    const bool addressed = orderAddressesHelper(helper, name, heard.text, player, pullerId);
    if (!addressed || namedOtherPuller(plans, pullerId, heard.text))
    {
        commitPullChoice();
        return std::nullopt;
    }
    if (absentHelperHoldsOrder(helper != nullptr, addressed))
    {
        rollbackPullChoice();
        return std::string("still on the way");
    }
    bool stop   = false;
    bool follow = false;
    for (const auto& plan : plans)
    {
        if (!plan.order)
        {
            continue;
        }
        if (plan.order->kind == OrderKind::StopPull)
        {
            stop = true;
        }
        if (plan.order->kind == OrderKind::Follow)
        {
            follow = true;
        }
    }
    auto* leader = helper->PParty != nullptr ? helper->PParty->GetLeader() : nullptr;
    const bool sameParty = leader != nullptr && player->PParty != nullptr && helper->PParty == player->PParty;
    const bool wasPuller = pullerOf(helper) == helper->id;
    if (follow || stop)
    {
        if (follow && followOrderBreaksCamp(sameParty))
        {
            breakCamp(leader);
        }
        else if (stop && leader != nullptr && wasPuller)
        {
            stopPulling(leader);
        }
        commitPullChoice();
        if (follow)
        {
            return std::string("following");
        }
        if (stopPullClaimsStopped(wasPuller && leader != nullptr))
        {
            return std::string("stopped pulling");
        }
        return std::string();
    }
    if (helper->loc.zone == nullptr || player->loc.zone == nullptr || helper->getZone() != player->getZone() || helper->PParty == nullptr ||
        helper->PParty != player->PParty || leader == nullptr)
    {
        rollbackPullChoice();
        return std::string("still on the way");
    }
    const auto hold = followHoldSay(helper, player->loc.p);
    if (!hold.empty())
    {
        rollbackPullChoice();
        return hold;
    }
    const auto reach  = huntFollowReach(static_cast<float>(playerLeeway()));
    const auto family = pullOnlyList(helper);
    const auto block  = huntFollowBlock(helper, player->loc.p, reach, !family.empty());
    const auto plan   = huntFollowPlan(block, family);
    if (!plan.place)
    {
        rollbackPullChoice();
        if (plan.say.empty())
        {
            return std::string("nothing in range");
        }
        return plan.say;
    }
    if (!placeFollowCamp(leader, player->loc.p, pullerId, reach))
    {
        rollbackPullChoice();
        return std::string("still on the way");
    }
    commitPullChoice();
    markFollowCampPlaced(leader->id);
    return std::nullopt;
}

} // namespace bots
